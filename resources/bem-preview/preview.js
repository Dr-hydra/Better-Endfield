/* Offline installed-package preview. Draft edits persist only after explicit save. */
'use strict';
const query=new URLSearchParams(location.search);
const english=query.get('lang')==='en';
document.documentElement.lang=english?'en':'zh-CN';
const t=(zh,en)=>english?en:zh;
const $=id=>document.getElementById(id);
const themes=new Set(['wpf','dark','ba','endfield','rhine']);
window.bemPreviewSetTheme=key=>{
 document.documentElement.dataset.theme=themes.has(key)?key:'dark';
};
window.bemPreviewSetTheme(query.get('theme'));
$('mode').textContent=t('模型预览','Model preview');
$('panelTitle').textContent=t('预览设置','Preview settings');
$('actions').hidden=true;
$('reload').textContent=t('还原已保存','Restore saved');
$('save').textContent=t('保存设置','Save settings');
$('resetLabel').textContent=t('重置视角','Reset');
$('reset').title=t('重置视角','Reset camera');
$('reset').setAttribute('aria-label',$('reset').title);
$('front').textContent=t('正面','Front');
$('side').textContent=t('侧面','Side');
$('back').textContent=t('背面','Back');
$('textureLabel').textContent=t('贴图','Textures');
$('texture').setAttribute('aria-label',$('textureLabel').textContent);
$('resourceLabel').textContent=t('预览目标','Preview target');
$('hint').textContent=window.matchMedia?.('(pointer: coarse)')?.matches?t('单指旋转 · 双指平移或缩放','Drag to orbit · Two fingers to pan or zoom'):t('左键旋转   ·   右键平移   ·   滚轮缩放','Left drag to orbit   ·   Right drag to pan   ·   Scroll to zoom');
function focusView(on){
 $('layout').classList.toggle('focus',on);
 $('focus').querySelector('use').setAttribute('href',on?'#shrink':'#expand');
 $('focus').title=on?t('显示设置','Show settings'):t('隐藏设置','Hide settings');
 $('focus').setAttribute('aria-label',$('focus').title);
}
focusView(false);
$('focus').onclick=()=>focusView(!$('layout').classList.contains('focus'));
document.addEventListener('keydown',event=>{if(event.key==='Escape')focusView(false)});
let motion,stage,decoder,disposed=false,loading=false,saving=false,valid=false;
let resource='',sceneVersion=0,sceneId='',draft=null,saved='',controls=null,loadSaved=true;
window.bemNativeStatus=()=>({
 ready:valid && (!motion?.clips.length || !!motion.data),playing:!!motion?.playing,
 frame:motion?.frame??-1,pending:stage?.pendingDecodes??0,errors:stage?.textureErrors?.size??0,
 meshes:stage?.meshes.length??0,clip:motion?.index,resource,clips:motion?.clips.length??0,
 vertices:stage?.meshes.reduce((n,m)=>n+m.base.length/3,0)??0,skins:stage?.meshes.filter(m=>m.skin).length??0
});
const decode=value=>new Map((value||'').split('&').filter(Boolean).map(pair=>{const split=pair.indexOf(':');return [pair.slice(0,split),pair.slice(split+1)]}));
const encode=values=>Array.from(values,([id,value])=>id+':'+value).join('&');
const signature=()=>JSON.stringify(draft);
const gpu=BemRenderer.capabilities();let gpuFallbackPending=false;
function updateSaveStatus(){
 const clean=signature()===saved;
 $('saveStatus').textContent=
  (clean?t('已保存的设置','Saved settings'):t('未保存 · 点击保存设置应用','Unsaved · Click Save settings to apply'));
}
function busy(){return loading||saving}
function updateControls(){
 $('reload').disabled=busy();$('resource').disabled=busy();
 $('save').disabled=busy()||!valid||!draft||signature()===saved;
 for(const input of $('options').querySelectorAll('select,input'))input.disabled=busy();
}
function evaluate(condition,active){
 if(typeof condition==='boolean')return condition;
 if(condition.eq)return active.get(condition.eq[0])===condition.eq[1];
 if(condition.all)return condition.all.every(c=>evaluate(c,active));
 if(condition.any)return condition.any.some(c=>evaluate(c,active));
 if(condition.not!==undefined)return !evaluate(condition.not,active);
 return false;
}
function renderControls(){
 if(!controls||!draft)return;
 const panel=$('options');panel.replaceChildren();const selected=decode(draft.selection),parameters=decode(draft.parameters),active=new Map();
 function selector(title,items,value,change){
  const label=document.createElement('label');label.className='setting';const text=document.createElement('span');text.textContent=title;text.title=title;
  const select=document.createElement('select');select.setAttribute('aria-label',title);for(const item of items)select.add(new Option(item.name||item.id,item.id));select.value=value;
  select.onchange=()=>change(select.value);label.append(text,select);panel.append(label);
 }
 function edit(){valid=false;$('saveStatus').textContent=t('未保存 · 正在更新预览','Unsaved · Updating preview');renderControls();request(resource)}
 if(controls.composable){
  for(const group of controls.optionGroups){
   if(group.available_when!==undefined&&!evaluate(group.available_when,active))continue;
   active.set(group.id,selected.get(group.id));
   if(group.choices.length<2)continue;
   selector(group.name||group.id,group.choices,selected.get(group.id),value=>{selected.set(group.id,value);draft.selection=encode(selected);edit()});
  }
 }else if(controls.appearances.length>1){
  selector(t('外观','Appearance'),controls.appearances,draft.selection,value=>{draft.selection=value;edit()});
 }
 for(const parameter of controls.parameters){
  if(parameter.available_when!==undefined&&!evaluate(parameter.available_when,active))continue;
  const label=document.createElement('label');label.className='setting';const title=document.createElement('span');title.textContent=parameter.name||parameter.id;title.title=title.textContent;
  const row=document.createElement('div');row.className='slider';const input=document.createElement('input');input.type='range';input.min=parameter.min;input.max=parameter.max;input.step=parameter.step;input.value=parameters.get(parameter.id)??parameter.default;input.setAttribute('aria-label',title.textContent);
  const value=document.createElement('output');const display=()=>value.textContent=(Number(input.value)/10).toFixed(1)+'%';display();input.oninput=display;
  input.onchange=()=>{parameters.set(parameter.id,input.value);draft.parameters=encode(parameters);edit()};row.append(input,value);label.append(title,row);panel.append(label);
 }
 updateControls();
}
window.bemPreviewSaved=function(message){saving=false;saved=signature();$('saveStatus').textContent=message||t('已保存','Saved');updateControls()};
window.bemPreviewSaveError=function(message){saving=false;$('saveStatus').textContent=t('保存失败：','Save failed: ')+message;updateControls()};

function status(message,error=false){
 $('status').textContent=message;
 $('status').toggleAttribute('data-error',error);
}
// The local player animates the character, but does not run game-side Prefab operations.
function prefabNotice(summary){
 if(!summary)return '';
 if(summary.mode==='other-platform')return t('此装配计划仅适用于其他平台','This assembly plan targets another platform');
 const parts=[];
 if(summary.nodes||summary.operations)parts.push(t('节点与属性','nodes and properties'));
 if(summary.cloth)parts.push(t('物理','physics'));
 if(summary.nativeSources)parts.push(t('原生引用','native assets'));
 if(summary.eventRules)parts.push(t('事件','events'));
 if(summary.motionTracks)parts.push(t('动作修改','motion edits'));
 if(summary.bundles)parts.push(t('预编译资源','bundles'));
 return t(parts.join('、')+'需进游戏确认','Check in game · '+parts.join(', '));
}
function notify(message){if(window.chrome?.webview)window.chrome.webview.postMessage(message);else if(window.BemHost)window.BemHost.request(JSON.stringify(message))}
function request(next='',restore=false){
 if(busy()||disposed)return;
 loading=true;valid=false;loadSaved=restore||!draft;
 updateControls();status(t('正在读取模型…','Loading model…'));
 notify({type:'load',resource:next,gpu,...(!loadSaved?{selection:draft.selection,parameters:draft.parameters}:{})});
}
window.bemPreviewError=function(message){
 loading=false;valid=false;
 $('resource').value=resource;updateControls();
 $('saveStatus').textContent=t('配置未应用，请调整选项或还原已保存','Settings not applied. Adjust options or restore saved settings');
 status(t('预览更新失败 · ','Preview update failed · ')+message,true);
};
window.bemPreviewLoad=async function(id,reuseScene){
 const version=++sceneVersion;
 try{
  if(disposed)return;
  const response=await fetch('/data/'+encodeURIComponent(id)+'/scene.json');if(!response.ok)throw Error('scene '+response.status);
  // Only the host can confirm that this scene maps the same physical GLB.
  const previous=reuseScene && reuseScene===stage?.sceneId ? stage.scene : null;
  const scene=await BemGame.prepare(await response.json(),id,previous);if(disposed||version!==sceneVersion)return;
  const camera=stage&&resource===scene.resource?{...stage.camera,target:[...stage.camera.target]}:null;
  const playback=camera?motion?.snapshot():null;
  motion?.reset();
  if(!stage && (scene.meshes.length || !scene.prefabSummary)){
   decoder=new BemRenderer.Decoder();stage=new BemRenderer.Stage($('canvas'),decoder);
   $('canvas').addEventListener('webglcontextlost',event=>{event.preventDefault();status(t('图形上下文已丢失，请刷新预览。','Graphics context lost. Refresh preview.'))});
   $('canvas').addEventListener('webglcontextrestored',()=>{stage?.dispose(false);decoder?.dispose();stage=null;decoder=null;motion=null;loading=false;request(resource)});
  }
  if(stage){
   stage.onCompressedFailure=()=>{if(disposed||version!==sceneVersion)return;gpu.bc7=false;gpu.astc=false;gpuFallbackPending=true;if(!loading){gpuFallbackPending=false;request(resource)}};
   stage.onStatus=state=>{
    if(disposed||version!==sceneVersion||!valid||!stage.meshes.length)return;
    if(state.pending)status(t('正在加载贴图 · ','Loading textures · ')+state.pending);
    else if(state.errors.size)status(t('部分贴图不可用，已显示素模','Some textures unavailable'),true);
    else status('');
   };
  }
  sceneId=id;controls=scene.controls;draft={selection:scene.selection,parameters:scene.parameters};if(loadSaved)saved=signature();renderControls();
  $('name').textContent=scene.package.name;$('name').title=scene.package.name;resource=scene.resource;
  $('mode').textContent=scene.bem?.kind==='weapon'?t('武器预览','Weapon preview'):t('模型预览','Model preview');
  const notice=prefabNotice(scene.prefabSummary);
  const scope=[scene.partial?t('部分原版部件不可用','Some original parts are unavailable'):'',notice].filter(Boolean);
  $('scope').hidden=!scope.length || !scene.meshes.length;
  $('scope').textContent=scope.join(' · ');
  $('viewControls').hidden=$('hint').hidden=!scene.meshes.length;
  $('resource').replaceChildren();
  for(const r of scene.resources){
   const option=new Option(r.name||r.id,r.id);option.title=r.path||'';$('resource').add(option);
  }
  $('resource').value=resource;$('resourceRow').hidden=scene.resources.length<2;
  $('resource').title=$('resource').selectedOptions[0]?.title||'';
  const vertices=scene.meshes.reduce((sum,m)=>sum+(m.vertexCount||0),0);
  $('stats').textContent=vertices?vertices.toLocaleString()+t(' 顶点',' verts'):'';
  $('actions').hidden=!$('options').childElementCount;
  $('player').hidden=!scene.meshes.length||!scene.clips?.length;
  const empty=$('actions').hidden&&$('player').hidden&&$('resourceRow').hidden;
  $('focus').hidden=empty;
  document.querySelector('aside').hidden=empty;
  await stage?.load(scene,id);if(disposed||version!==sceneVersion)return;
  if(camera)stage.camera=camera;
  stage?.setTextureMode($('texture').checked);valid=true;updateSaveStatus();
  if(stage && scene.meshes.length && scene.clips?.length){
   motion??=new BemMotion(stage,$,t);
   motion.load(id,scene,playback,!!camera);
  }
  if(!scene.meshes.length)status(notice || (scene.partial?
    t('未找到此资源可读取的原版模型。','No readable base model for this resource.'):
    t('当前设置没有可预览的网格。','No geometry available for this selection.')));
  else stage.reportStatus();
 }catch(error){if(!disposed&&version===sceneVersion)window.bemPreviewError(String(error.message||error))}
 finally{
  if(!disposed&&version===sceneVersion){
   loading=false;updateControls();notify({type:'loaded',id});
   if(gpuFallbackPending){gpuFallbackPending=false;request(resource)}
  }
 }
};
$('save').onclick=()=>{if(busy()||!valid||!draft)return;saving=true;updateControls();$('saveStatus').textContent=t('正在保存…','Saving…');notify({type:'save',id:sceneId})};
$('reload').onclick=()=>request(resource,true);$('resource').onchange=()=>request($('resource').value);$('reset').onclick=()=>stage?.resetView();$('texture').onchange=()=>stage?.setTextureMode($('texture').checked);
for(const [id,yaw] of [['front',0],['side',Math.PI/2],['back',Math.PI]]){
 $(id).onclick=()=>{if(stage){stage.camera.yaw=yaw;stage.camera.pitch=0;if(stage.camera.auto)stage.fitCamera();stage.dirty=true}};
}
window.bemPreviewPause=paused=>{if(stage)stage.paused=paused};
window.addEventListener('pagehide',()=>{disposed=true;++sceneVersion;motion?.reset();stage?.dispose();decoder?.dispose()});
request();
