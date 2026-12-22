// Runs inside the sandboxed author document. The parent owns the package ID.
(() => {
  const origin='https://panel.invalid';
  const listeners=new Set(), pending=new Map();
  let snapshot, sequence=0, ready;
  const started=new Promise(resolve=>{ready=resolve});
  const read=async field=>{await started;return structuredClone(snapshot[field])};
  function request(method,args){
    return started.then(()=>new Promise((resolve,reject)=>{
      const seq=++sequence;
      const timer=setTimeout(()=>{pending.delete(seq);reject(new Error('Request timed out'))},10000);
      pending.set(seq,{resolve,reject,timer});
      try{parent.postMessage({type:'bem:request',seq,method,args},origin)}
      catch(e){clearTimeout(timer);pending.delete(seq);reject(e)}
    }));
  }
  addEventListener('message',e=>{
    if(e.source!==parent||e.origin!==origin)return;
    const m=e.data;
    if(m?.type==='bem:state'){
      snapshot=m.snapshot;ready();
      for(const fn of listeners)queueMicrotask(()=>fn(structuredClone(snapshot.state)));
    }else if(m?.type==='bem:reply'){
      const task=pending.get(m.seq);
      if(!task)return;
      clearTimeout(task.timer);pending.delete(m.seq);
      if(m.error)task.reject(new Error(m.error));else task.resolve();
    }
  });
  const apply=patch=>request('apply',patch);
  window.bem=Object.freeze({
    version:1,getInfo:()=>read('info'),getSchema:()=>read('schema'),getState:()=>read('state'),
    onChange(fn){listeners.add(fn);return ()=>listeners.delete(fn)},
    apply,setOption:(id,value)=>apply({options:{[id]:value}}),
    setParameter:(id,value)=>apply({parameters:{[id]:value}}),
    reset:()=>request('reset',{}),
    getDrivers:async()=> (await read('state')).drivers,
    play:id=>request('play',{id}),pause:id=>request('pause',{id}),stop:id=>request('stop',{id}),
    setSpeed:(id,speed)=>request('speed',{id,speed})
  });
  const notify=type=>parent.postMessage({type},origin);
  addEventListener('error',e=>{
    if(e instanceof ErrorEvent||e.target instanceof HTMLScriptElement)notify('bem:failed');
  },true);
  notify('bem:ready');
})();
