import { readFile, writeFile, mkdir, rename } from 'node:fs/promises'
import path from 'node:path'
import { pathToFileURL } from 'node:url'
import { check, digest, parseUF2, RISCV } from '../docs/installer/uf2.mjs'
const repo = 'https://github.com/speccy88/fruitjam-linux'
export function selectAsset(release) {
  check(!release.draft && !release.prerelease && release.published_at, 'Expected a stable release')
  const assets = release.assets.filter((a) =>
    /^adafruit-fruitjam-rp2350-linux(?:-[\w.-]+)?\.uf2$/i.test(a.name),
  )
  check(assets.length === 1, 'Expected exactly one Fruit Jam Linux UF2')
  const asset = assets[0]
  check(
    asset.browser_download_url.startsWith(repo + '/releases/download/') &&
      asset.size > 0 &&
      asset.size <= 33554944,
    'Invalid release asset',
  )
  return asset
}
export async function manifest(release, asset, data) {
  const sha256 = await digest(data)
  const notes = release.body || ''
  const reported = notes.match(/UF2 SHA256\s*:\s*[`\s]*([\da-f]{64})/i)?.[1]
  if (reported) check(reported.toLowerCase() === sha256, 'Published checksum mismatch')
  if (asset.digest) check(asset.digest === 'sha256:' + sha256, 'GitHub digest mismatch')
  check(asset.size === data.length, 'Release asset size mismatch')
  const plan = parseUF2(data, RISCV)
  // Image definition in the initial 4 KiB of a bootable RP2350 flash image.
  const first = new Uint8Array(4096)
  for (const page of plan.sectors.get(0x10000000)) first.set(page.data, page.address - 0x10000000)
  const words = new DataView(first.buffer)
  let bootable = false
  for (let i = 0; i <= 4088; i += 4) {
    if (
      words.getUint32(i, true) === 0xffffded3 &&
      (words.getUint32(i + 4, true) & 0xff0fffff) === 0x11010142
    )
      bootable = true
  }
  check(bootable, 'Missing RP2350 RISC-V executable image definition')
  return {
    releaseTag: release.tag_name,
    releaseName: release.name || release.tag_name,
    published: release.published_at,
    originalFilename: asset.name,
    size: data.length,
    sha256,
    board: 'Adafruit Fruit Jam RP2350B',
    architecture: 'RISC-V Hazard3',
    uf2Family: 'rp2350-riscv',
    kernel:
      notes.match(/^Linux kernel: *(\d+\.\d+\.\d+)\s*$/m)?.[1] ||
      notes.match(/Linux \(none\) (\d+\.\d+\.\d+)/)?.[1] ||
      null,
    radio: notes.match(/^C6 firmware: *(ESP-Hosted-MCU 3\.1\.0|WiFiNINA 3\.3\.0)\s*$/m)?.[1] || null,
    releaseURL: release.html_url,
    assetURL: asset.browser_download_url,
    file: 'latest.uf2',
    payloadBytes: plan.payloadBytes,
  }
}
async function get(url, headers = {}) {
  const res = await fetch(url, { headers, signal: AbortSignal.timeout(120000) })
  check(res.ok, 'HTTP ' + res.status + ' fetching ' + url)
  return res
}
export async function sync(dir) {
  const release = await (
    await get('https://api.github.com/repos/speccy88/fruitjam-linux/releases/latest')
  ).json()
  const asset = selectAsset(release)
  let data
  try {
    data = await readFile(path.join(dir, 'latest.uf2'))
  } catch (e) {
    if (e.code !== 'ENOENT') throw e
  }
  if (!data || !asset.digest || 'sha256:' + (await digest(data)) !== asset.digest)
    data = new Uint8Array(await (await get(asset.browser_download_url)).arrayBuffer())
  for (const sum of release.assets.filter(
    (a) =>
      /^(SHA256SUMS(?:\.txt)?|checksums\.txt)$/i.test(a.name) || a.name === asset.name + '.sha256',
  )) {
    const lines = (await (await get(sum.browser_download_url)).text()).trim().split(/\r?\n/)
    const hashes = lines
      .map((s) => s.trim().match(/^([a-f\d]{64})\s+\*?(?:\.\/)?(.+)$/i))
      .filter((m) => m && m[2] === asset.name)
      .map((m) => m[1])
    if (sum.name === asset.name + '.sha256' && /^[a-f\d]{64}$/i.test(lines[0]))
      hashes.push(lines[0])
    check(
      hashes.length === 1 && hashes[0].toLowerCase() === (await digest(data)),
      'Checksum file mismatch or missing entry',
    )
  }
  const result = await manifest(release, asset, data)
  await mkdir(dir, { recursive: true })
  for (const [name, content] of [
    ['latest.uf2', data],
    ['manifest.json', JSON.stringify(result, null, 2) + '\n'],
  ]) {
    await writeFile(path.join(dir, name + '.tmp'), content)
    await rename(path.join(dir, name + '.tmp'), path.join(dir, name))
  }
  console.log(result.releaseTag + ' ' + result.sha256)
}
if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
  check(process.argv[2], 'Usage: node web-installer/sync.mjs ARTIFACT-FIRMWARE-DIRECTORY')
  await sync(path.resolve(process.argv[2]))
}
