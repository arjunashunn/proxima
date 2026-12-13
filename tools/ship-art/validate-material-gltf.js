"use strict";
const fs=require("node:fs"),path=require("node:path"),assert=require("node:assert/strict");
const dir=path.resolve(__dirname,"../../content/ship-art/materials");
const gltf=JSON.parse(fs.readFileSync(path.join(dir,"material-swatches.gltf"),"utf8"));
const meta=JSON.parse(fs.readFileSync(path.join(dir,"materials.json"),"utf8"));
assert.equal(gltf.asset.version,"2.0");
assert.equal(gltf.materials.length,Object.keys(meta.materials).length);
const buffer=Buffer.from(gltf.buffers[0].uri.split(",")[1],"base64");
assert.equal(buffer.length,gltf.buffers[0].byteLength);
for(const view of gltf.bufferViews) {
  assert(view.byteOffset>=0&&view.byteLength>0&&view.byteOffset+view.byteLength<=buffer.length);
  assert.equal(view.byteOffset%4,0,"buffer view alignment");
}
for(const name of Object.keys(meta.materials)) {
  const index=gltf.materials.findIndex(m=>m.name===`M_Kit_${name}`);
  assert(index>=0,`${name} material missing`);
  const material=gltf.materials[index],pbr=material.pbrMetallicRoughness;
  assert.equal(pbr.metallicFactor,1); assert.equal(pbr.roughnessFactor,1);
  const uri=slot=>gltf.images[gltf.textures[slot.index].source].uri;
  assert.equal(uri(pbr.baseColorTexture),`T_Kit_${name}_BaseColor.png`);
  assert.equal(uri(pbr.metallicRoughnessTexture),`T_Kit_${name}_MetallicRoughness.png`);
  assert.equal(uri(material.normalTexture),`T_Kit_${name}_Normal.png`);
  for(const slot of [pbr.baseColorTexture,pbr.metallicRoughnessTexture,material.normalTexture])
    assert(fs.existsSync(path.join(dir,uri(slot))),`${name}: missing texture`);
  const mesh=gltf.meshes.find(m=>m.name===`Swatch_${name}`);
  assert(mesh&&mesh.primitives[0].material===index);
  assert.deepEqual(mesh.primitives[0].attributes,{POSITION:0,NORMAL:1,TEXCOORD_0:2});
}
for(let i=0;i<6;i++) assert(buffer.readUInt16LE(128+i*2)<4,"index exceeds vertex count");
console.log(`glTF ${gltf.asset.version}: ${gltf.materials.length} PBR swatches, texture slots and buffer ranges pass.`);
console.log("Structural checks only, not a full Khronos conformance check or physically based render.");
