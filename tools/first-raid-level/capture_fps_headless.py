"""Headless GPU FPS eye-level (Z=165cm) screenshot capture via SceneCapture2D + ExportRenderTarget.

Runs under UnrealEditor-Cmd.exe (WITHOUT -NullRHI) so D3D12 renders full PBR + lighting + post-process
without needing an interactive editor Slate viewport.
"""

import json
import sys
from pathlib import Path

import unreal

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from capture_fps_views import DEFAULT_OUTPUT_DIR, FPS_VIEWS


def main():
    output_dir = DEFAULT_OUTPUT_DIR
    output_dir.mkdir(parents=True, exist_ok=True)
    width, height = 1280, 720

    level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    editor_sub = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)

    loaded_map = None
    captured = []

    for view in FPS_VIEWS:
        if loaded_map != view["map"]:
            if not level_sub.load_level(view["map"]):
                raise RuntimeError("Failed to load level: " + view["map"])
            loaded_map = view["map"]

        world = editor_sub.get_editor_world()
        rt = unreal.RenderingLibrary.create_render_target2d(
            world, width, height, unreal.TextureRenderTargetFormat.RTF_RGBA8_SRGB
        )
        roll, pitch, yaw = view["rotation"]
        pos = unreal.Vector(*view["position"])
        rot = unreal.Rotator(pitch=pitch, yaw=yaw, roll=roll)
        cap_actor = actor_sub.spawn_actor_from_class(unreal.SceneCapture2D, pos, rot)
        if not cap_actor:
            raise RuntimeError("Failed to spawn SceneCapture2D for " + view["id"])
        try:
            comp = cap_actor.capture_component2d
            comp.set_editor_property("texture_target", rt)
            comp.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_TONE_CURVE_HDR)
            comp.set_editor_property("fov_angle", 90.0)
            comp.set_editor_property("capture_every_frame", False)
            comp.set_editor_property("capture_on_movement", False)
            pp = comp.get_editor_property("post_process_settings")
            pp.set_editor_property("override_auto_exposure_method", True)
            pp.set_editor_property("auto_exposure_method", unreal.AutoExposureMethod.AEM_MANUAL)
            pp.set_editor_property("override_auto_exposure_bias", True)
            pp.set_editor_property("auto_exposure_bias", 10.5)
            comp.set_editor_property("post_process_settings", pp)
            comp.capture_scene()
            comp.capture_scene()
            filename = f"{view['id']}.png"
            unreal.RenderingLibrary.export_render_target(world, rt, str(output_dir), filename)
            out_path = output_dir / filename
            if not out_path.is_file() or out_path.stat().st_size == 0:
                raise RuntimeError("ExportRenderTarget produced no file: " + str(out_path))
            captured.append({"id": view["id"], "map": view["map"], "file": str(out_path), "bytes": out_path.stat().st_size})
            unreal.log(f"FPS_HEADLESS_CAPTURED: {out_path} ({out_path.stat().st_size} bytes)")
        finally:
            actor_sub.destroy_actor(cap_actor)

    (output_dir / "manifest.json").write_text(json.dumps({"count": len(captured), "images": captured}, indent=2) + "\n", encoding="utf-8")
    unreal.log(f"FPS_HEADLESS_CAPTURE_COMPLETE: {len(captured)} images")


if __name__ == "__main__":
    main()
