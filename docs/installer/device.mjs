import {Picoboot} from '../vendor/picoflash/picoboot.js';
import {PicobootCmd} from '../vendor/picoflash/commands.js';
import {check} from './uf2.mjs';
export function compatible(env, api) {
  return Boolean(env.isSecureContext && env.navigator[api] && env.crypto?.subtle);
}
export async function selectRP() {
  const device = await navigator.usb.requestDevice({filters:[{vendorId:0x2e8a,productId:0x000f}]});
  check(device.vendorId === 0x2e8a && device.productId === 15, 'Use an RP2350 in BOOTSEL mode');
  return Picoboot.fromDevice(device,{endpoint:15000,commandStatus:3000,reset:3000});
}
export async function identify(connection) {
  const chip = await connection.readChipInfo();
  check(chip.packageSel === 0,'Expected an RP2350B (QFN80)');
  const cmd = PicobootCmd.chipInfo();
  new DataView(cmd.args.buffer).setUint32(4,8,true); // SYS_INFO_FLASH_DEV_INFO
  const bytes = await connection.sendCmd(cmd,null);
  const v = new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  check(v.byteLength >= 12 && v.getUint32(0,true) >= 2 && (v.getUint32(4,true)&8) &&
    ((v.getUint32(8,true) >> 8) & 15) === 12,'Expected 16 MiB flash on CS0');
}
