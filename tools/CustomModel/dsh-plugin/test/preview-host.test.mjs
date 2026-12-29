// Exercise the creator host with a deterministic exporter on clean CI runners.
import assert from 'node:assert/strict'
import { once } from 'node:events'
import { createServer } from 'node:http'
import { mkdir, writeFile } from 'node:fs/promises'
import { join } from 'node:path'
import { test } from 'node:test'
import { createPreview } from '../lib/bem/preview-host.mjs'

test('only the selected local character reaches the page, scoped to its scene', async () => {
  const tools = {engine:'compose', extractor:'extract', gameRoot:'game'}
  const calls = []
  async function run(engine, args) {
    calls.push(engine)
    const value = key => args[args.indexOf(key)+1]
    if (engine === 'extract') {
      assert.equal(value('--export-glb'), 'chr_0001_test')
      assert.equal(value('--game'), 'game')
      return writeFile(value('--output-glb'), 'glTF')
    }
    assert.equal(value('--package'), 'sample.bem')
    const output = value('--output-dir')
    const gpu = JSON.parse(value('--gpu'))
    assert.equal(gpu.gameAssets.endsWith('game'), true)
    assert.equal(gpu.gameRoot, undefined)
    await mkdir(output)
    await writeFile(join(output,'scene.json'), JSON.stringify({resource:value('--resource')}))
    await writeFile(join(output,'0.bin'), 'mesh')
    await writeFile(join(output,'local-files.json'), JSON.stringify({
      'game-0.bin': {root:'gameAssets',path:'models/chr_0001_test.glb',size:4},
      'game-1.bin': {root:'gameAssets',path:'../private.glb',size:4},
      'game-2.bin': {root:'gameAssets',path:'models/chr_0001_test.glb',size:5},
    }))
  }
  const preview = createPreview(tools,'sample.bem',{kind:'character',id:'chr_0001_test'},run)
  const server = createServer((req,res) => preview.serve(req,res,req.url.slice(1)))
  server.listen(0,'127.0.0.1')
  await once(server,'listening')
  const url = 'http://127.0.0.1:' + server.address().port + '/'
  const request = (route, options) => fetch(url+route, options)
  const load = async () => {
    const res = await request('load',{method:'POST',body:JSON.stringify({
      gpu:{gameRoot:'untrusted',gameAssets:'untrusted'},resource:'测试',
    })})
    assert.equal(res.status,200)
    return 'data/' + await res.text() + '/'
  }
  try {
    assert.equal((await request('load',{method:'POST',headers:{origin:'https://invalid.example'}})).status,403)
    const before = await load()
    assert.deepEqual(await (await request(before+'scene.json')).json(),{resource:'测试'})
    assert.equal(await (await request(before+'0.bin')).text(),'mesh')
    assert.equal(await (await request(before+'game-0.bin')).text(),'glTF')
    for (const name of ['game-1.bin','game-2.bin','local-files.json','chr_0001_test.glb'])
      assert.equal((await request(before+name)).status,404)
    await load()
    assert.equal((await request(before+'0.bin')).status,200)
    await load()
    assert.equal((await request(before+'0.bin')).status,404)
    assert.deepEqual(calls,['extract','compose','compose','compose'])
  } finally {
    server.close()
    await preview.dispose()
  }
})
