/* Playback is local to the active package. Only one clip is decoded at a time. */
'use strict';
window.BemMotion = class {
  constructor(stage, $, t) {
    this.stage=stage;
    this.$=$;
    this.t=t;
    this.ticket=0;
    this.clips=[];
    this.label('loop',t('循环播放','Loop'));
    this.label('prev',t('上一个动作','Previous animation'));
    this.label('next',t('下一个动作','Next animation'));
    this.label('seek',t('播放进度','Timeline'));
    this.label('rate',t('播放速度','Playback speed'));
    this.label('filter',t('搜索动作','Search animations'));
    $('filter').placeholder=$('filter').title;
    $('filter').oninput=()=>this.options();
    $('playback').onclick=()=>{
      if (this.time>=this.duration) this.seek(0);
      this.play(!this.playing);
    };
    $('prev').onclick=()=>this.step(-1);
    $('next').onclick=()=>this.step(1);
    $('loop').onclick=()=>this.repeat(!this.loop);
    $('clip').onchange=()=>this.select(Number($('clip').value));
    $('seek').oninput=()=>{this.play(false);this.seek(Number($('seek').value))};
  }

  label(id,value) {
    this.$(id).title=value;
    this.$(id).setAttribute('aria-label',value);
  }

  title(name) {
    const key=name.replace(/^A_actor_[^_]+_/i,'').replace(/^ui_/i,'');
    const t=this.t;
    const words={
      overview:t('总览','Overview'),idle:t('待机','Idle'),equip:t('装备','Gear'),
      relax:t('休息','Relax'),team:t('编队','Squad'),weapon:t('武器','Weapon'),
      skill:t('技能','Skill'),upgrade:t('升级','Upgrade'),start:t('入场','Intro'),
      react:t('互动','Reaction'),loop:t('循环','Loop'),sp:t('特殊','Special'),
      gacha:t('寻访','Headhunting'),battle:t('战斗','Battle'),atk:t('攻击','Attack'),
      walk:t('行走','Walk'),run:t('奔跑','Run'),end:t('结束','End'),dodge:t('闪避','Dodge'),
      normal:t('普通','Normal'),stop:t('停止','Stop'),jump:t('跳跃','Jump'),to:'→'
    };
    return key.split('_').map(k=>Object.hasOwn(words,k)?words[k]:k).join(' ');
  }

  options() {
    const $=this.$, query=$('filter').value.trim().toLowerCase();
    this.visible=[];
    $('clip').replaceChildren();
    this.clips.forEach((clip,i)=>{
      const title=this.title(clip.name);
      if (query && !(clip.name+' '+title).toLowerCase().includes(query)) return;
      const option=new Option(title,i);
      option.title=clip.name;
      $('clip').add(option);
      this.visible.push(i);
    });
    $('clipLabel').textContent=this.t('动作','Animation')+' · '+this.visible.length;
    if (this.visible.includes(this.index)) $('clip').value=String(this.index);
    else {
      const label=this.visible.length ? this.t('选择动作','Choose an animation') : this.t('没有匹配的动作','No matching animations');
      const hint=new Option(label,'',false,true);
      hint.disabled=true;
      $('clip').add(hint,0);
      $('clip').value='';
    }
    $('prev').disabled=$('next').disabled=$('clip').disabled=!this.visible.length;
  }

  step(offset) {
    const n=this.visible.length;
    if (!n) return;
    const i=this.visible.indexOf(this.index);
    this.select(this.visible[i<0 ? (offset>0?0:n-1) : (i+offset+n)%n]);
  }

  load(id,scene,saved,keepCamera) {
    const $=this.$;
    this.id=id;
    this.clips=scene.clips;
    this.loader=scene.loadAnimation;
    this.framed=keepCamera;
    $('filter').hidden=this.clips.length<12;
    $('filter').value=saved?.filter || '';
    const prior=this.clips.findIndex(c=>c.name===saved?.name);
    const idle=this.clips.findIndex(c=>/_ui_overview_loop(?:_\d+)?$/i.test(c.name));
    const firstLoop=this.clips.findIndex(c=>c.loop || /idle|loop/i.test(c.name));
    this.index=prior>=0?prior:idle>=0?idle:Math.max(firstLoop,0);
    this.options();
    return this.select(this.index,prior>=0?saved:null);
  }

  snapshot() {
    const clip=this.clips[this.index];
    return clip && {name:clip.name,time:this.time,playing:this.playing,loop:this.loop,filter:this.$('filter').value};
  }

  reset() {
    this.ticket++;
    this.id=null;
    this.clips=[];
    this.loader=null;
    this.data=null;
    this.playing=false;
    this.stage.onFrame=null;
    this.$('player').hidden=true;
  }

  async select(index,saved) {
    const clip=this.clips[index],$=this.$,ticket=++this.ticket;
    if (!clip) return;
    this.index=index;
    this.play(false);
    this.data=null;
    this.frame=0;
    this.time=0;
    $('clip').value=String(index);
    $('clip').title=clip.name;
    $('seek').value='0';
    $('motionInfo').hidden=false;
    $('motionInfo').textContent=this.t('正在读取动作…','Loading animation…');
    $('elapsed').textContent='0.00 s';
    $('duration').textContent=(clip.duration || 0).toFixed(2)+' s';
    this.repeat(saved?.loop ?? clip.loop ?? true);
    this.busy(true);
    try {
      const data=await this.loader(clip);
      if (ticket!==this.ticket) return;
      this.data=data;
      this.duration=data.duration;
      $('duration').textContent=this.duration.toFixed(2)+' s';
      $('seek').max=this.duration;
      this.seek(Math.min(saved?.time || 0,this.duration));
      if (!this.framed) {this.stage.resetView();this.framed=true}
      $('motionInfo').hidden=true;
      this.busy(false);
      this.play(saved?.playing ?? true);
    } catch (error) {
      if (ticket!==this.ticket) return;
      $('motionInfo').textContent=this.t('这个动作无法播放，请选择其他动作。','This animation is unavailable. Try another one.');
      this.stage.setPose(this.stage.scene.initialPose ?? null);
    }
  }

  busy(loading) {
    for (const id of ['playback','seek','loop']) this.$(id).disabled=loading;
  }
  repeat(value) {
    this.loop=value;
    this.$('loop').setAttribute('aria-pressed',String(value));
  }
  play(value) {
    this.playing=value && !!this.data;
    this.stage.onFrame=this.playing ? now=>this.tick(now) : null;
    this.last=null;
    this.$('playback').querySelector('use').setAttribute('href',this.playing?'#pause':'#play');
    this.label('playback',this.playing ? this.t('暂停','Pause') : this.t('播放','Play'));
  }
  tick(now) {
    if (!this.playing || !this.data) return;
    const dt=this.last===null ? 0 : (now-this.last)/1000;
    this.last=now;
    // Do not skip across time spent backgrounded.
    const time=this.time+(dt>0.5 ? 0 : dt)*Number(this.$('rate').value);
    if (time>=this.duration && !this.loop) {this.seek(this.duration);this.play(false)}
    else this.seek(time%this.duration);
  }
  seek(time) {
    if (!this.data) return;
    this.time=time;
    this.frame=Math.floor(time*60);
    this.stage.setPose(this.data.sample(time));
    this.$('seek').value=time;
    this.$('elapsed').textContent=time.toFixed(2)+' s';
  }
};
