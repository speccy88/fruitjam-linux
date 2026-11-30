import { Picoboot } from '../vendor/picoflash/picoboot.js'
import { PicobootCmd } from '../vendor/picoflash/commands.js'
import { check } from './uf2.mjs'
export function compatible(env, api) {
  return Boolean(env.isSecureContext && env.navigator[api] && env.crypto?.subtle)
}
export function explainError(error) {
  const message = error.message || String(error)
  if (error.name === 'NotFoundError') return 'Device selection cancelled. Reconnect when ready.'
  if (error.name === 'NotAllowedError' || error.name === 'SecurityError')
    return 'Device permission denied. Allow device access in this browser and reconnect.'
  if (/claim interface|access denied|failed to open/i.test(message))
    return message + ' Close other flashers and serial monitors, then check USB permissions.'
  if (/timed? out|timeout|disconnect|transfer failed|readback mismatch/i.test(message))
    return (
      message + ' Re-enter BOOTSEL for RP2350 recovery, or reset the serial bridge for a C6 retry.'
    )
  return message
}
export async function selectRP() {
  const device = await navigator.usb.requestDevice({
    filters: [{ vendorId: 0x2e8a, productId: 0x000f }],
  })
  check(device.vendorId === 0x2e8a && device.productId === 15, 'Use an RP2350 in BOOTSEL mode')
  return Picoboot.fromDevice(device, { endpoint: 15000, commandStatus: 3000, reset: 3000 })
}
export async function identify(connection) {
  const chip = await connection.readChipInfo()
  check(chip.packageSel === 0, 'Expected an RP2350B (QFN80)')
  const cmd = PicobootCmd.chipInfo()
  new DataView(cmd.args.buffer).setUint32(4, 8, true) // SYS_INFO_FLASH_DEV_INFO
  const bytes = await connection.sendCmd(cmd, null)
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  check(
    v.byteLength >= 12 &&
      v.getUint32(0, true) >= 2 &&
      v.getUint32(4, true) & 8 &&
      ((v.getUint32(8, true) >> 8) & 15) === 12,
    'Expected 16 MiB flash on CS0',
  )
}
