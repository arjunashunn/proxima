import { test } from 'node:test';
import assert from 'node:assert/strict';
import { existsSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const python = join(root, 'UnrealEngine', 'Engine', 'Binaries', 'ThirdParty', 'Python3', 'Win64', 'python.exe');
const editorDir = join(root, 'tools', 'content-validator', 'editor');

function runPython(code) {
  const result = spawnSync(python, ['-B', '-c', code], {
    cwd: root, encoding: 'utf8', env: { ...process.env, PYTHONDONTWRITEBYTECODE: '1', ICON_EDITOR_DIR: editorDir },
  });
  assert.equal(result.status, 0, result.stderr || result.error?.message);
}

test('editor import lock accepts actual sources and rejects changed identity, mappings, hashes and paths',
  { skip: !existsSync(python) }, () => {
    runPython(`
import copy, json, os, sys
sys.path.insert(0, os.environ["ICON_EDITOR_DIR"])
import icon_import_contract as c
entries = c.load_manifest()
assert len(entries) == 11
document = json.loads(c.MANIFEST.read_text(encoding="utf-8"))
mutations = []
x = copy.deepcopy(document); x["manifest_version"] = "1.3.0"; mutations.append(x)
x = copy.deepcopy(document); x["assets"][1]["icon_key"] = x["assets"][0]["icon_key"]; mutations.append(x)
x = copy.deepcopy(document); x["assets"][1]["proposed_unreal_package"] = x["assets"][0]["proposed_unreal_package"]; mutations.append(x)
x = copy.deepcopy(document); x["assets"][0]["source_path"] = "content/game/icons/shipboard/../../other.png"; mutations.append(x)
x = copy.deepcopy(document); x["assets"][0]["sha256"] = "0" * 64; mutations.append(x)
for value in mutations:
    try: c.validate_entries(c.ROOT, value)
    except (ValueError, FileNotFoundError): pass
    else: raise AssertionError("invalid mapping passed")
try: c.validate_project(c.ROOT, c.ROOT)
except (ValueError, FileNotFoundError): pass
else: raise AssertionError("game project accepted")
`);
  });

test('editor importer refuses an existing asset before touching it',
  { skip: !existsSync(python) }, () => {
    runPython(`
import os, sys, types
sys.path.insert(0, os.environ["ICON_EDITOR_DIR"])
u = types.ModuleType("unreal")
u.EditorAssetLibrary = types.SimpleNamespace(does_asset_exist=lambda path: True,
    does_directory_exist=lambda path: False)
sys.modules["unreal"] = u
import import_shipboard_icons as importer
entry = {"package": "/Game/ShipArt/ItemIcons/Shipboard/T_Icon_Handlamp"}
try: importer._check_destination(entry, importer.contract.ROOT)
except RuntimeError as error: assert "overwrite" in str(error)
else: raise AssertionError("existing asset accepted")
`);
  });

test('editor texture settings fail closed before import if engine capabilities are missing',
  { skip: !existsSync(python) }, () => {
    runPython(`
import os, sys, types
sys.path.insert(0, os.environ["ICON_EDITOR_DIR"])
u = types.ModuleType("unreal")
u.TextureCompressionSettings = types.SimpleNamespace(TC_EDITOR_ICON="rgba8")
u.TextureGroup = types.SimpleNamespace(TEXTUREGROUP_UI="ui")
sys.modules["unreal"] = u
import import_shipboard_icons as importer
assert importer._texture_settings() == ("rgba8", "ui")
u.TextureCompressionSettings = types.SimpleNamespace()
try: importer._texture_settings()
except RuntimeError as error: assert "RGBA8/UI" in str(error)
else: raise AssertionError("missing compression mode accepted")
`);
  });
