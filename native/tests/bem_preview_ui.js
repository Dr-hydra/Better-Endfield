// Offline host for the actual preview page. Exercise its WebGL2 stage and form in one document.
(() => {
  const query = new URLSearchParams(location.search)
  const messages = []
  if (query.has('android')) window.BemHost = { request: raw => messages.push(JSON.parse(raw)) }
  else (window.chrome ??= {}).webview = { postMessage: message => messages.push(message) }

  const el = id => document.getElementById(id)
  const first = selector => document.querySelector(selector)
  const check = (ok, label) => { if (!ok) throw Error(label + ' / ' + el('status').textContent) }
  const option = () => first('#options select')
  const slider = () => first('#options input')
  function checkNoPanel() {
    check(!first('aside').offsetWidth && !el('focus').offsetWidth && el('actions').hidden &&
      !option() && !slider(), 'empty settings must stay hidden')
  }
  const select = (node, value) => {
    node.value = value
    node.dispatchEvent(new Event('change'))
  }
  const blobs = {
    '0.bin': new Float32Array([-.6, -.4, 0, -.1, -.4, 0, -.3, .4, 0]),
    '1.bin': new Float32Array([.1, -.4, 0, .6, -.4, 0, .3, .4, 0]),
    '2.bin': new Uint16Array([0, 1, 2]),
    '3.bin': new Uint16Array(12),
    '4.bin': new Float32Array([1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0])
  }
  const saved = { selection: 'coat:off', parameters: 'scale:200' }
  const scene = {
    schema: 1, package: { name: 'Test outfit', formatVersion: '1.4' },
    bem: { schema: 1, components: ['A', 'B'].map((name, id) => ({ name, id, operation: 'replace' })) },
    resources: [{ id: 'world', name: 'World' }, { id: 'ui', name: 'UI' }],
    controls: {
      composable: true,
      optionGroups: [{ id: 'coat', choices: [{ id: 'off' }, { id: 'on' }] }],
      parameters: [{ id: 'scale', min: 0, max: 1000, step: 10, available_when: { eq: ['coat', 'on'] } }]
    },
    channels: [], textures: [], warnings: [],
    meshes: ['A', 'B'].map((name, index) => ({
      name, index, component: index, vertexCount: 3, positionsBlob: index + '.bin', indexSize: 2,
      draws: [{ indicesBlob: '2.bin', textures: [], count: 3 }]
    }))
  }
  let version = 0, id, modelReads = 0
  function originalModel() {
    const payload = new TextEncoder().encode(JSON.stringify({
      asset: {version:'2.0'}, nodes: ['A','B'].map((name,mesh)=>({name,mesh})),
      meshes: ['A','B'].map(name=>({name,primitives:[]}))
    }))
    const bytes = new Uint8Array(20 + Math.ceil(payload.length / 4) * 4).fill(32)
    new Uint32Array(bytes.buffer,0,5).set([0x46546c67,2,bytes.length,bytes.length-20,0x4e4f534a])
    bytes.set(payload,20)
    return bytes.buffer
  }
  window.fetch = async path => {
    const file = path.split('/').pop()
    check(path === '/data/' + id + '/' + file, 'unexpected resource request')
    if (file === 'scene.json') return { ok: true, json: async () => structuredClone(scene) }
    if (file === 'game-0.bin') {
      modelReads++
      return {ok:true, arrayBuffer:async()=>originalModel()}
    }
    check(Object.hasOwn(blobs, file), 'unexpected file ' + file)
    return { ok: true, arrayBuffer: async () => blobs[file].buffer }
  }
  function receive(type) {
    const message = messages.shift()
    check(message?.type === type, 'expected ' + type + ', received ' + JSON.stringify(message))
    return message
  }
  async function load(selection, parameters, resource = scene.resources[0]?.id ?? '', reuse = false) {
    const message = receive('load')
    check(message.selection === selection && message.parameters === parameters, 'draft payload')
    check((message.resource || scene.resources[0]?.id || '') === resource && message.gpu.maxTextureSize > 0, 'resource or GPU')
    check(el('save').disabled && el('reload').disabled, 'load in progress')
    Object.assign(scene, { resource, selection: selection ?? saved.selection, parameters: parameters ?? saved.parameters })
    scene.bem.resourceId = resource
    const previous = id
    id = String(++version).padStart(32, '0')
    await window.bemPreviewLoad(id, reuse ? previous : '')
    check(receive('loaded').id === id && !messages.length, 'load acknowledgement')
    check(el('name').textContent === scene.package.name, 'package identity')
    check(el('resourceRow').hidden === (scene.resources.length < 2), 'resource selector visibility')
    if (scene.resources.length > 1) check(el('resource').value === resource, 'selected resource')
    const choices = scene.controls.composable ? scene.controls.optionGroups[0]?.choices : scene.controls.appearances
    if (choices?.length === 1) check(!option(), 'single choice exposed as a selector')
    else if (scene.selection) {
      const chosen = scene.controls.composable ? scene.selection.split(':')[1] : scene.selection
      check(option()?.value === chosen && !option().disabled, 'option state')
    }
    check(stage?.meshes.length === 2 && !el('reload').disabled, 'stage readiness')
    stage.render()
    check(stage.gl.getError() === stage.gl.NO_ERROR, 'WebGL draw')
  }

  async function exercise() {
    if (!document.createElement('canvas').getContext('webgl2')) return 'SKIP WebGL2 unavailable'
    check(document.documentElement.dataset.theme === query.get('theme'), 'initial skin')
    check(!first('#visibility,#parts,#partsCount,#details,#detailsLabel,#themePicker,#theme'), 'obsolete panel controls')
    for (const method of ['bemPreviewBodyEdit', 'bemPreviewHighlightSegments', 'bemPreviewHighlightSegment',
      'bemPreviewCancelDraftLoad', 'bemPreviewRefreshDraft', 'bemPreviewMotion', 'bemPreviewMotionError']) {
      check(!(method in window), 'obsolete host callback ' + method)
    }
    if (query.has('standalone')) {
      // BEM 1.6 can carry a complete palette without a base-model library or any playable clips.
      scene.package.formatVersion = '1.6'
      scene.resources = [scene.resources[0]]
      scene.controls = { composable: true, optionGroups: [], parameters: [] }
      Object.assign(saved, { selection: '', parameters: '' })
      const rest = [0, 0, 0, 1, 0, 0, 0, 1, 1, 1]
      // A body can reference the omitted eye-shadow mesh for a cheek joint.
      // The face uses the same joint at a different palette index.
      const cheek = { name: 'Cheek', path: 'Root/Cheek', parent: 0, rest }
      const shared = new BemRig({}, {order: [{name: 'Root', path: 'Root', parent: -1, rest}, cheek]})
      const body = {palettes: [], bones: [{component: 0, index: 0, name: 'Root'}, {component: 9, index: 12, name: 'Cheek'}]}
      const cheekBind = BemGltf.identity.slice()
      cheekBind[13] = -1
      const donors = new Map([
        [0, {skin: {bones: [0], bindposes: [BemGltf.identity]}}],
        [10, {skin: {bones: [0, 1], bindposes: [BemGltf.identity, cheekBind]}}]
      ])
      const recovered = shared.bind(body, donors)
      check(recovered?.bones.join() === '0,1' && recovered.bindposes[1] === cheekBind, 'missing shadow donor')
      donors.set(11, {skin: {bones: [1], bindposes: [BemGltf.identity]}})
      check(!shared.bind(body, donors), 'ambiguous inverse bind matrices')
      donors.set(9, {skin: {bones: [1], bindposes: [cheekBind]}})
      check(shared.bind(body, donors)?.bindposes[1] === cheekBind, 'explicit donor has priority')
      scene.bem.skeletons = [{ resourceId: 'world', nodes: [{
        path: 'Rig', parent: null, sourcePath: 'Root', sourceRest: rest, targetRest: rest, driver: 'retarget_source'
      }] }]
      scene.meshes[0].bemSkin = {
        jointsBlob: '3.bin', weightsBlob: '4.bin', bones: [{ name: 'Root', component: 0, index: 0 }],
        palettes: [{ resourceId: 'world', bonePaths: ['Rig'], bindposes: [BemGltf.identity] }]
      }
      await load()
      check(stage.meshes[0].skin && el('player').hidden, 'self-contained rig without clips')
      // A 2.0 item can add weighted joints beyond the game's donor palette.
      const source = { name: 'Root', path: 'Root', parent: -1, rest }
      const rig = new BemRig({resourceId:'world',skeletons:[{resourceId:'world',nodes:[
        {path:'Root',parent:null,sourcePath:'Root',sourceRest:rest,targetRest:rest,driver:'identity'},
        {path:'Root/Hem',parent:'Root',targetRest:rest,driver:'identity'}
      ]}]}, {order:[source]})
      const supplied = rig.bind({...scene.meshes[0].bemSkin,
        palettes:[{resourceId:'world',bonePaths:['Root','Root/Hem'],bindposes:[BemGltf.identity,BemGltf.identity]}]
      }, new Map())
      check(supplied?.bones.length === 2 && supplied.bones[0] === 0 &&
        rig.nodes[supplied.bones[1]].parent === 0, 'extended palette follows the native animated parent')
      checkNoPanel()
      // The stage occupies the viewport. Its canvas reserves the lower strip for camera controls.
      check(first('main').clientWidth === innerWidth && first('main').clientHeight === innerHeight &&
        el('canvas').clientWidth === innerWidth, 'canvas-only layout')
      const gl = stage.gl, line = new Uint8Array(gl.drawingBufferWidth * 4)
      gl.readPixels(0, Math.floor(gl.drawingBufferHeight / 2), gl.drawingBufferWidth, 1, gl.RGBA, gl.UNSIGNED_BYTE, line)
      check(gl.getError() === gl.NO_ERROR && line.some((v, i) => i % 4 === 3 && v > 0), 'empty standalone frame')
      window.bemPreviewSetTheme('ba')
      document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape' }))
      check(!first('aside').offsetWidth && !el('focus').offsetWidth && !messages.length, 'empty panel reopened')
      return 'PASS'
    }
    if (query.has('legacy')) {
      // Fixed appearances have no resource selector and no colon-encoded options.
      scene.package.formatVersion = '1.0'
      scene.resources = []
      scene.controls = { composable: false, appearances: [{ id: 'base' }, { id: 'other' }], parameters: [] }
      Object.assign(saved, { selection: 'base', parameters: '' })
      await load()
      check(el('resourceRow').hidden && option().offsetHeight && !slider(), 'legacy appearance controls')
      select(option(), 'other')
      await load('other', '')
      check(!el('save').disabled, 'legacy appearance change')
      el('reload').click()
      await load()
      check(el('save').disabled && option().value === 'base', 'legacy appearance restore')
      scene.controls.appearances = [{ id: 'base' }]
      el('reload').click()
      await load()
      checkNoPanel()
      return 'PASS'
    }
    scene.local = {model:{blob:'game-0.bin'}}
    Object.assign(scene.bem, {kind:'character',targetId:'chr_0000_test'})
    await load()
    const base = stage.scene.baseModel
    check(modelReads===1 && base && stage.meshes[0].skin, 'initial GLB load')
    check(el('mode').textContent === (query.get('lang') === 'en' ? 'Model preview' : '模型预览'), 'localized model heading')
    check(getComputedStyle(el('layout')).flexDirection === (innerWidth <= 540 ? 'column' : 'row'), 'panel placement')
    check(el('player').hidden && !el('actions').hidden && first('aside').offsetWidth, 'BEM controls')
    check(el('save').disabled && !slider(), 'saved state and conditional slider')
    select(option(), 'on')
    await load('coat:on', 'scale:200', 'world', true)
    const next = stage.scene.baseModel
    check(modelReads===1 && next.doc===base.doc && next.cache!==base.cache && next.id===id,
      'unchanged GLB must share parsed data while isolating scene state')
    check(slider().value === '200', 'hidden parameter was forgotten')
    slider().value = '750'
    slider().dispatchEvent(new Event('input'))
    check(first('#options output').textContent === '75.0%' && !messages.length, 'slider update before commit')
    select(slider(), '750')
    await load('coat:on', 'scale:750', 'world', true)
    check(modelReads===1 && stage.scene.baseModel.doc===base.doc, 'repeated GLB reuse')
    select(el('resource'), 'ui')
    scene.bem.targetId='chr_0001_other'
    await load('coat:on', 'scale:750', 'ui', true)
    check(modelReads===2 && stage.scene.baseModel.doc!==base.doc, 'another character reused the previous GLB')

    el('texture').click()
    el('side').click()
    check(stage.camera.yaw === Math.PI / 2 && !stage.texturesEnabled, 'camera and texture controls')
    const position = JSON.stringify(stage.camera)
    const palette = new Set()
    for (const theme of ['dark', 'ba', 'endfield', 'rhine', 'wpf']) {
      window.bemPreviewSetTheme(theme)
      check(document.documentElement.dataset.theme === theme, 'skin ' + theme)
      palette.add(getComputedStyle(first('aside')).backgroundColor)
      check(stage.sceneId === id && JSON.stringify(stage.camera) === position && !messages.length, 'theme reloaded scene')
      check(slider().value === '750' && option().value === 'on' && !el('save').disabled, 'theme lost draft')
      check(!el('texture').checked && !stage.texturesEnabled, 'theme reset texture display')
      for (const selector of ['.dock', '#focus', '#reload', '#save']) {
        const rect = first(selector).getBoundingClientRect()
        check(rect.width > 0 && rect.height > 0 && rect.left >= -1 && rect.right <= innerWidth + 1 &&
          rect.top >= -1 && rect.bottom <= innerHeight + 1, selector + ' outside viewport: ' + JSON.stringify(rect))
      }
    }
    check(palette.size === 5, 'distinct skin styles')
    el('focus').click()
    check(!first('aside').offsetWidth, 'hide settings')
    document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape' }))
    check(first('aside').offsetWidth > 0, 'restore settings')

    window.bemPreviewPause(true)
    check(stage.paused, 'host pause')
    window.bemPreviewPause(false)
    check(!stage.paused && !messages.length && stage.sceneId === id, 'host resume reloaded scene')
    el('save').click()
    check(receive('save').id === id && el('save').disabled, 'save request')
    window.bemPreviewSaveError('retry')
    check(el('saveStatus').textContent.includes('retry') && !el('save').disabled, 'failed save must be retryable')
    el('save').click()
    check(receive('save').id === id, 'retry lost scene')
    Object.assign(saved, { selection: scene.selection, parameters: scene.parameters })
    window.bemPreviewSaved('OK')
    check(el('save').disabled && el('saveStatus').textContent === 'OK', 'saved acknowledgement')
    select(el('resource'), 'world')
    check(receive('load').resource === 'world', 'resource change request')
    window.bemPreviewError('unavailable')
    check(el('resource').value === 'ui' && stage.sceneId === id && slider().value === '750' &&
      !option().disabled && el('save').disabled && el('status').hasAttribute('data-error'), 'failed switch lost prior scene')
    select(option(), 'off')
    await load('coat:off', 'scale:750', 'ui')
    check(modelReads===3, 'replaced GLB must be read without host confirmation')
    check(!slider() && !el('save').disabled, 'unsaved state')
    el('reload').click()
    await load(undefined, undefined, 'ui')
    check(el('save').disabled && slider().value === '750', 'restore committed settings')
    check(JSON.stringify(stage.camera) === position && !stage.texturesEnabled, 'same-resource reload lost view state')
    el('back').click()
    check(stage.camera.yaw === Math.PI, 'back view')
    el('front').click()
    check(stage.camera.yaw === 0, 'front view')
    el('reset').click()
    check(stage.camera.distance > 0 && !messages.length, 'camera reset must remain local')
    // A single fixed option still participates in conditions for editable parameters.
    scene.resources = [scene.resources[1]]
    scene.controls.optionGroups[0].choices = [{ id: 'on' }]
    el('reload').click()
    await load(undefined, undefined, 'ui')
    check(slider()?.value === '750' && !el('actions').hidden, 'fixed option no longer enables its slider')
    scene.controls.parameters = []
    el('reload').click()
    await load(undefined, undefined, 'ui')
    checkNoPanel()
    return 'PASS'
  }
  document.addEventListener('DOMContentLoaded', () => {
    const result = document.createElement('pre')
    result.id = 'result'
    document.body.append(result)
    exercise().then(text => result.textContent = text, error => result.textContent = String(error.stack || error))
  })
})()
