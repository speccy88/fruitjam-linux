export const BASE = 0x10000000,
  LIMIT = BASE + 0x1000000
export const RISCV = 0xe48bff5a,
  ARM = 0xe48bff59
const PAGE = 256,
  SECTOR = 4096
export function check(condition, message) {
  if (!condition) throw new Error(message)
}
export async function digest(bytes) {
  const hash = await crypto.subtle.digest('SHA-256', bytes)
  return Array.from(new Uint8Array(hash), (b) => b.toString(16).padStart(2, '0')).join('')
}
export function parseUF2(bytes, family = RISCV) {
  check([RISCV, ARM].includes(family), 'Unsupported CPU')
  check(
    bytes.length && bytes.length % 512 === 0 && bytes.length <= 2 * (LIMIT - BASE) + 512,
    'Invalid UF2 length',
  )
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  const pages = new Map(),
    numbers = new Set()
  let count,
    metadata = 0
  for (let offset = 0; offset < bytes.length; offset += 512) {
    const word = (i) => view.getUint32(offset + i, true)
    check(
      word(0) === 0x0a324655 && word(4) === 0x9e5d5157 && word(508) === 0x0ab16f30,
      'Bad UF2 magic',
    )
    const flags = word(8),
      address = word(12),
      number = word(20),
      total = word(24)
    check(word(16) === PAGE, 'Invalid payload size')
    const data = bytes.subarray(offset + 32, offset + 32 + PAGE)
    if (word(28) === 0xe48bff57) {
      // picotool gen_abs_block: ROM mass-storage workaround for RP2350-E10.
      check(
        !metadata &&
          number === 0 &&
          total === 2 &&
          address === 0x10ffff00 &&
          (flags === 0x2000 || (flags === 0xa000 && word(288) === 0x9957e304)) &&
          data.every((b) => b === 0xef),
        'Unknown absolute UF2 block',
      )
      metadata++
      continue
    }
    check(flags === 0x2000 && word(28) === family, 'Incompatible UF2 flags or family')
    check(
      address >= BASE && address <= LIMIT - PAGE && address % PAGE === 0,
      'Address outside aligned Fruit Jam flash',
    )
    check(!pages.has(address), 'Overlapping flash data')
    count ??= total
    check(total === count && number < total && !numbers.has(number), 'Invalid UF2 numbering')
    numbers.add(number)
    pages.set(address, data)
  }
  check(count && pages.size === count && pages.has(BASE), 'Missing UF2 blocks or boot image')
  const sectors = new Map()
  for (const address of [...pages.keys()].sort((a, b) => a - b)) {
    const start = address - (address % SECTOR)
    if (!sectors.has(start)) sectors.set(start, [])
    sectors.get(start).push({ address, data: pages.get(address) })
  }
  return {
    sectors,
    payloadBytes: count * PAGE,
    eraseBytes: sectors.size * SECTOR,
    metadata,
    family,
  }
}

// A sector may contain addresses outside the UF2. Read those sectors before erase.
export async function program(connection, plan, report) {
  await connection.setExclusiveAccess(2)
  await connection.exitXip()
  const chunks = []
  for (const [address, pages] of plan.sectors) {
    let chunk = chunks.at(-1)
    if (!chunk || address !== chunk.address + chunk.length || chunk.length === 65536) {
      chunk = { address, length: 0, data: new Uint8Array(Math.min(65536, plan.eraseBytes)) }
      chunks.push(chunk)
    }
    if (pages.length !== SECTOR / PAGE) {
      const old = await connection.flashRead(address, SECTOR)
      check(old.length === SECTOR, 'Short read preserving a partial sector')
      chunk.data.set(old, chunk.length)
    }
    for (const page of pages) chunk.data.set(page.data, chunk.length + page.address - address)
    chunk.length += SECTOR
  }
  for (const stage of ['Erasing', 'Programming', 'Verifying']) {
    let done = 0
    report(stage, done, plan.eraseBytes)
    for (const { address, length, data } of chunks) {
      if (stage === 'Erasing') await connection.flashErase(address, length)
      if (stage === 'Programming') await connection.flashWrite(address, data.subarray(0, length))
      if (stage === 'Verifying') {
        const actual = await connection.flashRead(address, length)
        check(
          actual.length === length && actual.every((b, i) => b === data[i]),
          'Readback mismatch at 0x' + address.toString(16),
        )
      }
      done += length
      report(stage, done, plan.eraseBytes)
    }
  }
  report('Rebooting', 0, 0)
  try {
    await connection.rebootRp2350(plan.family === RISCV ? 0x20 : 0x10, 0, 0, 500)
  } catch (error) {
    throw new Error('Programming verified. Reboot command failed: ' + error.message)
  }
}
