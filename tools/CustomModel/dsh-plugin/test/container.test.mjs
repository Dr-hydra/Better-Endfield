import assert from 'node:assert/strict'
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import test from 'node:test'

import { MAGIC, readPackage } from '../lib/bem/container.js'

function writeFixture(path, major, minor) {
  const manifest = Buffer.from('{}')
  const payloadOffset = 40 + manifest.length + 32
  const header = Buffer.alloc(40)
  MAGIC.copy(header)
  header.writeUInt16LE(major, 8)
  header.writeUInt16LE(minor, 10)
  header.writeUInt32LE(40, 12)
  header.writeBigUInt64LE(BigInt(payloadOffset + 1), 16)
  header.writeBigUInt64LE(BigInt(manifest.length), 24)
  header.writeUInt32LE(1, 32)

  const entry = Buffer.alloc(32)
  entry.writeBigUInt64LE(BigInt(payloadOffset), 8)
  entry.writeBigUInt64LE(1n, 16)
  entry.writeBigUInt64LE(1n, 24)
  writeFileSync(path, Buffer.concat([header, manifest, entry, Buffer.from([0x41])]))
}

test('container reader does not gate packages on BEM header version fields', (t) => {
  const directory = mkdtempSync(join(tmpdir(), 'bem-container-'))
  t.after(() => rmSync(directory, { recursive: true, force: true }))

  for (const [major, minor] of [[1, 6], [2, 99]]) {
    const path = join(directory, `${major}-${minor}.bem`)
    writeFixture(path, major, minor)
    const pkg = readPackage(path)
    assert.equal(pkg.major, major)
    assert.equal(pkg.minor, minor)
    assert.equal(pkg.formatVersion, major === 1 ? `1.${minor}` : `${major}.${minor}`)
  }
})
