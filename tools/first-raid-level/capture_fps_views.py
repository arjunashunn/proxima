"""Capture FPS eye-level (Z = 165 cm) visual review screenshots for all 3 ship raid maps.

Run inside UnrealEditor / UnrealEditor-Cmd Python environment:
    UnrealEditor-Cmd.exe proxima.uproject -ExecutePythonScript=tools/first-raid-level/capture_fps_views.py

Optional CLI arguments:
    --area-id <area_id>   Capture only one ship area
    --width <px>          Screenshot width (default: 1920)
    --height <px>         Screenshot height (default: 1080)
    --output-dir <path>   Output directory (default: Saved/Screenshots/DirectorReview)
"""

import json
import sys
import time
import traceback
from pathlib import Path


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
EYE_HEIGHT_CM = 165.0
DEFAULT_WIDTH = 1920
DEFAULT_HEIGHT = 1080
DEFAULT_OUTPUT_DIR = ROOT / "Saved" / "Screenshots" / "DirectorReview"

def _build_default_fps_views():
    """Build 4 eye-level (Z=165 cm) FPS review views for every approved ship layout."""
    layouts_dir = ROOT / "content" / "ship-layouts"
    views = []
    for path in sorted(layouts_dir.glob("ship_*.json")):
        layout = json.loads(path.read_text(encoding="utf-8"))
        area_id = layout["area_id"]
        short = area_id.removeprefix("ship_")
        map_pkg = layout["map"]
        markers = {m["name"]: m for m in layout["markers"]}
        start = markers["PlayerStart"]["position"]
        nook = markers.get("InspectionNook", markers["PlayerStart"])["position"]
        guard = markers["GuardPost"]["position"]
        ext = next(m["position"] for m in layout["markers"] if m["kind"] == "extraction")
        views.extend([
            {
                "id": f"{short}_01_player_start",
                "area_id": area_id,
                "map": map_pkg,
                "description": f"{layout.get('display_name', area_id)} PlayerStart looking east toward entry bulkhead",
                "position": [float(start[0]), float(start[1]), EYE_HEIGHT_CM],
                "rotation": [0.0, -2.0, 0.0],
            },
            {
                "id": f"{short}_02_inspection_nook",
                "area_id": area_id,
                "map": map_pkg,
                "description": f"{layout.get('display_name', area_id)} InspectionNook looking into multi-story atrium",
                "position": [float(nook[0]), float(nook[1]), EYE_HEIGHT_CM],
                "rotation": [0.0, 8.0, 0.0],
            },
            {
                "id": f"{short}_03_atrium_verticality",
                "area_id": area_id,
                "map": map_pkg,
                "description": f"{layout.get('display_name', area_id)} central atrium looking up toward mezzanines and overhead gantries",
                "position": [float(guard[0]), float(guard[1]), EYE_HEIGHT_CM],
                "rotation": [0.0, 18.0, 15.0],
            },
            {
                "id": f"{short}_04_extraction_beacon",
                "area_id": area_id,
                "map": map_pkg,
                "description": f"{layout.get('display_name', area_id)} extraction zone, terminal, and emerald beacon",
                "position": [float(ext[0]), float(ext[1]), EYE_HEIGHT_CM],
                "rotation": [0.0, -4.0, 90.0],
            },
        ])
    return views


FPS_VIEWS = _build_default_fps_views()


def _arg_value(args, flag, default=None):
    if flag not in args:
        return default
    index = args.index(flag)
    if index + 1 >= len(args):
        raise ValueError(f"{flag} requires a value")
    return args[index + 1]


def build_capture_plan(argv=None):
    args = sys.argv if argv is None else argv
    area_id = _arg_value(args, "--area-id")
    width = int(_arg_value(args, "--width", DEFAULT_WIDTH))
    height = int(_arg_value(args, "--height", DEFAULT_HEIGHT))
    output_dir = Path(_arg_value(args, "--output-dir", str(DEFAULT_OUTPUT_DIR)))
    if width <= 0 or height <= 0:
        raise ValueError("Screenshot width and height must be positive integers")
    views = [view for view in FPS_VIEWS if area_id is None or view["area_id"] == area_id]
    if not views:
        raise ValueError(f"No FPS review views registered for area_id={area_id!r}")
    return {
        "area_id": area_id,
        "width": width,
        "height": height,
        "output_dir": output_dir,
        "views": views,
    }


def run_capture(argv=None):
    import unreal

    plan = build_capture_plan(argv)
    output_dir = plan["output_dir"]
    output_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = output_dir / "capture-manifest.json"
    views = plan["views"]
    width, height = plan["width"], plan["height"]

    state = {
        "index": 0,
        "loaded_map": None,
        "camera": None,
        "phase": "prepare",
        "ready_at": 0.0,
        "task": None,
        "captured": [],
        "started": time.monotonic(),
        "callback": None,
    }

    def finish(error=None):
        if state["camera"] is not None:
            try:
                unreal.get_editor_subsystem(unreal.EditorActorSubsystem).destroy_actor(state["camera"])
            except Exception:
                pass
            state["camera"] = None
        payload = {
            "status": "failed" if error else "captured",
            "eye_height_cm": EYE_HEIGHT_CM,
            "resolution": [width, height],
            "count": len(state["captured"]),
            "images": state["captured"],
            "error": error,
        }
        manifest_path.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
        if state["callback"] is not None:
            unreal.unregister_slate_post_tick_callback(state["callback"])
        unreal.EditorPythonScripting.set_keep_python_script_alive(False)
        if error:
            unreal.log_error("FPS_CAPTURE_FAILED: " + error)
        else:
            unreal.log(f"FPS_CAPTURE_COMPLETE: {len(state['captured'])} screenshots in {output_dir}")

    def tick(_delta):
        try:
            if time.monotonic() - state["started"] > 300:
                raise RuntimeError("FPS screenshot capture timed out after 300s")
            if state["index"] >= len(views):
                finish()
                return

            view = views[state["index"]]
            filename = output_dir / f"{view['id']}.png"

            if state["phase"] == "prepare":
                level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
                actor_subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)

                if state["loaded_map"] != view["map"]:
                    state["camera"] = None
                    if not level_subsystem.load_level(view["map"]):
                        raise RuntimeError("Unable to load level for FPS review: " + view["map"])
                    state["loaded_map"] = view["map"]

                if state["camera"] is not None:
                    try:
                        actor_subsystem.destroy_actor(state["camera"])
                    except Exception:
                        pass
                    state["camera"] = None

                roll, pitch, yaw = view["rotation"]
                pos = unreal.Vector(*view["position"])
                rot = unreal.Rotator(pitch=pitch, yaw=yaw, roll=roll)
                camera = actor_subsystem.spawn_actor_from_class(unreal.CameraActor, pos, rot)
                if not camera:
                    raise RuntimeError("Could not spawn FPS review CameraActor for " + view["id"])
                camera.set_actor_label("DirectorReviewCamera")
                try:
                    cam_comp = camera.get_camera_component()
                    cam_comp.set_field_of_view(90.0)
                except Exception:
                    pass
                try:
                    unreal.EditorLevelLibrary.set_level_viewport_camera_info(pos, rot)
                except Exception:
                    pass
                state["camera"] = camera
                state["ready_at"] = time.monotonic() + 2.0
                state["phase"] = "capture"

            elif state["phase"] == "capture" and time.monotonic() >= state["ready_at"]:
                task = unreal.AutomationLibrary.take_high_res_screenshot(
                    width, height, str(filename), state["camera"], delay=0.5,
                )
                if not task or not task.is_valid_task():
                    raise RuntimeError("Viewport could not schedule high-res screenshot: " + view["id"])
                state["task"] = task
                state["phase"] = "wait"

            elif state["phase"] == "wait" and state["task"].is_task_done():
                if not filename.is_file() or filename.stat().st_size == 0:
                    raise RuntimeError("Screenshot completed without writing an image: " + str(filename))
                state["captured"].append({
                    "id": view["id"],
                    "area_id": view["area_id"],
                    "map": view["map"],
                    "description": view["description"],
                    "position": view["position"],
                    "rotation": view["rotation"],
                    "file": str(filename),
                })
                state["index"] += 1
                state["phase"] = "prepare"
        except Exception:
            finish(traceback.format_exc())

    unreal.EditorPythonScripting.set_keep_python_script_alive(True)
    state["callback"] = unreal.register_slate_post_tick_callback(tick)


if __name__ == "__main__":
    run_capture()
