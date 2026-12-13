"""Probe stock Engine sphere reflection only; never load or create game actors."""
import json
import os
from pathlib import Path

import unreal


project = Path(unreal.Paths.project_dir()).resolve()
here = Path(__file__).resolve().parent
if project.parent != (here / "editor-sandbox").resolve() or not (project / "ShipProbe.uproject").is_file():
    raise RuntimeError("Reflection probe requires a dedicated sandbox project")
mode = os.environ.get("SHIP_PROBE_MODE")
attempt = os.environ.get("SHIP_PROBE_ATTEMPT", "")
if mode not in ("create", "verify") or not attempt.isdigit():
    raise RuntimeError("Invalid probe mode or attempt")
result = project / f"result-reflection-{mode}-{attempt}.json"
if result.exists():
    raise RuntimeError("Refusing to overwrite reflection evidence")

actor = unreal.get_default_object(unreal.TriggerSphere)
sphere = actor.get_editor_property("root_component")
if not sphere or not isinstance(sphere, unreal.SphereComponent):
    raise RuntimeError("Engine TriggerSphere root is not an exposed sphere component")
interface = unreal.load_class(None, "/Script/Engine.Interface_AssetUserData")
if not interface:
    raise RuntimeError("Stock Engine interface class could not be loaded")
channels = ("ECC_WORLD_STATIC", "ECC_WORLD_DYNAMIC", "ECC_VISIBILITY", "ECC_CAMERA",
            "ECC_PHYSICS_BODY", "ECC_VEHICLE", "ECC_DESTRUCTIBLE")
snapshot = {
    "root_component": sphere.get_path_name(),
    "generate_overlap_events": sphere.get_editor_property("generate_overlap_events"),
    "collision_enabled": str(sphere.get_collision_enabled()),
    "object_type": str(sphere.get_collision_object_type()),
    "pawn_response": str(sphere.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)),
    "visibility_response": str(sphere.get_collision_response_to_channel(unreal.CollisionChannel.ECC_VISIBILITY)),
    "unscaled_radius": sphere.get_unscaled_sphere_radius(),
    "scaled_radius": sphere.get_scaled_sphere_radius(),
    "query_only_enum": str(unreal.CollisionEnabled.QUERY_ONLY),
    "world_dynamic_enum": str(unreal.CollisionChannel.ECC_WORLD_DYNAMIC),
    "overlap_enum": str(unreal.CollisionResponseType.ECR_OVERLAP),
    "ignore_enum": str(unreal.CollisionResponseType.ECR_IGNORE),
    "ignored_channel_names": {name: str(getattr(unreal.CollisionChannel, name)) for name in channels},
    "interface_query_sphere": unreal.SystemLibrary.does_implement_interface(sphere, interface),
    "interface_query_actor": unreal.SystemLibrary.does_implement_interface(actor, interface),
}
if (snapshot["generate_overlap_events"] is not True or snapshot["interface_query_sphere"] is not True or
        snapshot["interface_query_actor"] is not False or
        sphere.get_collision_enabled() != unreal.CollisionEnabled.QUERY_ONLY or
        sphere.get_collision_object_type() != unreal.CollisionChannel.ECC_WORLD_DYNAMIC or
        sphere.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_OVERLAP or
        sphere.get_collision_response_to_channel(unreal.CollisionChannel.ECC_VISIBILITY) != unreal.CollisionResponseType.ECR_IGNORE):
    raise RuntimeError("Stock Engine TriggerSphere reflection does not match probe expectations")
with result.open("x", encoding="utf-8") as evidence:
    json.dump({"snapshot": snapshot, "limits": "Stock Engine CDO only; no Proxima class, overlap or runtime validation."},
              evidence, indent=2)
    evidence.write("\n")
