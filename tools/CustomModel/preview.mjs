// A local, read-only preview of one BEM. Do not bind the server to a LAN interface.
import { createServer } from 'node:http'
import { randomUUID } from 'node:crypto'
import { dirname, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { open } from 'node:fs/promises'
import { createPreview, previewTools } from './preview-host.mjs'

const [path, option, game] = process.argv.slice(2)
if (!path || path === '--help' || (option && (option !== '--game' || !game))) {
  console.log('BetterEndfieldNext.BemTools.exe preview package.bem [--game GAME_DIRECTORY]')
  process.exit(path === '--help' ? 0 : 1)
}
const root = resolve(dirname(fileURLToPath(import.meta.url)), '..')
const tools = previewTools(root, game)
if (!tools) throw Error('BEM Tools: missing native preview engine. Extract the complete toolkit.')
// Read just the target hint. The native engine validates the whole package.
const input = await open(path, 'r')
let target
try {
  const header = Buffer.alloc(40)
  await input.read(header)
  const length = Number(header.readBigUInt64LE(24))
  if (header.toString('ascii',0,3) === 'BEM' && length > 0 && length <= 4*1024*1024) {
    const manifest = Buffer.alloc(length)
    await input.read(manifest)
    target = JSON.parse(manifest.toString('utf8')).target
  }
} finally { await input.close() }
const preview = createPreview(tools, resolve(path), target)
const prefix = '/' + randomUUID() + '/'
const server = createServer((req,res) => {
  if (req.headers.host !== '127.0.0.1:' + server.address().port || !req.url.startsWith(prefix)) {
    res.writeHead(404).end()
    return
  }
  void preview.serve(req, res, req.url.slice(prefix.length).split('?')[0])
})
server.listen(0,'127.0.0.1',() => {
  const lang = Intl.DateTimeFormat().resolvedOptions().locale.startsWith('zh') ? 'zh' : 'en'
  console.log('http://127.0.0.1:' + server.address().port + prefix + 'index.html?lang=' + lang)
  console.log('Ctrl+C to stop preview')
})
for (const signal of ['SIGINT','SIGTERM']) process.once(signal, () => {
  server.close()
  void preview.dispose()
})
