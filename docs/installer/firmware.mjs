import { check, digest } from './uf2.mjs'
export const catalog = new URL('../../fruitjam-linux-firmware/firmware/', document.baseURI)
export const radios = {
  hosted: {
    name: 'ESP-Hosted-MCU 3.1.0',
    file: 'fruitjam-esp32c6-esp-hosted-3.1.0.bin',
    size: 1161632,
    sha256: 'd2387458c8917cd1b89a4f29250bc9af384a5d7d4f1510ffcd667b221a58ba3f',
    md5: 'd677a044d0358b120b73eb7d03b2c1bc',
  },
  nina: {
    name: 'WiFiNINA 3.3.0',
    file: 'NINA_ADAFRUIT-fruitjam_c6-3.3.0.bin',
    size: 1626112,
    sha256: 'be9e75c08a4409b6721167cc4c8200180eb4322c89b6848b8fa2573bc77e53f6',
    md5: '3102054963d7ddd6b51e5733c8d7f0b0',
  },
}
export const bridge = {
  name: 'Fruit Jam serial bridge',
  file: 'SerialESPPassthrough.ino.uf2',
  size: 189440,
  sha256: 'c9662e4c428fe46454f717f57149109cc23288806cf191cc19fd80dabfc804b4',
}
export async function download(image, report) {
  const url = new URL(image.file, catalog)
  check(
    url.origin === location.origin && url.pathname.startsWith(catalog.pathname),
    'Unexpected firmware URL',
  )
  const res = await fetch(url, { redirect: 'error' })
  check(res.ok, 'Firmware download failed: HTTP ' + res.status)
  check(
    Number.isSafeInteger(image.size) && image.size > 0 && image.size <= 33554944,
    'Invalid firmware size',
  )
  const data = new Uint8Array(image.size)
  const reader = res.body.getReader()
  let offset = 0
  report('Downloading', 0, data.length)
  while (true) {
    const { done, value } = await reader.read()
    if (done) break
    check(offset + value.length <= data.length, 'Download exceeds manifest size')
    data.set(value, offset)
    offset += value.length
    report('Downloading', offset, data.length)
  }
  check(offset === data.length, 'Incomplete download')
  report('Validating SHA256', 0, 0)
  check((await digest(data)) === image.sha256, 'SHA256 mismatch')
  return data
}
