/* A small glTF 2.0 binary reader for the offline BEM viewer. Both hosts pass
   opaque session IDs. URIs, extensions and names inside glTF are never fetched. */
'use strict';
window.BemGltf = (() => {
  const types = {5120:Int8Array,5121:Uint8Array,5122:Int16Array,5123:Uint16Array,5125:Uint32Array,5126:Float32Array};
  const sizes = {SCALAR:1,VEC2:2,VEC3:3,VEC4:4,MAT4:16};
  const finite = values => values.every(Number.isFinite);
  const identity = [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1];
  function check(condition, reason) {
    if (!condition) throw new Error('glTF · ' + reason);
  }
  const natural = n => Number.isSafeInteger(n) && n >= 0;
  async function bytes(id, blob) {
    check(/^(?:game|motion)-\d+\.bin$/.test(blob), 'invalid session entry');
    const response = await fetch('/data/'+encodeURIComponent(id)+'/'+blob);
    check(response.ok, 'missing file');
    return new Uint8Array(await response.arrayBuffer());
  }

  // Convert node matrices to TRS. Keep reflections in X so that the rotation
  // extracted from the three unit vectors always has positive determinant.
  function decompose(m) {
    check(m.length === 16 && finite(m), 'node matrix');
    let sx = Math.hypot(m[0],m[1],m[2]), sy = Math.hypot(m[4],m[5],m[6]), sz = Math.hypot(m[8],m[9],m[10]);
    if (m[0]*(m[5]*m[10]-m[6]*m[9]) - m[4]*(m[1]*m[10]-m[2]*m[9]) + m[8]*(m[1]*m[6]-m[2]*m[5]) < 0) sx *= -1;
    if (!sx || !sy || !sz) return [0,0,0,1,m[12],m[13],m[14],sx,sy,sz];
    const a=m[0]/sx,b=m[4]/sy,c=m[8]/sz,d=m[1]/sx,e=m[5]/sy,f=m[9]/sz,g=m[2]/sx,h=m[6]/sy,i=m[10]/sz;
    let s,q;
    if (a+e+i>0) {
      s=Math.sqrt(1+a+e+i)*2; q=[(h-f)/s,(c-g)/s,(d-b)/s,s/4];
    } else if (a>e && a>i) {
      s=Math.sqrt(1+a-e-i)*2; q=[s/4,(d+b)/s,(c+g)/s,(h-f)/s];
    } else if (e>i) {
      s=Math.sqrt(1+e-a-i)*2; q=[(d+b)/s,s/4,(f+h)/s,(c-g)/s];
    } else {
      s=Math.sqrt(1+i-a-e)*2; q=[(c+g)/s,(f+h)/s,s/4,(d-b)/s];
    }
    return [...q,m[12],m[13],m[14],sx,sy,sz];
  }

  function graph(doc) {
    const nodes=doc.nodes;
    check(Array.isArray(nodes) && nodes.length>0 && nodes.length<=16384, 'node count');
    const parents = new Int32Array(nodes.length).fill(-1);
    const order = [], indices = new Int32Array(nodes.length).fill(-1);
    for (let i=0; i<nodes.length; i++) for (const child of nodes[i].children || []) {
      check(natural(child) && child<nodes.length && parents[child]===-1,'node hierarchy');
      parents[child]=i;
    }
    const roots=doc.scenes?.[doc.scene ?? 0]?.nodes;
    const visible = new Set(roots || []);
    const visit=[];
    for (let i=0; i<nodes.length; i++) if (parents[i]===-1) visit.push(i);
    for (let i=0; i<visit.length; i++) {
      const n=visit[i], node=nodes[n], parent=indices[parents[n]] ?? -1;
      const name=String(node.name || 'node_'+n);
      const path=parent===-1 ? name : order[parent].path+'/'+name;
      check(path.length<=4096,'node path');
      const rest = node.matrix ? decompose(node.matrix)
        : [...(node.rotation || [0,0,0,1]), ...(node.translation || [0,0,0]), ...(node.scale || [1,1,1])];
      check(rest.length===10 && finite(rest),'node transform');
      // Unity and glTF differ by a reflection about X. Preserve the Unity
      // basis for BEM rest poses, palettes, mesh data and animation tracks.
      for (const k of [1,2,4]) rest[k] *= -1;
      indices[n]=order.length;
      order.push({name,path,parent,rest,node:n,active:!roots || visible.has(n) || !!order[parent]?.active});
      for (const child of node.children || []) visit.push(child);
    }
    check(order.length===nodes.length,'cyclic nodes');
    return {order,indices};
  }

  class BinaryModel {
    static async open(id, file) {
      const model = new BinaryModel(id, file, await bytes(id,file.blob));
      // Geometry and tracks can occupy separate local buffers. Texture-only
      // buffers are left cold until a material actually references them.
      let total=0;
      for (const a of model.doc.accessors || []) {
        const buffer = model.doc.bufferViews?.[a.bufferView]?.buffer;
        if (buffer == null || model.buffers.has(buffer)) continue;
        const length=model.doc.buffers[buffer]?.byteLength;
        check(natural(length) && (total+=length)<=256*1024*1024,'geometry size');
        const data=await bytes(id,file.buffers?.[buffer]);
        check(data.length===length,'geometry length');
        model.buffers.set(buffer,data);
      }
      return model;
    }

    constructor(id, file, raw) {
      check(raw.byteLength>=24 && raw.byteLength<=256*1024*1024,'file size');
      this.id=id;
      this.file=file;
      const view=new DataView(raw.buffer,raw.byteOffset,raw.byteLength);
      const u32=i=>view.getUint32(i,true);
      check(u32(0)===0x46546c67 && u32(4)===2 && u32(8)===raw.byteLength,'GLB header');
      check(u32(16)===0x4e4f534a && u32(12)<=16*1024*1024 && u32(12)+20<=raw.length,'JSON chunk');
      const doc=this.doc=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(raw.subarray(20,20+u32(12))));
      check(doc.asset?.version==='2.0','version');
      this.buffers=new Map();
      this.cache=new Map();
      this.decoded=0;
      for (let at=20+u32(12); at<raw.length;) {
        check(at+8<=raw.length,'chunk header');
        const size=u32(at), type=u32(at+4);
        at+=8;
        check(size<=raw.length-at,'chunk size');
        if (type===0x004e4942) {
          check(!this.buffers.has(0),'extra binary chunk');
          this.buffers.set(0,raw.subarray(at,at+size));
        }
        at+=size;
      }
      Object.assign(this,graph(doc));
    }

    view(index) {
      const view=this.doc.bufferViews?.[index];
      const data=this.buffers.get(view?.buffer);
      const start=view?.byteOffset ?? 0, length=view?.byteLength;
      check(data && natural(start) && natural(length) && start+length<=data.byteLength,'buffer view');
      return data.subarray(start,start+length);
    }

    read(index,type,integer=false) {
      const a=this.doc.accessors?.[index], count=a?.count, components=sizes[type];
      check(a && a.type===type && natural(count) && count>0 && !a.sparse,'unsupported accessor');
      const Source=types[a.componentType];
      check(Source && (!integer || (!a.normalized && [5121,5123,5125].includes(a.componentType))),'component type');
      if (this.cache.has(index)) return this.cache.get(index);
      const buffer=this.view(a.bufferView), start=a.byteOffset ?? 0;
      const width=Source.BYTES_PER_ELEMENT, packed=components*width;
      const stride=this.doc.bufferViews[a.bufferView].byteStride ?? packed;
      check(natural(stride) && stride>=packed && stride%width===0 && natural(start) &&
            (buffer.byteOffset+start)%width===0 && start+(count-1)*stride+packed<=buffer.byteLength,'accessor extent');
      check((this.decoded+=count*components*4)<=384*1024*1024,'decoded size');
      const values=new Source(buffer.buffer,buffer.byteOffset+start,((count-1)*stride+packed)/width);
      let result=values;
      if (stride!==packed || a.normalized || (!integer && Source!==Float32Array)) {
        result=integer ? new Source(count*components) : new Float32Array(count*components);
        const denominator=a.normalized ? ({5120:127,5121:255,5122:32767,5123:65535})[a.componentType] : 0;
        for (let row=0, i=0; row<count; row++) for (let j=0;j<components;j++) {
          const v=values[row*stride/width+j];
          result[i++]=denominator ? Math.max(-1,v/denominator) : v;
        }
      }
      check(integer || finite(result),'non-finite values');
      this.cache.set(index,result);
      return result;
    }

    image(material) {
      const texture=this.doc.textures?.[material?.pbrMetallicRoughness?.baseColorTexture?.index];
      const index=texture?.extensions?.EXT_texture_webp?.source ?? texture?.source;
      const image=this.doc.images?.[index];
      if (!image) return null;
      const view=this.doc.bufferViews?.[image.bufferView];
      const embedded=view && this.buffers.has(view.buffer);
      const blob=view ? this.file.buffers?.[view.buffer] : this.file.images?.[index];
      if (!embedded && !/^(?:game)-\d+\.bin$/.test(blob)) return null;
      const offset=view?.byteOffset ?? 0, size=view?.byteLength;
      check(natural(offset) && (size===undefined || natural(size)), 'image extent');
      return {source:index,name:String(image.name || ''),family:'image',srgb:true,
              blob:embedded ? this.view(image.bufferView) : blob,
              offset:embedded ? 0 : offset,size,mime:image.mimeType};
    }

    skin(index) {
      const skin=this.doc.skins?.[index];
      if (!skin) return null;
      const bones=skin.joints.map(n=>this.indices[n]);
      check(bones.length && bones.length<=4096 && bones.every(n=>natural(n) && n<this.order.length),'skin joints');
      const values=skin.inverseBindMatrices == null ? null : this.read(skin.inverseBindMatrices,'MAT4');
      check(!values || values.length===bones.length*16,'bind poses');
      const bindposes=bones.map((_,i)=>{
        if (!values) return identity;
        const m=values.slice(i*16,i*16+16);
        for (const k of [1,2,3,4,8,12]) m[k]*=-1;
        return m;
      });
      return {bones,bindposes};
    }
  }
  BinaryModel.identity=identity;
  return BinaryModel;
})();
