import { ESPLoader, Transport } from '../vendor/esptool/bundle.js'
import { check } from './uf2.mjs'
// The bridge sketch waits for an open CDC terminal, then straps the C6 into ROM.
class BridgeTransport extends Transport {
  async connect(baud, options) {
    await super.connect(baud, options)
    await this.setRTS(false)
    await this.setDTR(true)
    await new Promise((resolve) => setTimeout(resolve, 400))
  }
}
export async function programRadio(port, image, data, approve, report, log) {
  const identity = port.getInfo()
  check(
    identity.usbVendorId === 0x239a && identity.usbProductId === 0xcafe,
    'Select the Fruit Jam serial bridge',
  )
  check(
    data[0] === 0xe9 && data[12] === 13 && data[13] === 0 && data.length <= 4194304,
    'Expected merged ESP32-C6 firmware',
  )
  const transport = new BridgeTransport(port)
  const loader = new ESPLoader({
    transport,
    baudrate: 115200,
    romBaudrate: 115200,
    terminal: { clean() {}, writeLine: log, write: log },
  })
  try {
    report('Identifying ESP32-C6', 0, 0)
    await loader.detectChip('no_reset')
    check(
      loader.chip.CHIP_NAME === 'ESP32-C6' && !loader.secureDownloadMode,
      'Expected an unlocked ESP32-C6',
    )
    await loader.runStub()
    check((await loader.detectFlashSize()) === '4MB', 'Expected 4 MiB C6 flash')
    await approve(
      image.name +
        ' will replace ' +
        data.length.toLocaleString() +
        ' bytes starting at C6 flash offset 0. Keep USB connected.',
    )
    await loader.writeFlash({
      fileArray: [{ address: 0, data }],
      flashMode: 'keep',
      flashSize: 'keep',
      flashFreq: 'keep',
      compress: true,
      eraseAll: false,
      reportProgress: (_, done, total) =>
        report('Programming C6 (compressed transfer)', done, total),
    })
    report('Verifying C6 flash', 0, 0)
    check(
      (await loader.flashMd5sum(0, data.length)).toLowerCase() === image.md5,
      'C6 flash readback digest mismatch',
    )
  } finally {
    if (port.readable) await transport.disconnect()
  }
}
