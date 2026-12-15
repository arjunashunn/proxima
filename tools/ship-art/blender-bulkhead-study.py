"""Create two original, bounded bulkhead studies in a separate Blender scene.

Run inside Blender via the Blender MCP. Existing scene data and outputs are not
overwritten. The FBX files are candidates for an isolated Unreal import, not
approved production assets.
"""
import math
from pathlib import Path

import bpy
from mathutils import Vector


ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "content" / "ship-art" / "bulkhead-studies"
NAMES = ("SM_Bulkhead_Clean_300x600_v01", "SM_Bulkhead_Industrial_300x600_v01")
OUTPUTS = [OUT / "bulkhead-studies.blend", OUT / "bulkhead-studies.png"]
OUTPUTS += [OUT / (name + ".fbx") for name in NAMES]


def material(name, color, metallic, roughness):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*color, 1)
    mat.use_nodes = True
    shader = mat.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = (*color, 1)
    shader.inputs["Metallic"].default_value = metallic
    shader.inputs["Roughness"].default_value = roughness
    return mat


def cube(name, location, size, mat, bevel=0.005):
    bpy.ops.mesh.primitive_cube_add(size=1, location=location)
    obj = bpy.context.object
    obj.name = name
    obj.dimensions = size
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    obj.data.materials.append(mat)
    if bevel:
        mod = obj.modifiers.new("Edge radii", "BEVEL")
        mod.width = bevel
        mod.segments = 2
        bpy.ops.object.modifier_apply(modifier=mod.name)
    return obj


def cylinder(name, location, radius, depth, mat, axis="Z"):
    rotation = (0, math.pi / 2, 0) if axis == "X" else (0, 0, 0)
    bpy.ops.mesh.primitive_cylinder_add(
        vertices=16, radius=radius, depth=depth, location=location, rotation=rotation
    )
    obj = bpy.context.object
    obj.name = name
    obj.data.materials.append(mat)
    return obj


def join(parts, name):
    bpy.ops.object.select_all(action="DESELECT")
    for obj in parts:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.join()
    obj = bpy.context.object
    obj.name = name
    return obj


def bulkhead(name, style, mats):
    parts = [cube("Core", (-0.09, 0, 0), (0.32, 3, 6), mats["core"], 0)]
    for y in (-1.43, 1.43):
        parts.append(cube("Edge rail", (0.18, y, 0), (0.10, 0.10, 5.94), mats["metal"]))
    for z in (-2.91, 2.91):
        parts.append(cube("Cross rail", (0.18, 0, z), (0.10, 2.78, 0.10), mats["metal"]))

    if style == "clean":
        for y in (-0.69, 0.69):
            for z in (-2.15, -0.72, 0.71, 2.14):
                parts.append(cube("Access panel", (0.105, y, z),
                                  (0.07, 1.31, 1.34), mats["panel"], 0.018))
        for z in (-2.78, 2.78):
            parts.append(cube("Recessed light", (0.145, 0, z),
                              (0.02, 2.36, 0.055), mats["light"], 0.004))
        for z in (-2.15, -0.72, 0.71, 2.14):
            parts.append(cube("Panel latch", (0.149, 0, z),
                              (0.018, 0.055, 0.16), mats["metal"]))
    else:
        for y in (-0.92, 0, 0.92):
            for z in (-2.15, -0.72, 0.71, 2.14):
                parts.append(cube("Service panel", (0.105, y, z),
                                  (0.07, 0.84, 1.34), mats["panel"], 0.008))
        for y in (-1.12, -0.82):
            parts.append(cylinder("Conduit", (0.164, y, 0), 0.045, 5.58, mats["metal"]))
            for z in (-2.3, -1.15, 0, 1.15, 2.3):
                parts.append(cube("Conduit clamp", (0.178, y, z),
                                  (0.12, 0.13, 0.055), mats["dark"]))
        for z in (-1.38, 1.48):
            parts.append(cube("Service trunk", (0.17, 0.55, z),
                              (0.13, 1.45, 0.11), mats["metal"]))
        parts.append(cube("Inspection housing", (0.17, 0.47, 0.05),
                          (0.15, 0.70, 0.85), mats["dark"], 0.015))
        parts.append(cube("Inspection cover", (0.24, 0.47, 0.05),
                          (0.006, 0.60, 0.75), mats["panel"], 0.002))
        for z in (-0.19, 0.05, 0.29):
            parts.append(cube("Vent", (0.247, 0.47, z),
                              (0.006, 0.42, 0.035), mats["dark"], 0))

    for y in (-1.37, 1.37):
        for z in (-2.70, -1.35, 0, 1.35, 2.70):
            parts.append(cylinder("Fastener", (0.246, y, z), 0.018, 0.008,
                                  mats["dark"], axis="X"))
    obj = join(parts, name)
    # The first component supplies a noncentral origin; put the shared pivot at 0.
    bpy.context.scene.cursor.location = (0, 0, 0)
    bpy.ops.object.origin_set(type="ORIGIN_CURSOR")
    return obj


def aim(obj, point):
    obj.rotation_euler = (Vector(point) - obj.location).to_track_quat("-Z", "Y").to_euler()


def main():
    existing = [str(path) for path in OUTPUTS if path.exists()]
    if existing:
        raise FileExistsError("Refusing to overwrite: " + ", ".join(existing))
    OUT.mkdir(parents=True, exist_ok=True)
    window = bpy.context.window
    previous_scene = window.scene
    scene = bpy.data.scenes.new("Bulkhead studies")
    window.scene = scene
    try:
        mats = {
            "core": material("Core graphite", (0.075, 0.085, 0.095), 0.25, 0.52),
            "metal": material("Brushed structural metal", (0.26, 0.29, 0.30), 0.75, 0.34),
            "dark": material("Seal and fittings", (0.035, 0.042, 0.043), 0.10, 0.64),
            "light": material("Opal diffuser", (0.82, 0.88, 0.84), 0.0, 0.3),
            "panel": material("Clean enamel", (0.68, 0.71, 0.69), 0.15, 0.34),
        }
        clean = bulkhead(NAMES[0], "clean", mats)
        industrial_mats = dict(mats)
        industrial_mats["panel"] = material("Service enamel", (0.25, 0.28, 0.25), 0.25, 0.49)
        industrial = bulkhead(NAMES[1], "industrial", industrial_mats)
        for obj in (clean, industrial):
            bpy.ops.object.select_all(action="DESELECT")
            obj.select_set(True)
            bpy.context.view_layer.objects.active = obj
            bpy.ops.export_scene.fbx(
                filepath=str(OUT / (obj.name + ".fbx")), use_selection=True,
                object_types={"MESH"}, axis_forward="-Y", axis_up="Z",
                apply_unit_scale=True, add_leaf_bones=False, mesh_smooth_type="FACE",
            )
            coords = [obj.matrix_world @ Vector(corner) for corner in obj.bound_box]
            bounds = [[round(min(v[i] for v in coords), 5) for i in range(3)],
                      [round(max(v[i] for v in coords), 5) for i in range(3)]]
            print(obj.name, "bounds_m", bounds, "polygons", len(obj.data.polygons))
            if bounds != [[-0.25, -1.5, -3.0], [0.25, 1.5, 3.0]]:
                raise ValueError(f"{obj.name}: unexpected module bounds {bounds}")
        clean.location.y = -1.65
        industrial.location.y = 1.65
        floor = cube("Preview floor", (0, 0, -3.08), (9, 10, 0.14), mats["core"], 0)
        floor.hide_render = False
        camera_data = bpy.data.cameras.new("Study camera")
        camera = bpy.data.objects.new("Study camera", camera_data)
        scene.collection.objects.link(camera)
        camera.location = (12.5, -4.7, 3.2)
        aim(camera, (0, 0, -0.1))
        camera.data.type = "ORTHO"
        camera.data.ortho_scale = 8.7
        scene.camera = camera
        for name, location, energy, size in (
            ("Key", (6, -4, 7), 1800, 7),
            ("Fill", (5, 5, 3), 1400, 6),
            ("Top", (-1, 0, 7), 1000, 4),
        ):
            data = bpy.data.lights.new(name, "AREA")
            data.energy = energy
            data.shape = "DISK"
            data.size = size
            light = bpy.data.objects.new(name, data)
            scene.collection.objects.link(light)
            light.location = location
            aim(light, (0, 0, 0))
        scene.render.engine = "BLENDER_EEVEE"
        scene.render.resolution_x = 1400
        scene.render.resolution_y = 1000
        scene.render.resolution_percentage = 100
        scene.render.image_settings.file_format = "PNG"
        scene.render.filepath = str(OUT / "bulkhead-studies.png")
        bpy.ops.render.render(write_still=True, scene=scene.name)
        bpy.ops.wm.save_as_mainfile(filepath=str(OUT / "bulkhead-studies.blend"), copy=True)
        print("Saved:", *(str(path) for path in OUTPUTS), sep="\n")
    finally:
        window.scene = previous_scene


main()
