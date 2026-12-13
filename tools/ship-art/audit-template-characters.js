"use strict";

// Offline inventory only; does not copy, import, modify or approve Epic assets.
const fs = require("node:fs");
const path = require("node:path");
const root = path.resolve(__dirname, "../../UnrealEngine/Templates/TemplateResources/High/Characters/Content/Mannequins");
const target = path.resolve(__dirname, "../../Content/Characters/Mannequins");
const sources = [
  ["Meshes/SKM_Manny_Simple.uasset", "/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"],
  ["Meshes/SKM_Quinn_Simple.uasset", "/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple"],
  ["Meshes/SK_Mannequin.uasset", "/Game/Characters/Mannequins/Meshes/SK_Mannequin"],
  ["Anims/Unarmed/MM_Idle.uasset", "/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle"],
  ["Anims/Unarmed/Walk/MF_Unarmed_Walk_Fwd.uasset", "/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Fwd"],
  ["Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.uasset", "/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd"],
  ["Anims/Unarmed/BS_Idle_Walk_Run.uasset", "/Game/Characters/Mannequins/Anims/Unarmed/BS_Idle_Walk_Run"],
  ["Anims/Death/MM_Death_Front_01.uasset", "/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01"],
  ["Anims/Unarmed/ABP_Unarmed.uasset", "/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed"],
];
let missing = false;
for (const [file, packageName] of sources) {
  const source = path.join(root, ...file.split("/"));
  if (!fs.existsSync(source)) { console.error(`MISSING source ${source}`); missing=true; continue; }
  const data = fs.readFileSync(source);
  const bytes = data.toString("latin1");
  if (!bytes.includes(packageName)) { console.error(`MISSING embedded package ${packageName}`); missing=true; }
  if (file !== "Meshes/SK_Mannequin.uasset" &&
      !bytes.includes("/Game/Characters/Mannequins/Meshes/SK_Mannequin")) {
    console.error(`MISSING skeleton reference in ${file}`); missing=true;
  }
  const imported = fs.existsSync(path.join(target, ...file.split("/")));
  console.log(`${file}: ${data.length} bytes; ${packageName}; project file ${imported ? "present (unverified)" : "absent"}`);
  if(file.endsWith("ABP_Unarmed.uasset") && bytes.includes("CharacterMovement"))
    console.log("ABP_Unarmed contains CharacterMovement string; AActor sphere-root compatibility is unverified.");
}
const manifest=path.resolve(__dirname,"../../content/ship-art/characters/characters-high.lock.json");
const locked=JSON.parse(fs.readFileSync(manifest,"utf8"));
const stanceFiles=locked.files.filter(item=>/crouch|prone|crawl/i.test(item.path));
console.log(`Locked pack stance-name matches: ${stanceFiles.length}; filename search does not inspect actual animation poses.`);
const packRoot = path.resolve(__dirname, "../../UnrealEngine/Templates/TemplateResources/High/Characters/Content");
const references = [
  "/Game/Developers/Jeremie/MetaHuman/FootRoll/FootRoll_A",
  "/Game/Developers/Jeremie/MetaHuman/IKSpine/IKSpine_A_003",
  "/Game/Developers/Jeremie/MetaHuman/MetaHuman_ControlRig_Functions",
];
for (const reference of references) {
  const foundIn = locked.files.filter(item =>
    fs.readFileSync(path.join(packRoot, ...item.path.split("/"))).includes(Buffer.from(reference, "utf8"))
  ).map(item => item.path);
  const projectAsset = path.resolve(__dirname, "../../Content", ...reference.slice("/Game/".length).split("/")) + ".uasset";
  console.log(`${reference}: project file ${fs.existsSync(projectAsset) ? "present (unverified)" : "absent"}; embedded in ${foundIn.length ? foundIn.join(", ") : "no locked files"}`);
  const assetName = reference.split("/").pop();
  const prefix = `${reference}.${assetName}:RigVMFunctionLibrary.`;
  for (const item of foundIn) {
    const text = fs.readFileSync(path.join(packRoot, ...item.split("/"))).toString("latin1");
    const labels = new Set();
    let offset = 0;
    while ((offset = text.indexOf(prefix, offset)) !== -1) {
      const suffix = text.slice(offset + prefix.length).match(/^[\x20-\x7e]*/)[0];
      if (suffix) labels.add(suffix);
      offset += prefix.length;
    }
    if (labels.size) console.log(`  Embedded RigVMFunctionLibrary labels: ${[...labels].join("; ")}`);
  }
}
console.log("String inventory is not asset loading, animation compatibility, quality, entitlement, or redistribution approval.");
if (missing) process.exitCode = 1;
