/* Bind BEM meshes to a local skeleton. The source rig remains independent
   from a BEM 1.6 target rig, so edits cannot feed back into later frames. */
'use strict';
window.BemRig = (() => {
  const leaf=path=>path.split('/').pop();
  const identity=[0,0,0,1,0,0,0,1,1,1];

  function rotation(out,p,a,b,j=0) {
    const x=b[j],y=b[j+1],z=b[j+2],w=b[j+3];
    out[p]   = a[3]*x+a[0]*w+a[1]*z-a[2]*y;
    out[p+1] = a[3]*y-a[0]*z+a[1]*w+a[2]*x;
    out[p+2] = a[3]*z+a[0]*y-a[1]*x+a[2]*w;
    out[p+3] = a[3]*w-a[0]*x-a[1]*y-a[2]*z;
  }

  class Lookup {
    constructor() {
      this.paths=new Map();
      this.short=new Map();
      this.names=new Map();
    }
    add(path,index) {
      const put=(map,key)=>map.set(key,map.has(key) ? -1 : index);
      put(this.paths,path);
      put(this.short,path.slice(path.indexOf('/')+1));
      put(this.names,leaf(path));
    }
    get(path) {
      if (!path) return -1;
      const exact=this.paths.get(path) ?? this.short.get(path);
      if (exact!=null) return exact;
      const relative=path.slice(path.indexOf('/')+1);
      return this.paths.get(relative) ?? this.short.get(relative) ?? this.names.get(leaf(path)) ?? -1;
    }
  }

  function travelRatio(nodes) {
    const pelvis=nodes.find(n=>n.sourceRest && leaf(n.path)==='Bip001_Pelvis');
    if (pelvis && Math.abs(pelvis.sourceRest[5])>1e-5) {
      const ratio=pelvis.targetRest[5]/pelvis.sourceRest[5];
      if (ratio>0 && Number.isFinite(ratio)) return ratio;
    }
    let source=0,target=0;
    for (const n of nodes) if (n.sourceRest && /^Bip001_[LR]_(Calf|Foot)$/.test(leaf(n.path))) {
      source+=Math.hypot(...n.sourceRest.slice(4,7));
      target+=Math.hypot(...n.targetRest.slice(4,7));
    }
    return source>1e-5 && target>1e-5 ? target/source : 1;
  }

  class Rig {
    constructor(bem,model) {
      this.bem=bem;
      this.nodes=model ? [...model.order] : [];
      this.source=new Lookup();
      this.targets=new Map();
      this.drivers=[];
      this.offsets=[];
      for (let i=0;i<this.nodes.length;i++) this.source.add(this.nodes[i].path,i);
      const skeleton=bem.skeletons?.find(s=>s.resourceId===bem.resourceId);
      if (skeleton) this.append(skeleton.nodes);
      const root=bem.rootOffset;
      if (root?.path) this.offset(root.path,root.translation);
      for (const prop of bem.propOffsets || []) {
        if (prop.resourceId===bem.resourceId) this.offset(prop.anchorPath+'/'+prop.propName,prop.translation,prop.rotation);
      }
      this.rest=new Float32Array(this.nodes.length*10);
      this.nodes.forEach((n,i)=>this.rest.set(n.rest,i*10));
    }
    offset(path,translation,rotation) {
      const i=this.targets.get(path) ?? this.source.get(path);
      if (i>=0) this.offsets.push({p:i*10,translation,rotation});
    }
    append(nodes) {
      const sources=new Map(), ratio=travelRatio(nodes), nativeCount=this.nodes.length;
      const add=(path,parent,rest)=>{
        this.nodes.push({name:leaf(path),path,parent,rest});
        return this.nodes.length-1;
      };
      // The package's own source rest poses also allow a standalone animation
      // file to drive a 1.6 package when the base model is unavailable.
      for (const node of nodes) {
        if (!node.sourcePath || !node.sourceRest || sources.has(node.sourcePath)) continue;
        let i=this.source.get(node.sourcePath);
        if (i<0) {
          i=add(node.sourcePath,-1,node.sourceRest);
          this.source.add(node.sourcePath,i);
        }
        sources.set(node.sourcePath,{i,rest:node.sourceRest});
      }
      const children=new Map();
      for (const node of nodes) {
        if (!children.has(node.parent)) children.set(node.parent,[]);
        children.get(node.parent).push(node);
      }
      const queue=[...(children.get(null) || [])];
      for (let n=0;n<queue.length;n++) {
        const node=queue[n];
        if (this.targets.has(node.path)) throw Error('Duplicate BEM joint');
        const src=sources.get(node.driver==='follow_source' ? node.driverSourcePath : node.sourcePath);
        // Identity nodes with the same source path share the game's animated
        // transform. Package-only bones then follow their animated parent.
        if (node.driver==='identity' && node.sourcePath===node.path && src && src.i<nativeCount) {
          this.targets.set(node.path,src.i);
          for (const child of children.get(node.path) || []) queue.push(child);
          continue;
        }
        const parent=this.targets.get(node.parent) ?? (src ? this.nodes[src.i].parent : -1);
        const i=add(node.path,parent,node.targetRest);
        this.targets.set(node.path,i);
        for (const child of children.get(node.path) || []) queue.push(child);
        if (node.driver==='identity' || !src) continue;
        const a=src.rest,b=node.targetRest,basis=[];
        rotation(basis,0,b,[-a[0],-a[1],-a[2],a[3]]);
        const name=leaf(node.path);
        const locked=/^Bip001_(?:L_|R_)?(?:Spine|Neck|Head|Clavicle|UpperArm|Forearm|Hand|Finger|Thigh|Calf|Foot|Toe)(?:$|_|\d)/.test(name);
        this.drivers.push({source:src.i*10,target:i*10,a,b,basis,locked,ratio:name==='Bip001_Pelvis' ? ratio : 0});
      }
      if (queue.length!==nodes.length) throw Error('Incomplete BEM hierarchy');
    }

    evaluate(pose) {
      for (const {source:s,target:t,a,b,basis,locked,ratio} of this.drivers) {
        rotation(pose,t,basis,pose,s);
        if (locked) continue;
        const f=ratio || (a[7]!==0 ? b[7]/a[7] : 1);
        let x=(pose[s+4]-a[4])*f, y=(pose[s+5]-a[5])*f, z=(pose[s+6]-a[6])*f;
        if (!ratio) {
          const [qx,qy,qz,qw]=basis;
          const u=2*(qy*z-qz*y),v=2*(qz*x-qx*z),w=2*(qx*y-qy*x);
          x+=qw*u+qy*w-qz*v; y+=qw*v+qz*u-qx*w; z+=qw*w+qx*v-qy*u;
        }
        pose[t+4]=b[4]+x; pose[t+5]=b[5]+y; pose[t+6]=b[6]+z;
      }
      for (const {p,translation,rotation:q} of this.offsets) {
        for (let i=0;i<3;i++) pose[p+4+i]+=translation[i];
        if (q) rotation(pose,p,q,pose,p);
      }
      return pose;
    }

    // NativePreview skips shadow meshes, but a BEM palette can still borrow
    // their joints. Keep each joint paired with its own inverse bind matrix.
    // Never guess between namesakes or conflicting mesh spaces.
    sharedJoint(names,donors) {
      let match;
      for (const {skin} of donors.values()) {
        if (!skin) continue;
        for (let i=0;i<skin.bones.length;i++) {
          const bone=skin.bones[i],name=this.nodes[bone]?.name;
          if (!names.includes(name)) continue;
          const bind=skin.bindposes[i];
          if (this.source.names.get(name)!==bone || !bind) return null;
          if (match && (match.bone!==bone ||
              bind.some((v,k)=>Math.abs(v-match.bind[k])>1e-5))) return null;
          match={bone,bind};
        }
      }
      return match;
    }

    bind(skin,donors) {
      if (!skin) return null;
      const {jointsBlob,weightsBlob}=skin;
      const selected=skin.palettes?.find(p=>p.resourceId===this.bem.resourceId);
      if (selected) {
        const bones=selected.bonePaths.map(path=>this.targets.get(path));
        // Package palettes include added bones beyond the original donor list.
        if (bones.length && bones.every(Number.isInteger) && bones.length===selected.bindposes.length)
          return {jointsBlob,weightsBlob,bones,bindposes:selected.bindposes};
      }
      if (!skin.bones?.length) return null;
      const ui=this.bem.uiResource && this.bem.resourceId===this.bem.uiResource;
      const bones=[],bindposes=[];
      for (const b of skin.bones) {
        const donor=donors.get(b.component);
        const names=[b.name,...((ui ? b.uiAliases : b.worldAliases) || [])];
        if (!donor?.skin) {
          const shared=this.sharedJoint(names,donors);
          if (!shared) return null;
          bones.push(shared.bone);
          bindposes.push(shared.bind);
          continue;
        }
        const matches=i=>names.includes(this.nodes[donor.skin.bones[i]]?.name);
        let slot=b.index;
        if (!matches(slot)) {
          const found=[];
          for (let i=0;i<donor.skin.bones.length;i++) if (matches(i)) found.push(i);
          if (found.length!==1) return null;
          slot=found[0];
        }
        bones.push(donor.skin.bones[slot]);
        bindposes.push(donor.skin.bindposes[slot]);
      }
      return {jointsBlob,weightsBlob,bones,bindposes};
    }
  }

  // Sample on the clip's original irregular timeline. A 60 Hz resample of a
  // multi-minute skeleton would otherwise dwarf the model itself on Android.
  function sample(track,time,pose) {
    const {times,values,p,count,method,signs}=track;
    let left=0,right=times.length-1;
    while (left+1<right) {
      const m=(left+right)>>>1;
      if (times[m]<=time) left=m; else right=m;
    }
    if (time>=times[right]) left=right;
    const interval=times[right]-times[left];
    const f=interval>0 && time>times[left] && method!=='STEP' ? (time-times[left])/interval : 0;
    if (method==='CUBICSPLINE') {
      const a=(left*3+1)*count,b=(right*3+1)*count;
      const f2=f*f,f3=f2*f;
      for (let j=0;j<count;j++) {
        const v=(2*f3-3*f2+1)*values[a+j]+(f3-2*f2+f)*interval*values[a+count+j]+
          (3*f2-2*f3)*values[b+j]+(f3-f2)*interval*values[b-count+j];
        pose[p+j]=v*signs[j];
      }
    } else {
      const a=left*count,b=right*count;
      let u=1-f,v=f;
      if (count===4 && f!==0) {
        let dot=0;
        for (let j=0;j<4;j++) dot+=values[a+j]*values[b+j];
        const angle=Math.acos(Math.min(1,Math.abs(dot)));
        if (angle>1e-4) {
          const denom=Math.sin(angle);
          u=Math.sin((1-f)*angle)/denom;
          v=Math.sin(f*angle)/denom;
        }
        if (dot<0) v=-v;
      }
      for (let j=0;j<count;j++) pose[p+j]=(values[a+j]*u+values[b+j]*v)*signs[j];
    }
    if (count===4) {
      const length=Math.hypot(pose[p],pose[p+1],pose[p+2],pose[p+3]);
      if (length>0) for (let j=0;j<4;j++) pose[p+j]/=length;
      else pose[p+3]=1;
    }
  }

  const paths={rotation:[0,[1,-1,-1,1]],translation:[4,[-1,1,1]],scale:[7,[1,1,1]]};
  Rig.prototype.animation=function(model,index=0) {
    const animation=model.doc.animations?.[index];
    if (!animation?.channels?.length) throw Error('Empty animation');
    const tracks=[];
    let duration=0,unbound=0;
    const checked=new Set();
    for (const channel of animation.channels) {
      const {path,node}=channel.target;
      const joint=model.order[model.indices[node]];
      const source=this.source.get(joint?.path);
      if (source<0 || !Object.hasOwn(paths,path)) {unbound++;continue}
      const sampler=animation.samplers[channel.sampler];
      const method=sampler.interpolation || 'LINEAR';
      if (!['STEP','LINEAR','CUBICSPLINE'].includes(method)) {unbound++;continue}
      const [offset,signs]=paths[path],count=signs.length;
      const times=model.read(sampler.input,'SCALAR'),values=model.read(sampler.output,'VEC'+count);
      if (!checked.has(times)) {
        if (times[0]<0 || times.some((t,i)=>i>0 && t<=times[i-1])) throw Error('Invalid animation timeline');
        checked.add(times);
      }
      if (values.length!==count*times.length*(method==='CUBICSPLINE' ? 3 : 1)) throw Error('Incomplete track');
      duration=Math.max(duration,times[times.length-1]);
      tracks.push({times,values,p:source*10+offset,count,method,signs});
    }
    if (!tracks.length) throw Error('No matching joints');
    const pose=new Float32Array(this.rest.length);
    return {duration:duration || 1/60,unbound,tracks:tracks.length,sample:time=>{
      pose.set(this.rest);
      for (const track of tracks) sample(track,time,pose);
      return this.evaluate(pose);
    }};
  };

  // A static weapon or prop still follows its transform hierarchy and
  // animation. One uniform influence is enough for each of its vertices.
  Rig.rigid=(node,count)=>{
    const weightsBlob=new Float32Array(count*4);
    for (let i=0;i<count;i++) weightsBlob[4*i]=1;
    return {bones:[node],bindposes:[BemGltf.identity],jointsBlob:new Uint16Array(count*4),weightsBlob};
  };
  return Rig;
})();
