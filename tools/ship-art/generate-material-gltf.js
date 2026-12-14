"use strict";

// Standard glTF 2.0 PBR material swatches; no external model or asset library.
const fs=require("node:fs"),path=require("node:path");
const dir=path.resolve(__dirname,"../../content/ship-art/materials");
const meta=JSON.parse(fs.readFileSync(path.join(dir,"materials.json"),"utf8"));
const positions=[-.5,-.5,0,.5,-.5,0,.5,.5,0,-.5,.5,0];
const normals=[0,0,1,0,0,1,0,0,1,0,0,1];
const uv=[0,1,1,1,1,0,0,0],indices=[0,1,2,0,2,3];
const binary=Buffer.alloc(140);let offset=0;
for(const v of [...positions,...normals,...uv]) {binary.writeFloatLE(v,offset);offset+=4;}
for(const v of indices) {binary.writeUInt16LE(v,offset);offset+=2;}
const gltf={
  asset:{version:"2.0",generator:"Proxima original material studies"},
  scene:0,scenes:[{nodes:[]}],nodes:[],meshes:[],materials:[],images:[],textures:[],
  samplers:[{wrapS:10497,wrapT:10497,minFilter:9987,magFilter:9729}],
  buffers:[{byteLength:binary.length,uri:`data:application/octet-stream;base64,${binary.toString("base64")}`}],
  bufferViews:[
    {buffer:0,byteOffset:0,byteLength:48,target:34962},
    {buffer:0,byteOffset:48,byteLength:48,target:34962},
    {buffer:0,byteOffset:96,byteLength:32,target:34962},
    {buffer:0,byteOffset:128,byteLength:12,target:34963}
  ],
  accessors:[
    {bufferView:0,componentType:5126,count:4,type:"VEC3",min:[-.5,-.5,0],max:[.5,.5,0]},
    {bufferView:1,componentType:5126,count:4,type:"VEC3"},
    {bufferView:2,componentType:5126,count:4,type:"VEC2"},
    {bufferView:3,componentType:5123,count:6,type:"SCALAR"}
  ]
};
for(const name of Object.keys(meta.materials)) {
  const index=gltf.materials.length, textureIndices=[];
  for(const kind of ["BaseColor","MetallicRoughness","Normal"]) {
    const uri=`T_Kit_${name}_${kind}.png`;
    if(!fs.existsSync(path.join(dir,uri))) throw Error(`Missing ${uri}`);
    const image=gltf.images.push({name:`${name}_${kind}`,uri})-1;
    textureIndices.push(gltf.textures.push({sampler:0,source:image})-1);
  }
  gltf.materials.push({name:`M_Kit_${name}`,pbrMetallicRoughness:{
    baseColorFactor:[1,1,1,1],baseColorTexture:{index:textureIndices[0]},
    metallicFactor:1,roughnessFactor:1,metallicRoughnessTexture:{index:textureIndices[1]}
  },normalTexture:{index:textureIndices[2],scale:1}});
  const mesh=gltf.meshes.push({name:`Swatch_${name}`,primitives:[{
    attributes:{POSITION:0,NORMAL:1,TEXCOORD_0:2},indices:3,material:index,mode:4
  }]})-1;
  const node=gltf.nodes.push({name:`Swatch_${name}`,mesh,translation:[index*1.25,0,0]})-1;
  gltf.scenes[0].nodes.push(node);
}
fs.writeFileSync(path.join(dir,"material-swatches.gltf"),JSON.stringify(gltf,null,2)+"\n");
console.log(`Generated ${gltf.materials.length} glTF 2.0 metallic-roughness material swatches.`);
