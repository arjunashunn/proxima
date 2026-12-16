"use strict";

// Offline template-pack pinning and opt-in installation; never launches Unreal.
const fs = require("node:fs");
const path = require("node:path");
const crypto = require("node:crypto");
const repo = path.resolve(__dirname, "../..");
const source = path.join(repo, "UnrealEngine", "Templates", "TemplateResources", "High", "Characters", "Content");
const manifestPath = path.join(repo, "UnrealEngine", "Templates", "TemplateResources", "High", "Characters", "FeaturePack", "manifest.json");
const versionPath = path.join(repo, "UnrealEngine", "Engine", "Build", "Build.version");
const lockPath = path.join(repo, "content", "ship-art", "characters", "characters-high.lock.json");
const destination = path.join(repo, "Content", "Characters");
const sha = data => crypto.createHash("sha256").update(data).digest("hex");
const hashFile = file => sha(fs.readFileSync(file));

function walk(dir) {
  return fs.readdirSync(dir, {withFileTypes:true}).flatMap(entry => {
    const full = path.join(dir, entry.name);
    if (entry.isSymbolicLink()) throw Error(`Refusing symbolic link: ${full}`);
    return entry.isDirectory() ? walk(full) : [full];
  });
}
function capture() {
  const pack = JSON.parse(fs.readFileSync(manifestPath, "utf8"));
  if (pack.Ident !== "CharactersHigh" || pack.AdditionalFiles?.DestinationFilesFolder !== "Characters")
    throw Error("Unexpected feature-pack identity or destination");
  const files = walk(source).map(file => ({
    path: path.relative(source, file).split(path.sep).join("/"),
    bytes: fs.statSync(file).size,
    sha256: hashFile(file)
  })).sort((a,b) => a.path < b.path ? -1 : a.path > b.path ? 1 : 0);
  if (!files.length || files.some(file => !file.path.endsWith(".uasset")))
    throw Error("Unexpected empty feature pack or non-uasset source");
  return {
    schema: 1,
    featurePack: "CharactersHigh",
    destinationPackageRoot: "/Game/Characters",
    buildVersion: JSON.parse(fs.readFileSync(versionPath, "utf8")),
    featurePackManifestSha256: hashFile(manifestPath),
    files
  };
}
const DEVELOPER_PACKAGE_PREFIX = "/Game/Developers/";

function dependencies(lock) {
  const files = new Map(lock.files.map(f => [
    `/Game/Characters/${f.path.slice(0, -".uasset".length)}`, f.path
  ]));
  const queue = [
    "/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple",
    "/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple",
    "/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed"
  ];
  const seen = new Set(), missing = new Set(), ignoredDeveloper = new Set();
  while (queue.length) {
    const pkg = queue.pop();
    if (seen.has(pkg)) continue;
    seen.add(pkg);
    const relative = files.get(pkg);
    if (!relative) { missing.add(pkg); continue; }
    const text = fs.readFileSync(path.join(source, ...relative.split("/"))).toString("latin1");
    for (const ref of text.match(/\/Game\/[A-Za-z0-9_/]+/g) || []) {
      if (ref.startsWith(DEVELOPER_PACKAGE_PREFIX)) {
        ignoredDeveloper.add(ref);
        continue;
      }
      if (!seen.has(ref)) queue.push(ref);
    }
  }
  return {
    visited: seen.size,
    missing: [...missing].sort(),
    ignoredDeveloper: [...ignoredDeveloper].sort()
  };
}
function inspectDestination(lock) {
  const plan = {newFiles: [], existing: 0};
  for (const f of lock.files) {
    const dst = path.join(destination, ...f.path.split("/"));
    // Never follow a pre-existing link, even when it points within the project.
    let parent = dst;
    while (parent.startsWith(repo + path.sep)) {
      if (fs.existsSync(parent) && fs.lstatSync(parent).isSymbolicLink())
        throw Error(`Destination traverses a symbolic link: ${parent}`);
      parent = path.dirname(parent);
    }
    if (!fs.existsSync(dst)) plan.newFiles.push(f);
    else if (!fs.statSync(dst).isFile() || hashFile(dst) !== f.sha256)
      throw Error(`Destination conflict, refusing overwrite: ${dst}`);
    else plan.existing++;
  }
  return plan;
}
function main() {
  const mode = process.argv[2] || "--verify";
  if (!["--write-lock", "--verify", "--plan", "--install"].includes(mode))
    throw Error("Use --verify, --plan, --install, or --write-lock");
  const actual = capture();
  if (mode === "--write-lock") {
    fs.mkdirSync(path.dirname(lockPath), {recursive:true});
    fs.writeFileSync(lockPath, JSON.stringify(actual, null, 2) + "\n");
    console.log(`Pinned ${actual.files.length} files in ${lockPath}`);
    return;
  }
  const lock = JSON.parse(fs.readFileSync(lockPath, "utf8"));
  if (JSON.stringify(lock) !== JSON.stringify(actual))
    throw Error("Engine version, manifest, file set or file hashes changed; review before refreshing lock.");
  const deps = dependencies(lock);
  console.log(`Verified ${lock.files.length} source files; string-scan closure ${deps.visited} packages.`);
  for (const item of deps.ignoredDeveloper) console.log(`Ignored editor-only developer metadata string: ${item}`);
  for (const item of deps.missing) console.log(`Unresolved package string (not proven hard dependency): ${item}`);
  console.log("String scan cannot replace Unreal Asset Registry or cook validation.");
  if (mode === "--verify") return;
  const plan = inspectDestination(lock);
  console.log(`Destination ${destination}: ${plan.newFiles.length} new, ${plan.existing} already identical.`);
  if (mode === "--plan") return;
  if (!process.argv.includes("--confirm-verified-epic-entitlement-and-project-ownership"))
    throw Error("--install requires --confirm-verified-epic-entitlement-and-project-ownership after licensee verification.");
  if (deps.missing.length)
    throw Error("--install blocked: unresolved package strings require sandbox investigation; no override is available.");
  const created = [];
  try {
    for (const file of plan.newFiles) {
      const src = path.join(source, ...file.path.split("/"));
      const dst = path.join(destination, ...file.path.split("/"));
      fs.mkdirSync(path.dirname(dst), {recursive:true});
      fs.copyFileSync(src, dst, fs.constants.COPYFILE_EXCL);
      created.push({dst, sha256:file.sha256});
      if (hashFile(dst) !== file.sha256) throw Error(`Copy hash mismatch: ${dst}`);
    }
  } catch (error) {
    for (const file of created.reverse()) {
      if (fs.existsSync(file.dst) && hashFile(file.dst) === file.sha256) fs.unlinkSync(file.dst);
    }
    throw error;
  }
  console.log("Copied locked files; editor import, asset reference checks and cooking remain required.");
}
if (require.main === module) {
  try { main(); } catch (error) { console.error(error.message); process.exitCode = 1; }
} else {
  module.exports = { capture, dependencies, inspectDestination, lockPath };
}
