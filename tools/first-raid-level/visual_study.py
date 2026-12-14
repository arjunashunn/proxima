"""Capture unsaved, non-playable geometry studies using the editor viewport."""
import json
import os
import time
import traceback
from pathlib import Path

import unreal


HERE = Path(__file__).resolve().parent
project = Path(unreal.Paths.project_dir()).resolve()
if project != (HERE / "editor-sandbox" / "art-full-reflected").resolve():
    raise RuntimeError("Visual study requires the verified reflected-art sandbox")
attempt = os.environ.get("SHIP_PROBE_ATTEMPT", "")
if not attempt.isdigit():
    raise RuntimeError("Invalid visual attempt")
result = project / f"result-visual-verify-{attempt}.json"
output = project / f"visual-attempt-{attempt}"
if result.exists() or output.exists():
    raise RuntimeError("Refusing to overwrite visual evidence")
output.mkdir()

# Eye height is 165 cm; these are spatial studies, not gameplay camera captures.
views = [
    ("maintenance-entry", "L_MaintenanceBay_GeometryStudy", (350, 900, 165), (0, 0, 0), (1.0, 0.72, 0.48)),
    ("transit-concourse", "L_TransitConcourse_GeometryStudy", (2500, 1050, 165), (0, 0, 0), (0.50, 0.82, 1.0)),
    ("reclamation-recovery", "L_ReclamationPlant_GeometryStudy", (2100, 4000, 165), (0, 0, 90), (0.60, 1.0, 0.66)),
]
state = {"index": 0, "phase": "load", "task": None, "completed": [], "started": time.monotonic()}


def finish(error=None):
    payload = {"status": "failed" if error else "captured", "images": state["completed"],
               "limitations": "Unsaved lights and camera; no gameplay, visual approval, or runtime validation.",
               "error": error}
    result.write_text(json.dumps(payload, indent=2), encoding="utf-8")
    unreal.unregister_slate_post_tick_callback(state["callback"])
    unreal.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(_delta):
    try:
        if time.monotonic() - state["started"] > 180:
            raise RuntimeError("Viewport capture timed out")
        if state["index"] >= len(views):
            finish()
            return
        name, level, position, rotation, color = views[state["index"]]
        filename = output / (name + ".png")
        if state["phase"] == "load":
            if not unreal.EditorLevelLibrary.load_level("/Game/GeometryStudy/Maps/" + level):
                raise RuntimeError("Unable to load " + level)
            actor_system = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
            camera = actor_system.spawn_actor_from_class(
                unreal.CameraActor, unreal.Vector(*position), unreal.Rotator(*rotation))
            if not camera:
                raise RuntimeError("Could not create camera")
            for dx in (100, 700, 1300):
                location = (position[0], position[1] + dx, 450) if rotation[2] else (position[0] + dx, position[1], 450)
                light = actor_system.spawn_actor_from_class(unreal.PointLight, unreal.Vector(*location))
                component = light.get_component_by_class(unreal.PointLightComponent)
                component.set_mobility(unreal.ComponentMobility.MOVABLE)
                component.set_intensity(35000.0)
                component.set_attenuation_radius(1200.0)
                component.set_light_color(unreal.LinearColor(*color, 1.0))
            state["camera"] = camera
            state["ready_at"] = time.monotonic() + 3
            state["phase"] = "capture"
        elif state["phase"] == "capture" and time.monotonic() >= state["ready_at"]:
            task = unreal.AutomationLibrary.take_high_res_screenshot(
                1280, 720, str(filename), state["camera"], delay=1.0)
            if not task or not task.is_valid_task():
                raise RuntimeError("Editor viewport could not schedule a screenshot")
            state["task"] = task
            state["phase"] = "wait"
        elif state["phase"] == "wait" and state["task"].is_task_done():
            if not filename.is_file() or filename.stat().st_size == 0:
                raise RuntimeError("Screenshot task completed without an image: " + str(filename))
            state["completed"].append(str(filename))
            state["index"] += 1
            state["phase"] = "load"
    except Exception:
        finish(traceback.format_exc())


unreal.EditorPythonScripting.set_keep_python_script_alive(True)
state["callback"] = unreal.register_slate_post_tick_callback(tick)
