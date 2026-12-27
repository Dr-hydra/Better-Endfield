/* Apply the already resolved BEM selection to one local model. The model,
   materials and clip library all belong to the current scene and target. */
'use strict';
window.BemGame = (() => {
  const base=name=>String(name || '').replace(/ \(Instance\)$/,'');
  const projected=name=>/_(?:hairshadow|eyeshadow|eyewhiteshadow|faceshadow)_/i.test(name);
  const textureName=name=>base(name).toLowerCase();
  const colorMap=/(?:_d(?:_\d+)?$|albedo|basecolou?r|diffuse)/i;
  const flip=[1,-1,0,1];
  function rendererOf(component,renderers) {
    const paths=[component.rendererPath,...(component.rendererPathAliases || [])].filter(Boolean);
    if (paths.length) {
      const exact=renderers.filter(r=>paths.some(p=>r.path===p || r.path.endsWith('/'+p)));
      if (exact.length===1) return exact[0];
      if (exact.length>1) return null;
    }
    const names=new Set([component.name,component.rendererName,...(component.meshNameAliases || [])].filter(Boolean));
    const candidates=renderers.filter(r=>names.has(r.name) || names.has(r.mesh.name));
    return candidates.length===1 ? candidates[0] : null;
  }

  function sources(model,bem) {
    const renderers=[];
    if (!model) return renderers;
    for (let i=0;i<model.order.length;i++) {
      const {name,path,node,active}=model.order[i];
      const item=model.doc.nodes[node],mesh=model.doc.meshes?.[item.mesh];
      if (!mesh || !active) continue;
      const lod=path.match(/(?:^|[_/])lod(\d+)(?:\/|$)/i);
      if (lod && Number(lod[1])!==(bem.lod ?? 0)) continue;
      const skin=model.skin(item.skin);
      renderers.push({name,path,mesh,skin,node:i});
    }
    return renderers;
  }

  function reflect(values) {
    const data=values.slice();
    for (let i=0;i<data.length;i+=3) data[i]*=-1;
    return data;
  }

  function geometry(model,source,primitive) {
    if ((primitive.mode ?? 4)!==4) throw Error('Triangle mesh expected');
    const a=primitive.attributes;
    const positionsBlob=reflect(model.read(a.POSITION,'VEC3'));
    const vertexCount=positionsBlob.length/3;
    const normalsBlob=a.NORMAL!=null ? reflect(model.read(a.NORMAL,'VEC3')) : null;
    const uvsBlob=a.TEXCOORD_0!=null ? model.read(a.TEXCOORD_0,'VEC2') : null;
    if ((normalsBlob && normalsBlob.length!==positionsBlob.length) ||
        (uvsBlob && uvsBlob.length!==vertexCount*2)) throw Error('Inconsistent vertex streams');
    let indices=primitive.indices!=null ? model.read(primitive.indices,'SCALAR',true)
      : Uint32Array.from({length:vertexCount},(_,i)=>i);
    if (indices.length%3 || indices.some(n=>n>=vertexCount)) throw Error('Invalid triangle indices');
    if (indices instanceof Uint8Array) indices=Uint16Array.from(indices);
    let skin;
    if (source.skin && a.JOINTS_0!=null && a.WEIGHTS_0!=null) {
      const joints=model.read(a.JOINTS_0,'VEC4',true);
      const weightsBlob=model.read(a.WEIGHTS_0,'VEC4');
      if (joints.length!==vertexCount*4 || joints.length!==weightsBlob.length) throw Error('Invalid skin extent');
      for (let i=0;i<joints.length;i+=4) {
        let sum=0;
        for (let k=i;k<i+4;k++) {
          if (weightsBlob[k]<0 || (weightsBlob[k]>0 && joints[k]>=source.skin.bones.length)) throw Error('Invalid weight');
          sum+=weightsBlob[k];
        }
        if (sum<=0 || !Number.isFinite(sum)) throw Error('Unweighted vertex');
      }
      skin={...source.skin,jointsBlob:Uint16Array.from(joints),weightsBlob};
    } else skin=BemRig.rigid(source.node,vertexCount);
    return {positionsBlob,normalsBlob,uvsBlob,skin,vertexCount,indexSize:indices.BYTES_PER_ELEMENT,
            draws:[{indicesBlob:indices,count:indices.length,first:0,textures:[]}]};
  }

  function build(scene,model,id) {
    const bem=scene.bem,rig=new BemRig(bem,model);
    const parts=sources(model,bem), donors=new Map(), operations=new Map();
    for (const c of bem.components) {
      const renderer=rendererOf(c,parts);
      if (!renderer) continue;
      donors.set(c.id,renderer);
      operations.set(renderer,c);
    }
    const textures=scene.textures.slice(), imageIds=new Map();
    const texture=(renderer,slot,refs=[])=>{
      const primitive=renderer?.mesh.primitives[slot];
      const mat=model?.doc.materials?.[primitive?.material];
      const image=model?.image(mat);
      const candidates=refs.map(i=>textures[i]).filter(t=>t?.blob);
      // Texture-only edits replace their declared original, never a normal
      // map or a mask simply because that file appeared first in the BEM.
      const override=(image?.name && candidates.find(t=>textureName(t.originalName)===textureName(image.name)))
        || candidates.find(t=>colorMap.test(t.originalName || t.name));
      if (override) return {index:override.index,local:false};
      if (!image) return null;
      if (!imageIds.has(image.source)) {
        image.index=textures.length;
        imageIds.set(image.source,image.index);
        textures.push(image);
      }
      return {index:imageIds.get(image.source),local:true};
    };

    const supplied=new Set(), original=[];
    const missing=new Set(bem.components.filter(c=>c.operation==='keep' && !projected(c.name)).map(c=>c.id));
    for (const src of parts) {
      const component=operations.get(src);
      if (component && component.operation!=='keep') continue;
      if (projected(src.name) || /_(?:skill|vfxpart)_/i.test(src.name)) {
        if (component) missing.delete(component.id);
        continue;
      }
      // Unknown, unmatched geometry can be a different outfit. Only append
      // it if the target has at least one identified renderer in this model.
      if (!component && bem.components.length && !donors.size) continue;
      const seen=new Set();
      for (const [slot,primitive] of src.mesh.primitives.entries()) {
        try {
          // Game renderers sometimes draw a second material pass over exactly
          // the same triangles. This viewer has one base colour pass.
          const key=[primitive.attributes.POSITION,primitive.indices].join('/');
          if (seen.has(key)) continue;
          const mesh=geometry(model,src,primitive);
          const material=model.doc.materials?.[primitive.material];
          mesh.draws[0].tint=material?.pbrMetallicRoughness?.baseColorFactor;
          if (material?.alphaMode==='MASK') mesh.draws[0].cutoff=material.alphaCutoff ?? .5;
          const override=component?.keepOverrides?.find(o=>o.materialSlot===slot);
          const selected=texture(src,slot,override?.textureRefs);
          if (selected) {
            mesh.draws[0].textures=[selected.index];
            if (!selected.local) mesh.draws[0].uvTransform=flip;
          }
          original.push({...mesh,name:src.name,component:component?.id,native:true,local:true});
          seen.add(key);
          if (component) {
            supplied.add(component.id);
            missing.delete(component.id);
          }
        } catch (e) { scene.warnings.push('Local mesh omitted · '+e.message); }
      }
    }
    const replacements=[];
    for (const current of scene.meshes) {
      if (current.native && supplied.has(current.component)) continue;
      if (current.native) missing.delete(current.component);
      const donor=donors.get(current.component);
      const mesh={...current};
      if (!current.native) {
        mesh.skin=rig.bind(mesh.bemSkin,donors);
        if (!mesh.skin && donor && !mesh.bemSkin) mesh.skin=BemRig.rigid(donor.node,mesh.vertexCount);
        mesh.draws=mesh.draws.map(draw=>{
          if (!model) return draw;
          const source=donors.get(draw.materialComponent);
          const selected=texture(source,draw.materialSlot,draw.textureRefs);
          if (!selected) return draw;
          return {...draw,textures:[selected.index],uvTransform:selected.local ? flip : draw.uvTransform};
        });
      }
      replacements.push(mesh);
    }
    const meshes=[...replacements,...original].map((m,index)=>({...m,index}));
    const bound=meshes.filter(m=>m.skin).length;
    const clips=[];
    if (bound) {
      const embedded=model?.doc.animations || [];
      for (const [animation,clip] of embedded.entries())
        clips.push({name:clip.name || 'Animation '+(animation+1),animation,embedded:true});
      clips.push(...(scene.local?.clips || []));
    }
    const partial=missing.size>0;
    if (!bound) return {...scene,partial};
    const openEmbedded=model?.doc.animations?.length ? model : null;
    return {...scene,meshes,textures,partial,skeleton:rig.nodes,skeletonMirrored:true,
      nativeGame:true,initialPose:rig.evaluate(rig.rest.slice()),clips,
      loadAnimation:async clip=>{
        const source=clip.embedded ? openEmbedded : await BemGltf.open(id,clip);
        return rig.animation(source,clip.animation ?? 0);
      }};
  }

  async function prepare(scene,id) {
    if (scene.bem?.schema!==1) return scene;
    scene.warnings ??= [];
    if (scene.local?.model) {
      try { return build(scene,await BemGltf.open(id,scene.local.model),id); }
      catch (e) { scene.warnings.push('Base model omitted · '+e.message); }
    }
    try { return build(scene,null,id); }
    catch (e) {
      scene.warnings.push('Rig omitted · '+e.message);
      return {...scene,partial:true};
    }
  }
  return {prepare};
})();
