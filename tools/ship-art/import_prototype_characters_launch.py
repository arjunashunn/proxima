"""Run the character import without launching any child build processes."""
import os
from pathlib import Path

from no_compile_job import run_restricted

ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "content" / "ship-art" / "prototype-characters"
EDITOR = ROOT / "UnrealEngine" / "Engine" / "Binaries" / "Win64" / "UnrealEditor-Cmd.exe"
SCRIPT = Path(__file__).with_name("import_prototype_characters.py")

env = os.environ.copy()
env.update({
    "UE_SKIP_UBT_SDK_SETUP": "1",
    "TEMP": str(OUTPUT),
    "TMP": str(OUTPUT),
    "UE-LocalDataCachePath": str(OUTPUT / "DerivedDataCache"),
})
args = [
    str(ROOT / "proxima.uproject"), "-run=pythonscript", "-script=" + str(SCRIPT),
    "-unattended", "-nop4", "-nosplash", "-NoCompile", "-NoCompileEditor",
    "-NoShaderCompile", "-NullRHI", "-NoSound", "-NoAnalytics",
    "-NoCrashReports", "-notraceserver", "-DDC=(Local)",
    "-abslog=" + str(OUTPUT / "import-editor.log"),
]
code = run_restricted(EDITOR, args, ROOT, env, 600)
print("Editor exit code:", code)
if code != 0 or not (OUTPUT / "import-result.json").is_file():
    raise SystemExit("Import incomplete; inspect the editor log and preserve partial output")
