"use strict";
const {test} = require("node:test");
const assert = require("node:assert/strict");
const {spawnSync} = require("node:child_process");
const fs = require("node:fs");
const path = require("node:path");
const script = path.join(__dirname, "character-pack.js");
const characterPack = require(script);
const run = (...args) => spawnSync(process.execPath, [script, ...args], {encoding:"utf8"});

test("locked source and dry-run plan are verifiable without writing assets", () => {
  const result = run("--plan");
  assert.equal(result.status, 0, result.stderr);
  assert.match(result.stdout, /Verified 128 source files/);
  assert.match(result.stdout, /Ignored editor-only developer metadata string: \/Game\/Developers\//);
  assert.doesNotMatch(result.stdout, /Unresolved package string/);
  assert.match(result.stdout, /Destination .*: \d+ new, \d+ already identical/);
});

test("installation is blocked without verified license and ownership confirmation", () => {
  const result = run("--install");
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /requires --confirm-verified-epic-entitlement-and-project-ownership/);
});

test("dependencies ignores /Game/Developers/ metadata while flagging missing non-developer packages", () => {
  const lock = JSON.parse(fs.readFileSync(characterPack.lockPath, "utf8"));
  const deps = characterPack.dependencies(lock);
  assert.deepEqual(deps.missing, []);
  assert.ok(deps.ignoredDeveloper.length >= 3);
  assert.ok(deps.ignoredDeveloper.every(ref => ref.startsWith("/Game/Developers/")));

  const incompleteLock = {
    ...lock,
    files: lock.files.filter(file => !file.path.endsWith("SKM_Quinn_Simple.uasset"))
  };
  const incompleteDeps = characterPack.dependencies(incompleteLock);
  assert.ok(incompleteDeps.missing.includes("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple"));
});

test("unknown mode is rejected", () => {
  const result = run("--unknown");
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /Use --verify/);
});

