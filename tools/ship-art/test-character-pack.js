"use strict";
const {test} = require("node:test");
const assert = require("node:assert/strict");
const {spawnSync} = require("node:child_process");
const path = require("node:path");
const script = path.join(__dirname, "character-pack.js");
const run = (...args) => spawnSync(process.execPath, [script, ...args], {encoding:"utf8"});

test("locked source and dry-run plan are verifiable without writing assets", () => {
  const result = run("--plan");
  assert.equal(result.status, 0, result.stderr);
  assert.match(result.stdout, /Verified 128 source files/);
  assert.match(result.stdout, /Destination .*: \d+ new, \d+ already identical/);
});

test("installation is blocked without verified license and ownership confirmation", () => {
  const result = run("--install");
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /requires --confirm-verified-epic-entitlement-and-project-ownership/);
});

test("installation remains blocked for unresolved references even with the former override", () => {
  const result = run("--install", "--confirm-verified-epic-entitlement-and-project-ownership", "--acknowledge-unresolved-package-strings");
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /blocked: unresolved package strings/);
});

test("unknown mode is rejected", () => {
  const result = run("--unknown");
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /Use --verify/);
});
