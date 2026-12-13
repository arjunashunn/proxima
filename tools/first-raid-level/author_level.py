"""Run with UnrealEditor-Cmd's ExecutePythonScript after the project is built."""

import sys
from pathlib import Path

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from validate_layout import load_layout, validate


def vector(values):
    return unreal.Vector(*values)


def main():
    layout = load_layout()
    errors = validate(layout)
    if errors:
        raise RuntimeError("Layout preflight failed: " + "; ".join(errors))
    map_path = layout["map"]
    if unreal.EditorAssetLibrary.does_asset_exist(map_path):
        raise RuntimeError("Refusing to overwrite existing level: " + map_path)

    cube = unreal.load_asset("/Engine/BasicShapes/Cube.Cube")
    guard_class = unreal.load_class(None, "/Script/proxima.ProximaGuardActor")
    loot_class = unreal.load_class(None, "/Script/proxima.ProximaLootSource")
    extraction_class = unreal.load_class(None, "/Script/proxima.ProximaExtractionZone")
    if not all((cube, guard_class, loot_class, extraction_class)):
        raise RuntimeError("Required engine cube or native proxima classes unavailable; build the editor target first.")

    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    if not levels.new_level(map_path):
        raise RuntimeError("Could not create " + map_path)

    def spawn(cls, name, pos, rotation=None):
        actor = actors.spawn_actor_from_class(cls, vector(pos), rotation or unreal.Rotator())
        if not actor:
            raise RuntimeError("Could not spawn " + name)
        actor.set_actor_label(name)
        actor.set_editor_property("tags", [unreal.Name("FirstRaidGraybox")])
        return actor

    def box(name, pos, size, collision="BlockAll"):
        actor = spawn(unreal.StaticMeshActor, name, pos)
        component = actor.static_mesh_component
        component.set_static_mesh(cube)
        actor.set_actor_scale3d(vector([v / 100.0 for v in size]))
        component.set_collision_profile_name(collision)
        return actor

    def attach(child, parent):
        child.static_mesh_component.set_mobility(unreal.ComponentMobility.MOVABLE)
        if not child.attach_to_actor(parent, unreal.Name(), unreal.AttachmentRule.KEEP_WORLD,
                                     unreal.AttachmentRule.KEEP_WORLD, unreal.AttachmentRule.KEEP_WORLD, False):
            raise RuntimeError("Could not attach graybox representation to " + parent.get_actor_label())

    box("GB_Deck", layout["floor"]["center"], layout["floor"]["size"])
    box("GB_Overhead", [1800, 1200, 650], [3600, 2400, 100])
    for wall in layout["walls"]:
        box("GB_" + wall["name"], wall["center"], wall["size"])

    for marker in layout["markers"]:
        kind, name, pos = marker["kind"], marker["name"], marker["position"]
        if kind == "spawn":
            spawn(unreal.PlayerStart, name, pos)
        elif kind == "guard":
            guard = spawn(guard_class, name, pos)
            representation = box("GB_GuardRepresentation", pos, [80, 80, 160], "NoCollision")
            attach(representation, guard)
        elif kind == "loot":
            source = spawn(loot_class, name, pos)
            representation = box("GB_" + name + "_Target", pos, [80, 80, 80])
            attach(representation, source)
        elif kind == "extraction":
            zone = spawn(extraction_class, name, pos)
            endpoint = unreal.ProximaExtractionId()
            endpoint.set_editor_property("value", name)
            zone.set_editor_property("endpoint_id", endpoint)
            zone.set_editor_property("zone_radius", 200.0)
            zone.set_editor_property("hold_duration_seconds", 0.0)
            zone.get_editor_property("trigger_volume").set_sphere_radius(200.0)
        else:
            spawn(unreal.TargetPoint, name, pos)

    nav = spawn(unreal.NavMeshBoundsVolume, "GB_NavigationBounds", layout["nav"]["center"])
    _, extent = nav.get_actor_bounds(False)
    if min(extent.x, extent.y, extent.z) <= 0:
        raise RuntimeError("Nav bounds volume has no brush extent; size it manually before building paths.")
    desired = layout["nav"]["extent"]
    nav.set_actor_scale3d(unreal.Vector(desired[0] / extent.x, desired[1] / extent.y, desired[2] / extent.z))
    _, actual = nav.get_actor_bounds(False)
    if any(abs(a - b) > 2.0 for a, b in zip((actual.x, actual.y, actual.z), desired)):
        raise RuntimeError("Nav bounds did not reach requested size; inspect the partial map.")

    for i, pos in enumerate(((450, 700, 500), (450, 1950, 500), (1450, 800, 500),
                             (2250, 900, 500), (1600, 2050, 500), (3100, 700, 500),
                             (3100, 2050, 500))):
        light = spawn(unreal.PointLight, "GB_Light_%02d" % i, pos)
        component = light.get_component_by_class(unreal.PointLightComponent)
        component.set_editor_property("intensity", 25000.0)
        component.set_editor_property("attenuation_radius", 1300.0)

    signs = [
        ("APRON / INSPECTION", [700, 650, 260]),
        ("SERVICE LOOP", [550, 1700, 260]),
        ("PRIMARY PARCEL", [2800, 650, 260]),
        ("OPTIONAL SALVAGE", [2800, 1900, 260]),
        ("APRON RETURN - INACTIVE", [1900, 300, 260]),
        ("SERVICE RETURN - INACTIVE", [3300, 2050, 260]),
    ]
    for i, (text, pos) in enumerate(signs):
        sign = spawn(unreal.TextRenderActor, "GB_Sign_%02d" % i, pos, unreal.Rotator(yaw=180))
        component = sign.get_component_by_class(unreal.TextRenderComponent)
        component.set_text(text)
        component.set_world_size(45.0)

    if not levels.save_current_level():
        raise RuntimeError("Level save failed; inspect editor log and partial map.")
    unreal.log("FIRST_RAID_GRAYBOX_SAVED: " + map_path +
               " (geometry only; nav build, gameplay wiring and multiplayer verification remain outstanding)")


main()
