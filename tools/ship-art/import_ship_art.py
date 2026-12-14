"""Draft Unreal Editor import. Requires a separate, explicitly authorized Editor session.

Run via Unreal's Python console, not system Python. Never overwrites existing assets.
Failures leave imported assets in the current session for manual inspection/removal.
"""
import math
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import ship_import_contract as contract
import prepare_ue_obj

TOL = 0.1


def _near(actual, expected, tolerance=TOL):
    return math.isfinite(float(actual)) and abs(float(actual) - float(expected)) <= tolerance


def check_box(box, bounds):
    center = box.get_editor_property("center")
    rotation = box.get_editor_property("rotation")
    xyz = (center.x, center.y, center.z)
    angles = (rotation.roll, rotation.pitch, rotation.yaw)
    size = tuple(box.get_editor_property(axis) for axis in ("x", "y", "z"))
    expected_center = [(a + b) / 2 for a, b in zip(*bounds)]
    expected_size = [b - a for a, b in zip(*bounds)]
    if not all(_near(a, b) for a, b in zip(xyz, expected_center)):
        raise RuntimeError("Box center does not match mesh bounds")
    if not all(_near(a, 0) for a in angles):
        raise RuntimeError("Box has unexpected rotation")
    if not all(_near(a, b) for a, b in zip(size, expected_size)):
        raise RuntimeError("Box dimensions do not match mesh bounds")


def _package(asset):
    return asset.get_path_name().split(".", 1)[0]


def _set(obj, name, value):
    obj.set_editor_property(name, value)
    actual = obj.get_editor_property(name)
    if isinstance(value, float):
        ok = _near(actual, value, 1e-5)
    else:
        ok = actual == value
    if not ok:
        raise RuntimeError(f"Unreal did not retain {name} on {obj}")


def _import_one(unreal, entry, options=None, factory=None, source_path=None):
    task = unreal.AssetImportTask()
    _set(task, "filename", str(source_path or contract.ROOT / entry["source"]["path"]))
    destination, name = entry["package"].rsplit("/", 1)
    _set(task, "destination_path", destination)
    _set(task, "destination_name", name)
    _set(task, "automated", True)
    _set(task, "replace_existing", False)
    _set(task, "save", False)
    if options is not None:
        task.set_editor_property("options", options)
    if factory is not None:
        task.set_editor_property("factory", factory)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    imported = task.get_editor_property("imported_object_paths")
    expected = entry["package"] + "." + name
    if len(imported) != 1 or str(imported[0]) != expected:
        raise RuntimeError(f"Unexpected import output for {name}: {imported}")
    asset = unreal.EditorAssetLibrary.load_asset(expected)
    if not asset or _package(asset) != entry["package"]:
        raise RuntimeError(f"Could not load {expected}")
    return asset


def _project_directory(actual, sandbox_override):
    actual = Path(actual).resolve()
    if sandbox_override:
        expected = Path(sandbox_override).resolve()
        sandbox = (contract.ROOT / "tools" / "first-raid-level" / "editor-sandbox").resolve()
        if actual != expected or actual == sandbox or not actual.is_relative_to(sandbox):
            raise RuntimeError("Unexpected sandbox project; refusing import")
        return actual
    if actual != contract.ROOT.resolve():
        raise RuntimeError("Wrong Unreal project; refusing import")
    return actual


def _check_destination(unreal, entry, project_directory):
    package = entry["package"]
    obj = package + "." + entry["name"]
    relative = package.removeprefix("/Game/")
    if not relative or relative == package:
        raise RuntimeError(f"Destination is not under /Game: {package}")
    disk = project_directory / "Content" / Path(relative)
    if (unreal.EditorAssetLibrary.does_asset_exist(obj)
            or disk.with_suffix(".uasset").exists() or disk.with_suffix(".umap").exists()):
        raise RuntimeError(f"Destination exists; refusing overwrite: {obj}")


def _texture(unreal, entry):
    texture = _import_one(unreal, entry)
    if not isinstance(texture, unreal.Texture2D):
        raise RuntimeError(f"Not a Texture2D: {entry['name']}")
    settings = {
        "BaseColor": unreal.TextureCompressionSettings.TC_DEFAULT,
        "Normal": unreal.TextureCompressionSettings.TC_NORMALMAP,
        "Roughness": unreal.TextureCompressionSettings.TC_MASKS,
    }
    _set(texture, "compression_settings", settings[entry["channel"]])
    _set(texture, "srgb", entry["srgb"])
    if entry["channel"] == "Normal":
        _set(texture, "flip_green_channel", False)
    return texture


def _expression(unreal, material, cls, x, y):
    expression = unreal.MaterialEditingLibrary.create_material_expression(material, cls, x, y)
    if not expression:
        raise RuntimeError(f"Could not create {cls}")
    return expression


def _connect(unreal, src, output, dst, input_name):
    if not unreal.MaterialEditingLibrary.connect_material_expressions(src, output, dst, input_name):
        raise RuntimeError(f"Could not connect material input {input_name}")


def _property(unreal, src, output, prop):
    if not unreal.MaterialEditingLibrary.connect_material_property(src, output, prop):
        raise RuntimeError(f"Could not connect material property {prop}")


def _material(unreal, entry, textures):
    name = entry["name"]
    folder = entry["package"].rsplit("/", 1)[0]
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, folder, unreal.Material, unreal.MaterialFactoryNew())
    if not material or _package(material) != entry["package"]:
        raise RuntimeError(f"Material creation failed: {entry['package']}")
    family = entry["family"]
    mp = unreal.MaterialProperty
    if family:
        uv = _expression(unreal, material, unreal.MaterialExpressionTextureCoordinate, -900, -100)
        _set(uv, "coordinate_index", 0)
        _set(uv, "u_tiling", 1.0)
        _set(uv, "v_tiling", 1.0)
        for index, (channel, prop, output) in enumerate((
                ("BaseColor", mp.MP_BASE_COLOR, "RGB"),
                ("Roughness", mp.MP_ROUGHNESS, "R"),
                ("Normal", mp.MP_NORMAL, "RGB"))):
            sample = _expression(unreal, material, unreal.MaterialExpressionTextureSample,
                                 -600, index * 250 - 300)
            tex = textures[f"T_Kit_{family}_{channel}"]
            _set(sample, "texture", tex)
            sampler = (unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if channel == "Normal"
                       else unreal.MaterialSamplerType.SAMPLERTYPE_MASKS
                       if channel == "Roughness" else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
            _set(sample, "sampler_type", sampler)
            _connect(unreal, uv, "", sample, "UVs")
            if channel == "BaseColor":
                tint = _expression(unreal, material, unreal.MaterialExpressionConstant3Vector, -600, -500)
                _set(tint, "constant", unreal.LinearColor(*entry["tint"], 1))
                multiply = _expression(unreal, material, unreal.MaterialExpressionMultiply, -250, -300)
                _connect(unreal, sample, "RGB", multiply, "A")
                _connect(unreal, tint, "", multiply, "B")
                _property(unreal, multiply, "", prop)
            else:
                _property(unreal, sample, output, prop)
    else:
        color = _expression(unreal, material, unreal.MaterialExpressionConstant3Vector, -400, -200)
        _set(color, "constant", unreal.LinearColor(*entry["color"], 1))
        _property(unreal, color, "", mp.MP_BASE_COLOR)
        rough = _expression(unreal, material, unreal.MaterialExpressionConstant, -400, 0)
        _set(rough, "r", 0.7)
        _property(unreal, rough, "", mp.MP_ROUGHNESS)
    metal = _expression(unreal, material, unreal.MaterialExpressionConstant, -400, 300)
    _set(metal, "r", float(entry["metallic"]))
    _property(unreal, metal, "", mp.MP_METALLIC)
    return material


def _mesh_options(unreal):
    options = unreal.FbxImportUI()
    _set(options, "automated_import_should_detect_type", False)
    _set(options, "mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH)
    _set(options, "import_mesh", True)
    _set(options, "import_as_skeletal", False)
    _set(options, "import_materials", False)
    _set(options, "import_textures", False)
    data = options.get_editor_property("static_mesh_import_data")
    for key, value in (
            ("combine_meshes", True), ("auto_generate_collision", False),
            ("generate_lightmap_u_vs", True), ("import_uniform_scale", 1.0),
            ("normal_import_method", unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS)):
        _set(data, key, value)
    return options


def _check_mesh_uvs(mesh, lib, name):
    source_count = lib.get_num_uv_channels(mesh, 0)
    render_count = mesh.get_num_tex_coords(0)
    lightmap_index = mesh.get_editor_property("light_map_coordinate_index")
    if source_count < 1 or render_count < 2 or not (1 <= lightmap_index < render_count):
        raise RuntimeError(
            f"Primary/generated lightmap UV missing for {name}: "
            f"source={source_count}, render={render_count}, lightmap_index={lightmap_index}")


def _mesh(unreal, entry, materials, lib):
    mesh = _import_one(unreal, entry, _mesh_options(unreal), unreal.FbxFactory(),
                       prepare_ue_obj.DEST / entry["group"] / (entry["name"] + ".obj"))
    if not isinstance(mesh, unreal.StaticMesh):
        raise RuntimeError(f"Not a StaticMesh: {entry['name']}")
    bounds = mesh.get_bounding_box()
    actual = [[bounds.min.x, bounds.min.y, bounds.min.z],
              [bounds.max.x, bounds.max.y, bounds.max.z]]
    if not all(_near(a, b) for aa, bb in zip(actual, entry["bounds_cm"])
               for a, b in zip(aa, bb)):
        raise RuntimeError(f"Imported bounds/pivot do not match source: {entry['name']} {actual}")
    _check_mesh_uvs(mesh, lib, entry["name"])
    slots = mesh.get_editor_property("static_materials")
    names = [str(slot.get_editor_property("material_slot_name")) for slot in slots]
    if len(names) != len(set(names)) or sorted(names) != entry["slots"]:
        raise RuntimeError(f"Imported slots do not match source: {entry['name']} {names}")
    for index, name in enumerate(names):
        expected = materials[(entry["group"], name)]
        mesh.set_material(index, expected)
        if mesh.get_material(index) != expected:
            raise RuntimeError(f"Material binding failed: {entry['name']} / {name}")
    lib.remove_collisions(mesh)
    if entry["collision"] == "box":
        if lib.add_simple_collisions(mesh, unreal.ScriptCollisionShapeType.BOX) < 0:
            raise RuntimeError(f"Box creation failed: {entry['name']}")
    expected_count = 1 if entry["collision"] == "box" else 0
    if lib.get_simple_collision_count(mesh) != expected_count:
        raise RuntimeError(f"Wrong collision count: {entry['name']}")
    if expected_count:
        body = mesh.get_editor_property("body_setup")
        if not body:
            raise RuntimeError(f"BodySetup not exposed for inspection: {entry['name']}")
        _set(body, "collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AND_COMPLEX)
        agg = body.get_editor_property("agg_geom")
        boxes = agg.get_editor_property("box_elems")
        if len(boxes) != 1:
            raise RuntimeError(f"One inspectable box required: {entry['name']}")
        check_box(boxes[0], entry["bounds_cm"])
    return mesh


def run():
    import unreal
    manifest = contract.verify_manifest()
    contract.verify_layout_contract()
    prepare_ue_obj.verify(manifest)
    project_directory = _project_directory(unreal.Paths.project_dir(),
                                           os.environ.get("SHIP_ART_SANDBOX_DIR"))
    if unreal.SystemLibrary.get_console_variable_int_value("Interchange.FeatureFlags.Import.OBJ") != 0:
        raise RuntimeError("Legacy OBJ importer must already be enabled; no console settings were changed")
    unreal.load_module("StaticMeshEditor")
    mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not mesh_editor:
        raise RuntimeError("StaticMeshEditorSubsystem unavailable; refusing import")
    entries = manifest["textures"] + manifest["materials"] + manifest["meshes"]
    for entry in entries:
        _check_destination(unreal, entry, project_directory)
    created = []
    try:
        textures = {}
        for entry in manifest["textures"]:
            asset = _texture(unreal, entry)
            textures[entry["name"]] = asset
            created.append(asset)
        materials = {}
        for entry in manifest["materials"]:
            asset = _material(unreal, entry, textures)
            materials[(entry["group"], entry["slot"])] = asset
            created.append(asset)
        for entry in manifest["meshes"]:
            created.append(_mesh(unreal, entry, materials, mesh_editor))
        for asset in created:
            if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
                raise RuntimeError(f"Could not save {_package(asset)}")
        unreal.log_warning("Ship-art draft imported. Verify normal handedness, UVs, shading, "
                           "collision and gameplay in Unreal before any approval.")
    except Exception as exc:
        unreal.log_error(f"Ship-art import failed: {exc}. Partial session assets may exist; "
                         "inspect and remove them manually before retrying. No automatic rollback.")
        raise


if __name__ == "__main__":
    run()
