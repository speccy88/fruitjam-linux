import test from 'node:test'
import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import { parseUF2, program, BASE, LIMIT, RISCV, ARM, digest } from '../../docs/installer/uf2.mjs'
import { compatible, identify } from '../../docs/installer/device.mjs'
import { selectAsset, manifest } from '../sync.mjs'
function block(address = BASE, number = 0, count = 1, family = RISCV) {
  const b = Buffer.alloc(512)
  ;[0xa324655, 0x9e5d5157, 0x2000, address, 256, number, count, family].forEach((n, i) =>
    b.writeUInt32LE(n, i * 4),
  )
  b.writeUInt32LE(0xab16f30, 508)
  b.fill(0x1c, 32, 288)
  return b
}
const image = Buffer.concat([block(BASE, 0, 2), block(BASE + 8192, 1, 2)])
for (const [name, offset, value] of [
  ['magic', 4, 0],
  ['trailer', 508, 0],
  ['page', 16, 0],
  ['flags', 8, 0x2001],
  ['RP2040', 28, 0xe48bff56],
  ['Arm', 28, ARM],
  ['end', 12, LIMIT],
  ['start', 12, BASE - 256],
  ['misaligned', 12, BASE + 2],
  ['count', 24, 3],
  ['index', 20, 4],
]) {
  test('reject ' + name, () => {
    const b = Buffer.from(image)
    b.writeUInt32LE(value, offset)
    assert.throws(() => parseUF2(b))
  })
}
test('page numbering, overlap and truncated files', () => {
  for (const pos of [12, 20]) {
    const b = Buffer.from(image)
    b.writeUInt32LE(b.readUInt32LE(pos), 512 + pos)
    assert.throws(() => parseUF2(b))
  }
  assert.throws(() => parseUF2(image.subarray(0, 700)))
})
test('unordered sparse sectors and last legal page', () => {
  const plan = parseUF2(Buffer.concat([block(LIMIT - 256, 1, 2), block(BASE, 0, 2)]))
  assert.deepEqual([...plan.sectors.keys()], [BASE, LIMIT - 4096])
})
test('picotool E10 metadata is skipped, malformed and unknown metadata rejected', () => {
  const m = block(LIMIT - 256, 0, 2, 0xe48bff57)
  m.fill(0xef, 32, 288)
  for (const flags of [0x2000, 0xa000]) {
    m.writeUInt32LE(flags, 8)
    m.writeUInt32LE(0x9957e304, 288)
    assert.equal(parseUF2(Buffer.concat([m, image])).metadata, 1)
  }
  m.writeUInt32LE(1, 288)
  assert.throws(() => parseUF2(Buffer.concat([m, image])))
})
class Device {
  constructor(size = 131072) {
    this.flash = new Uint8Array(size).fill(0x35)
    this.calls = []
  }
  async setExclusiveAccess(mode) {
    assert.equal(mode, 2)
  }
  async exitXip() {}
  async flashErase(a, n) {
    assert.equal(a % 4096, 0)
    assert.equal(n % 4096, 0)
    assert.ok(n <= 65536)
    this.flash.fill(255, a - BASE, a - BASE + n)
    this.calls.push('erase')
  }
  async flashWrite(a, b) {
    assert.ok(b.length <= 65536)
    this.flash.set(b, a - BASE)
    this.calls.push('write')
  }
  async flashRead(a, n) {
    return this.flash.slice(a - BASE, a - BASE + n)
  }
  async rebootRp2350(flags) {
    this.flags = flags
    this.calls.push('reboot')
  }
}
test('mock flash sequence, partial sector, sparse gap and progress', async () => {
  const dev = new Device(),
    events = []
  await program(dev, parseUF2(image), (...e) => events.push(e))
  assert.deepEqual(dev.calls, ['erase', 'erase', 'write', 'write', 'reboot'])
  assert.equal(dev.flags, 0x20)
  assert.equal(dev.flash[0], 0x1c)
  assert.equal(dev.flash[8192], 0x1c)
  assert.ok(dev.flash.slice(256, 8192).every((b) => b === 0x35))
  for (const stage of ['Erasing', 'Programming', 'Verifying'])
    assert.deepEqual(
      events.filter((e) => e[0] === stage).map((e) => e[1]),
      [0, 4096, 8192],
    )
})
test('chunking across 64 KiB and Arm bridge reboot', async () => {
  const b = Buffer.concat(Array.from({ length: 272 }, (_, i) => block(BASE + 256 * i, i, 272, ARM)))
  const dev = new Device()
  await program(dev, parseUF2(b, ARM), () => {})
  assert.equal(dev.calls.filter((s) => s === 'write').length, 2)
  assert.equal(dev.flags, 0x10)
})
for (const [op, msg] of [
  ['flashErase', 'USB timeout'],
  ['flashWrite', 'Disconnected'],
  ['rebootRp2350', 'Reboot command failed'],
]) {
  test(op + ' failure propagation', async () => {
    const dev = new Device()
    dev[op] = async () => {
      throw Error(op === 'flashErase' ? 'USB timeout' : 'Disconnected')
    }
    await assert.rejects(
      program(dev, parseUF2(image), () => {}),
      new RegExp(msg),
    )
    assert.ok(!dev.calls.includes('reboot'))
  })
}
test('readback mismatch blocks reboot', async () => {
  const dev = new Device()
  dev.flashRead = async (a, n) => new Uint8Array(n)
  await assert.rejects(
    program(dev, parseUF2(image), () => {}),
    /mismatch/,
  )
  assert.equal(dev.flags, undefined)
})
test('browser and flash device checks', async () => {
  assert.equal(compatible({ isSecureContext: true, navigator: {}, crypto }, 'usb'), false)
  assert.equal(compatible({ isSecureContext: false, navigator: { usb: {} }, crypto }, 'usb'), false)
  await assert.rejects(identify({ readChipInfo: async () => ({ packageSel: 1 }) }), /QFN80/)
})
const asset = {
  name: 'adafruit-fruitjam-rp2350-linux-test.uf2',
  browser_download_url:
    'https://github.com/speccy88/fruitjam-linux/releases/download/test/image.uf2',
  size: 512,
}
const release = { tag_name: 'test', published_at: '2026-01-01', assets: [asset] }
test('release asset selection rejects ambiguity and preview releases', () => {
  assert.equal(selectAsset(release), asset)
  for (const r of [
    { assets: [] },
    { assets: [asset, asset] },
    { prerelease: true },
    { draft: true },
  ])
    assert.throws(() => selectAsset({ ...release, ...r }))
})
test('manifest verifies size, executable architecture and independent digests', async () => {
  const data = block()
  data.writeUInt32LE(0xffffded3, 36)
  data.writeUInt32LE(0x11010142, 40)
  const hash = await digest(data)
  const metadata = await manifest(
    { ...release, body: 'Linux kernel: 6.15.0\nC6 firmware: ESP-Hosted-MCU 3.1.0' },
    { ...asset, digest: 'sha256:' + hash },
    data,
  )
  assert.equal(metadata.payloadBytes, 256)
  assert.equal(metadata.kernel, '6.15.0')
  assert.equal(metadata.radio, 'ESP-Hosted-MCU 3.1.0')
  assert.equal((await manifest(release, asset, data)).radio, null)
  await assert.rejects(manifest(release, { ...asset, digest: 'sha256:bad' }, data), /digest/)
  await assert.rejects(
    manifest({ ...release, body: 'UF2 SHA256: ' + 'a'.repeat(64) }, asset, data),
    /checksum/,
  )
  await assert.rejects(manifest(release, asset, block()), /executable/)
})
test('published UF2 fixture', { skip: !process.env.FRUITJAM_UF2 }, async () => {
  const bytes = await readFile(process.env.FRUITJAM_UF2)
  const m = JSON.parse(await readFile(process.env.FRUITJAM_MANIFEST, 'utf8'))
  assert.equal(await digest(bytes), m.sha256)
  const plan = parseUF2(bytes)
  assert.equal(plan.payloadBytes, m.payloadBytes)
  const device = new Device(LIMIT - BASE)
  await program(device, plan, () => {})
  for (const pages of plan.sectors.values()) {
    for (const { address, data } of pages) {
      const offset = address - BASE
      assert.ok(data.every((value, i) => value === device.flash[offset + i]))
    }
  }
  assert.equal(device.flags, 0x20)
})
