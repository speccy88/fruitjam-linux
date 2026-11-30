import { check, parseUF2, program, RISCV, ARM } from './uf2.mjs'
import { compatible, explainError, identify, selectRP } from './device.mjs'
import { catalog, bridge, radios, download } from './firmware.mjs'
const el = (id) => document.getElementById(id)
let linux,
  busy = false,
  radioChanged = false,
  target = 'rp',
  previous = '',
  started = 0
const format = (n) => n.toLocaleString() + ' B'
function log(line) {
  el('log').textContent = (
    el('log').textContent +
    '\n' +
    new Date().toLocaleTimeString() +
    ' ' +
    line
  )
    .trim()
    .slice(-16000)
}
function report(stage, done = 0, total = 0) {
  el('activity').hidden = false
  el('status').textContent = stage
  if (previous !== stage) {
    log(stage)
    previous = stage
    started = performance.now()
  }
  const elapsed = (performance.now() - started) / 1000
  if (total) el('progress').value = done / total
  else el('progress').removeAttribute('value')
  el('metrics').textContent = total
    ? format(done) +
      ' / ' +
      format(total) +
      ' · ' +
      Math.floor((100 * done) / total) +
      '% · ' +
      elapsed.toFixed(1) +
      ' s' +
      (done && elapsed > 0 ? ' · ' + Math.round(done / elapsed / 1024) + ' KiB/s' : '')
    : ''
}
function finish(message, success) {
  report(message)
  el('progress').hidden = true
  el('status').style.color = success ? '#006e68' : '#853b19'
}
function render() {
  const rp = target === 'rp',
    usb = compatible(window, 'usb'),
    serial = compatible(window, 'serial')
  el('rp').hidden = !rp
  el('c6').hidden = rp
  el('rpTab').setAttribute('aria-pressed', String(rp))
  el('c6Tab').setAttribute('aria-pressed', String(!rp))
  for (const id of ['rpTab', 'c6Tab', 'radio']) el(id).disabled = busy
  el('linux').disabled = busy || !usb || !linux
  el('installBridge').disabled = busy || !usb
  el('installC6').disabled = busy || !serial
  el('support').textContent = !isSecureContext
    ? 'Open this page over HTTPS to program a device.'
    : rp && !usb
      ? 'WebUSB is unavailable. Download the UF2 and copy it to the BOOTSEL drive.'
      : !rp && !serial
        ? 'C6 programming needs desktop Chromium with Web Serial. See troubleshooting for the desktop manager.'
        : ''
  const image = rp ? linux : radios[el('radio').value]
  el('specTitle').textContent = rp ? 'Linux release' : 'Radio firmware'
  el('links').hidden = !rp
  el('spec').replaceChildren()
  if (!image) {
    el('spec').textContent = 'Release information unavailable.'
    return
  }
  const rows = rp
    ? [
        ['Board', image.board],
        ['CPU', image.architecture],
        ['Release', image.releaseTag],
        ['Published', image.published.slice(0, 10)],
        ['Kernel', image.kernel],
        ['Wi-Fi firmware', image.radio],
      ]
    : [
        ['Target', 'ESP32-C6 AirLift'],
        ['Firmware', image.name],
        ['Transport', 'USB serial bridge'],
      ]
  rows.push(['File size', format(image.size)], ['SHA256', image.sha256])
  for (const [key, value] of rows.filter((row) => row[1])) {
    const row = document.createElement('div'),
      dt = document.createElement('dt'),
      dd = document.createElement('dd')
    dt.textContent = key
    if (key === 'SHA256') {
      const code = document.createElement('code')
      code.textContent = value
      dd.append(code)
    } else dd.textContent = value
    row.append(dt, dd)
    el('spec').append(row)
  }
}
function approve(text) {
  el('plan').textContent = text
  el('board').checked = false
  el('write').disabled = true
  const dialog = el('confirm')
  dialog.returnValue = 'cancel'
  dialog.showModal()
  return new Promise((resolve, reject) =>
    dialog.addEventListener(
      'close',
      () => {
        if (dialog.returnValue === 'write' && el('board').checked) resolve()
        else reject(new Error('Cancelled before programming.'))
      },
      { once: true },
    ),
  )
}
el('board').onchange = () => {
  el('write').disabled = !el('board').checked
}
async function run(action) {
  if (busy) return
  busy = true
  previous = ''
  render()
  el('progress').hidden = false
  el('status').style.color = ''
  try {
    await action()
  } catch (error) {
    finish(explainError(error), false)
  } finally {
    busy = false
    render()
  }
}
async function withRP(image, family) {
  report('Select the RP2350 bootloader')
  const pico = await selectRP()
  try {
    report('Identifying RP2350B and flash')
    const connection = await pico.connect()
    await identify(connection)
    const bytes = await download(image, report)
    report('Checking UF2 blocks and sectors')
    const plan = parseUF2(bytes, family)
    const sectors = [...plan.sectors.keys()],
      ranges = []
    for (const a of sectors) {
      if (ranges.length && ranges.at(-1)[1] === a) ranges.at(-1)[1] = a + 4096
      else ranges.push([a, a + 4096])
    }
    const text = ranges
      .map(([a, b]) => '0x' + a.toString(16) + '–0x' + (b - 1).toString(16))
      .join(', ')
    const summary =
      (image.releaseTag || image.name) +
      '\n' +
      format(plan.payloadBytes) +
      ' of firmware. Erase and verify ' +
      sectors.length +
      ' sectors (' +
      format(plan.eraseBytes) +
      ').\n' +
      text
    log(summary)
    report('Waiting for board confirmation')
    await approve(summary)
    await program(connection, plan, report)
    finish(
      family === RISCV
        ? 'Flash readback verified. RISC-V reboot requested. Check the USB console for the Linux prompt.'
        : 'Bridge readback verified. Arm reboot requested. Continue with Connect and flash C6.',
      true,
    )
  } finally {
    await pico.disconnect()
    if (pico.device.opened) await pico.device.close().catch(() => {})
  }
}
el('linux').onclick = () => run(() => withRP(linux, RISCV))
el('installBridge').onclick = () => run(() => withRP(bridge, ARM))
el('installC6').onclick = () =>
  run(async () => {
    const image = radios[el('radio').value]
    report('Select the Fruit Jam serial bridge')
    const port = await navigator.serial.requestPort({
      filters: [{ usbVendorId: 0x239a, usbProductId: 0xcafe }],
    })
    const data = await download(image, report)
    const { programRadio } = await import('./radio.mjs')
    await programRadio(port, image, data, approve, report, log)
    finish(
      image.name +
        ' verified in C6 flash. Restore the matching RP2350 application and power-cycle.',
      true,
    )
  })
for (const [id, name] of [
  ['rpTab', 'rp'],
  ['c6Tab', 'c6'],
])
  el(id).onclick = () => {
    target = name
    render()
  }
el('radio').onchange = () => {
  radioChanged = true
  render()
}
el('copy').onclick = async () => {
  try {
    await navigator.clipboard.writeText(el('log').textContent)
    el('copy').textContent = 'Copied'
  } catch {
    el('copy').textContent = 'Select and copy the log above'
  }
}
el('bridgeFile').href = new URL(bridge.file, catalog)
el('uf2').href = new URL('latest.uf2', catalog)
render()
try {
  const r = await fetch(new URL('manifest.json', catalog), { cache: 'no-cache', redirect: 'error' })
  check(r.ok, 'Manifest HTTP ' + r.status)
  const m = await r.json()
  check(
    m.board === 'Adafruit Fruit Jam RP2350B' &&
      m.uf2Family === 'rp2350-riscv' &&
      m.file === 'latest.uf2' &&
      /^[0-9a-f]{64}$/.test(m.sha256) &&
      /^https:\/\/github\.com\/speccy88\/fruitjam-linux\/releases\/tag\//.test(m.releaseURL),
    'Invalid release manifest',
  )
  linux = m
  if (m.radio) {
    el('radioRequirement').textContent = 'The latest Linux release uses ' + m.radio + '.'
    const recommended = Object.keys(radios).find((key) => radios[key].name === m.radio)
    if (recommended && !busy && !radioChanged) el('radio').value = recommended
  }
  el('notes').href = m.releaseURL
  log('Loaded ' + m.releaseTag)
  render()
} catch (error) {
  log(error.message)
  el('spec').textContent =
    'Release manifest unavailable. Reload to retry, or use the GitHub release.'
}
