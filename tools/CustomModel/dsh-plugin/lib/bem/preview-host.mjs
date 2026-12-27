// Local host for the manager's BEM viewer. Only the calling CLI / DSH tool
// chooses packages, executables and roots. The page edits a temporary selection.
import { execFile } from 'node:child_process'
import { randomUUID } from 'node:crypto'
import { existsSync, readFileSync, statSync } from 'node:fs'
import { mkdir, mkdtemp, open, readFile, realpath, rename, rm } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { basename, dirname, isAbsolute, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { promisify } from 'node:util'

const run = promisify(execFile)
const here = dirname(fileURLToPath(import.meta.url))
const pages = new Set(['index.html', 'bridge.js', 'preview.css', 'preview.js', 'gltf.js', 'rig.js', 'game.js',
  'skinning.js', 'renderer.js', 'motion.js', 'bcn.js', 'decode-worker.js'])
const options = { windowsHide: true, timeout: 240000 }
const cache = process.env.LOCALAPPDATA && join(process.env.LOCALAPPDATA, 'BetterEndfieldNext')
function info(path) {
  try { return path && statSync(path, {throwIfNoEntry:false}) }
  catch { return null } // Unavailable game folders must not disable the package viewer.
}
const regular = path => info(path)?.isFile()
const directory = path => info(path)?.isDirectory()

function installedGame() {
  if (process.env.BE_GAME_DIR) return process.env.BE_GAME_DIR
  try {
    const settings = JSON.parse(readFileSync(join(cache, 'ui-settings.json'), 'utf8').replace(/^\uFEFF/, ''))
    return settings.GameExecutablePath || settings.gameExecutablePath
  } catch { return null }
}

// A checkout, standalone toolkit, or BE install may supply the same engine.
// Never discover programs next to the user-supplied BEM or from its manifest.
export function previewTools(root, game = installedGame()) {
  if (!existsSync(join(here, 'viewer/index.html'))) return null
  const env = process.env
  const roots = [root, env.BEM_PREVIEW_TOOLS, env.BEM_CLI, cache && join(cache, '..', 'BEM Tools'),
    cache && join(cache, '..', 'Programs/Better Endfield Next')]
  for (let base of roots) {
    if (!base || !isAbsolute(base)) continue
    if (regular(base)) base = dirname(base)
    const engine = [join(base, 'BemCompose/BetterEndfieldNext.BemCompose.exe'),
      join(base, 'tools/BemPreview/BetterEndfieldNext.BemPreview.exe')].find(regular)
    if (!engine) continue
    const extractor = [env.BE_NATIVE_PREVIEW, join(base, 'BemPreview/NativePreview/BetterEndfield.NativePreview.exe'),
      join(base, 'tools/BemPreview/NativePreview/BetterEndfield.NativePreview.exe')].find(p => p && isAbsolute(p) && regular(p))
    let gameRoot = typeof game === 'string' && resolve(game.trim().replace(/^"|"$/g,''))
    if (gameRoot && basename(gameRoot).toLowerCase() === 'endfield.exe') gameRoot = dirname(gameRoot)
    if (!gameRoot || !directory(join(gameRoot, 'Endfield_Data'))) gameRoot = null
    return { engine, extractor, gameRoot }
  }
  return null
}

async function gameAssets(tools, character, root, execute) {
  if (!tools.extractor || !tools.gameRoot || !/^chr_[0-9]{4}_[a-z0-9_]+$/.test(character)) return null
  const folder = join(root, 'game'), model = join(folder, 'models', character + '.glb')
  await mkdir(dirname(model), {recursive:true})
  try {
    await execute(tools.extractor, ['--export-glb', character, '--output-glb', model + '.tmp', '--game', tools.gameRoot], options)
    await rename(model + '.tmp', model)
    return folder
  } catch (error) {
    console.warn('BEM game model unavailable:', error.stderr || error.message)
    return null // An unavailable game must not prevent viewing self-contained packages.
  }
}

function respond(res, status, text, mime = 'text/plain') {
  res.statusCode = status
  res.setHeader('Content-Type', mime)
  res.setHeader('Cache-Control', 'no-store')
  res.setHeader('X-Content-Type-Options', 'nosniff')
  res.end(text)
}

async function data(res, scene, name) {
  let path
  const file = scene.mapped[name]
  if (name === 'game-0.bin' && scene.model && file?.root === 'gameAssets'
      && file.path === 'models/' + scene.character + '.glb' && Number.isSafeInteger(file.size) && file.size > 0 && file.size <= 256*1024*1024) {
    path = join(scene.model, file.path)
  } else if (/^(scene\.json|\d+\.bin)$/.test(name)) path = join(scene.output,name)
  if (!path || await realpath(path) !== path) return respond(res,404)
  const handle = await open(path,'r')
  try {
    const stat = await handle.stat()
    if (!stat.isFile() || (file && stat.size !== file.size)) return respond(res,404)
    res.setHeader('Content-Type', name === 'scene.json' ? 'application/json' : 'application/octet-stream')
    res.setHeader('Cache-Control', 'no-store')
    res.setHeader('Content-Length', String(stat.size))
    if (!stat.size) return res.end()
    const stream = handle.createReadStream({end:stat.size-1})
    res.once('close', () => stream.destroy())
    stream.pipe(res)
    return await new Promise(resolve => stream.on('close', resolve).on('error', () => res.destroy()))
  } finally { await handle.close() }
}

// Two generations keep the previous renderer alive until the new scene is ready.
export function createPreview(tools, path, target, execute = run) {
  const character = target?.kind === 'character' ? target.id : target?.character_id
  const scenes = new Map()
  let root, model, pending = false, closed = false
  async function load(req,res) {
    if (req.headers.origin && new URL(req.headers.origin).host !== req.headers.host) return respond(res,403)
    if (pending || closed) return respond(res,409)
    pending = true
    const id = randomUUID().replaceAll('-','')
    try {
      const chunks = []
      let length = 0
      for await (const chunk of req) {
        length += chunk.length
        if (length > 65536) return respond(res,413)
        chunks.push(chunk)
      }
      const {selection='', parameters='', resource='', gpu={}} = JSON.parse(Buffer.concat(chunks).toString('utf8'))
      if (![selection,parameters,resource].every(x => typeof x === 'string')) return respond(res,400)
      root ??= await realpath(await mkdtemp(join(tmpdir(), 'bem-viewer-')))
      if (model === undefined) model = await gameAssets(tools,character,root,execute)
      const caps = { gameAssets:model || '', desktop:true, astc:gpu.astc===true, bc7:gpu.bc7===true,
        maxTextureSize:Number.isInteger(gpu.maxTextureSize) ? gpu.maxTextureSize : 0 }
      const output = join(root,id)
      await execute(tools.engine, ['preview','--package',path,'--output-dir',output,'--options',selection,
        '--parameters',parameters,'--resource',resource,'--gpu',JSON.stringify(caps)], options)
      const index = join(output,'local-files.json')
      const mapped = existsSync(index) ? JSON.parse(await readFile(index,'utf8')) : {}
      scenes.set(id,{output,model,character,mapped})
      if (scenes.size > 2) {
        const oldest = scenes.keys().next().value
        scenes.delete(oldest)
        await rm(join(root,oldest),{recursive:true,force:true}).catch(() => {})
      }
      respond(res,200,id)
    } finally {
      pending = false
      if (closed) await dispose()
    }
  }
  async function dispose() {
    closed = true
    if (root && !pending) await rm(root,{recursive:true,force:true,maxRetries:3}).catch(() => {})
  }
  async function serve(req,res,route) {
    try {
      if (closed) return respond(res,410)
      if (route === 'load' && req.method === 'POST') return await load(req,res)
      if (req.method !== 'GET') return respond(res,405)
      if (pages.has(route)) {
        const mime = route === 'index.html' ? 'text/html; charset=utf-8' : route.endsWith('.js') ? 'text/javascript' : 'text/css'
        return respond(res,200,await readFile(join(here,'viewer',route)),mime)
      }
      const match = /^data\/([0-9a-f]{32})\/([^/]+)$/.exec(route)
      if (!match || !scenes.has(match[1])) return respond(res,404)
      return await data(res,scenes.get(match[1]),match[2])
    } catch (error) {
      if (res.headersSent) return res.destroy()
      if (route === 'load') console.warn('BEM preview failed:',error.stderr || error.message)
      respond(res,route === 'load' ? 500 : 404)
    }
  }
  return {serve,dispose}
}
