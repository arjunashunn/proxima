"""Launch one isolated placeholder import under a no-child Windows job."""
import json
import os
import re
import sys
from pathlib import Path

from no_compile_job import run_restricted
import crew_import_probe
import import_placeholder_crew

ROOT = Path(__file__).resolve().parents[2]
EDITOR = ROOT / "UnrealEngine" / "Engine" / "Binaries" / "Win64" / "UnrealEditor-Cmd.exe"
SCRIPT = Path(__file__).resolve().parent / "import_placeholder_crew.py"
SANDBOX = import_placeholder_crew.SANDBOX


def main(name):
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,48}", name):
        raise RuntimeError("Sandbox name must contain only letters, digits, _ or -")
    crew_import_probe.verify_sources()
    if not EDITOR.is_file():
        raise RuntimeError("Prebuilt editor missing; no build will be attempted")
    if SANDBOX.is_symlink() or getattr(SANDBOX, "is_junction", lambda: False)():
        raise RuntimeError("Sandbox root cannot be a symlink or junction")
    SANDBOX.mkdir(exist_ok=True)
    project_dir = SANDBOX / name
    project_dir.mkdir()  # exclusively created; never reuse existing evidence
    project = project_dir / "CrewProbe.uproject"
    project.write_text(json.dumps({
        "FileVersion": 3, "EngineAssociation": "",
        "Description": "Original crew content-only sandbox; not the game",
        "Plugins": [{"Name": "PythonScriptPlugin", "Enabled": True},
                    {"Name": "EditorScriptingUtilities", "Enabled": True}],
    }, indent=2) + "\n", encoding="utf-8")
    env = os.environ.copy()
    env.update({"UE_SKIP_UBT_SDK_SETUP": "1", "CREW_PLACEHOLDER_SANDBOX_DIR": str(project_dir),
                "TEMP": str(project_dir), "TMP": str(project_dir),
                "UE-LocalDataCachePath": str(project_dir / "DerivedDataCache")})
    arguments = [str(project), "-run=pythonscript", "-script=" + str(SCRIPT),
                 "-unattended", "-nop4", "-nosplash", "-NoCompile", "-NoCompileEditor",
                 "-NoShaderCompile", "-NullRHI", "-NoSound", "-NoAnalytics",
                 "-NoCrashReports", "-notraceserver", "-DDC=(Local)",
                 "-abslog=" + str(project_dir / "editor.log")]
    evidence = project_dir / "launch.json"
    with evidence.open("x", encoding="utf-8") as file:
        json.dump({"status": "started", "executable": str(EDITOR), "arguments": arguments,
                   "process_guard": "suspended launch; one-process non-breakaway job",
                   "limits": "Cannot detect compilation inside editor or external services."}, file, indent=2)
    def record_process(pid):
        with (project_dir / "process.json").open("x", encoding="utf-8") as file:
            json.dump({"editor_pid": pid, "launcher_pid": os.getpid(),
                       "status": "assigned-to-job-before-resume"}, file, indent=2)

    try:
        code = run_restricted(EDITOR, arguments, ROOT, env, 600, on_assigned=record_process)
    except Exception as error:
        with (project_dir / "exit.json").open("x", encoding="utf-8") as file:
            json.dump({"status": "guarded-launch-failed", "error": str(error)}, file, indent=2)
        raise
    marker = project_dir / "original-crew-placeholder-result.json"
    status = json.loads(marker.read_text(encoding="utf-8")).get("status") if marker.exists() else None
    with (project_dir / "exit.json").open("x", encoding="utf-8") as file:
        json.dump({"editor_exit": code, "result_status": status}, file, indent=2)
    if code != 0 or status != "placeholder-sandbox-only-not-gameplay-approved":
        raise RuntimeError(f"Import did not complete (editor exit {code}, result {status}); preserve {project_dir}")
    print(f"Sandbox import completed: {project_dir}; no gameplay approval.")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Supply one new sandbox name")
    main(sys.argv[1])
