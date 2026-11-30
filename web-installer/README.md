# Fruit Jam browser installer

[Open the installer](https://speccy88.github.io/fruitjam-linux/). The Linux button programs the latest stable published UF2. The release card displays its required ESP32-C6 firmware when the release declares it. The June 2026 playground release uses WiFiNINA. The Hosted release uses Linux `wlan0` with ESP-Hosted-MCU. [Hosted setup guide](../docs/hosted-network.md)

## Recovery and compatibility

The RP2350 BOOTSEL ROM remains available after an interrupted application update. Hold BOOT/BUTTON1, tap RESET, release BOOT after enumeration, select the RP2350 and repeat the complete installation. A USB data cable is required. The manual fallback is to copy the UF2 to the BOOTSEL volume. Linux boot can be confirmed separately with a USB serial shell and `uname -a`.

Desktop Chrome/Chromium and Edge support the Linux WebUSB flow on compatible systems. The C6 uses desktop Web Serial and Adafruit's temporary serial bridge (239a:cafe). Restore the matching RP2350 application after flashing the C6, then power-cycle. The bridge occupies RP2350 application flash. To keep an unpublished host image, retain its UF2 before starting. Android depends on USB host support and the browser. Safari, Firefox and iOS users can download the UF2 and use a computer with USB mass storage.

Close other flashers and serial terminals. On Windows, the PICOBOOT vendor interface (typically USB interface 1) needs WinUSB. The BOOTSEL storage interface uses the standard mass-storage driver. On Linux, install the official [picotool udev rules](https://github.com/raspberrypi/picotool/tree/master/udev) and reconnect the board.

## Publication from master

Both Pages sites publish directly from master. This repository serves /docs. The public [firmware artifact repository](https://github.com/speccy88/fruitjam-linux-firmware) serves /firmware/manifest.json and /firmware/latest.uf2 from its root on **the same HTTPS origin**, under /fruitjam-linux-firmware/. This keeps firmware binaries out of the Linux source repository and supports direct browser downloads without release-asset redirects. No repository Actions workflow or Linux rebuild is needed.

On the publishing Windows PC, an hourly scheduled task runs web-installer/publish.ps1 under the maintainer's account. It uses Git, Node 22+ and Git Credential Manager to update a dedicated artifact checkout. The task catches up after the PC resumes and has a single-instance policy. Run the script directly after publishing for immediate synchronization. A powered-off or signed-out host delays updates. Other systems can run the Node sync command with cron and commit the two validated files together to artifact master. Publish only after the command exits successfully. Non-fast-forward pushes fail closed.

The sync script checks GitHub's latest stable release, requires exactly one matching Linux UF2, checks available digests, validates all blocks and the RISC-V boot header, then generates the manifest. The browser verifies the same SHA256 before it offers to erase. The bridge and C6 catalog are pinned separately. Review version, provenance, image size, board-specific wiring, SHA256 and C6 flash MD5 when updating them. Use clean merged C6 builds. Device backups can contain private settings.

Use separate plain-text lines such as `Linux kernel: 6.15.0` and `C6 firmware: ESP-Hosted-MCU 3.1.0` in release notes to populate the manifest. Use `WiFiNINA 3.3.0` for a release that needs Adafruit's NINA firmware.

To move the timer to another Windows PC, authenticate Git for the artifact repository, install Node 22 or later and run the following from the source checkout in PowerShell. Keep that checkout and the Node installation at stable paths. Check the exit status after the first run with `Get-ScheduledTaskInfo -TaskName 'Fruit Jam Pages release sync'`.

```powershell
$script = (Resolve-Path web-installer/publish.ps1).Path
$node = (Get-Command node).Source
$action = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument (
    '-NoProfile -NonInteractive -WindowStyle Hidden -File "' + $script + '" -Node "' + $node + '"')
$trigger = New-ScheduledTaskTrigger -Once -At (Get-Date).AddMinutes(1) -RepetitionInterval (New-TimeSpan -Hours 1)
$settings = New-ScheduledTaskSettingsSet -StartWhenAvailable -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName 'Fruit Jam Pages release sync' -Action $action -Trigger $trigger -Settings $settings
```

## Development and testing

Serve two sibling folders from localhost to preserve production paths. Map fruitjam-linux/ to this repository's docs/ and fruitjam-linux-firmware/ to the artifact checkout, then run `python -m http.server` from their parent. Open /fruitjam-linux/. Production requires HTTPS.

```sh
node web-installer/sync.mjs ../fruitjam-linux-firmware/firmware
FRUITJAM_UF2=../fruitjam-linux-firmware/firmware/latest.uf2 \
FRUITJAM_MANIFEST=../fruitjam-linux-firmware/firmware/manifest.json \
node --test web-installer/tests/installer.test.mjs
python web-installer/tests/browser.py http://localhost:8000/fruitjam-linux/ --channel chrome
```

The browser test uses Python Playwright with an installed Chrome or Edge channel. It checks the complete download, SHA256, mobile overflow, radio module and unsupported-browser fallback. The Node suite uses sparse fixtures and a mock device to check partial-sector preservation, bounded transfers, errors and reboot sequencing.

## Hardware validation on November 29, 2026

Tested with desktop Edge on Windows 11 and an Adafruit Fruit Jam RP2350B with 16 MiB flash.

| Operation | Observation |
| --- | --- |
| Install the June 17 Linux release via WebUSB | Readback matched across 2,222 sectors. REBOOT2 selected RISC-V. The separate USB console returned Linux 6.15.0 build #2, riscv32. |
| Install the serial bridge from the public site | The browser programmed 94,464 payload bytes, preserved the unused bytes in the final sector, verified readback and requested an Arm reboot. The Fruit Jam USB serial bridge appeared in Windows. |
| Switch to WiFiNINA | The public site's Web Serial installer verified C6 flash. After restoring the published Linux host, `airliftctl fw` reported firmware 3.3.0. |
| Switch back to ESP-Hosted | The public site's Web Serial installer programmed ESP-Hosted-MCU 3.1.0 and verified the C6 flash digest. |

The deployed site was also exercised at desktop and mobile viewport sizes in Edge. Physical tests on macOS, Linux and Android remain open.

## Protocol and dependencies

Vendored PicoFlash v0.2.0, commit b0983c13c594557a923510b5c63bc892602bd80e (MIT), supplies the PICOBOOT transport. On update, compare its [API, changelog and mock-device tests](https://github.com/piersfinlayson/picoflash/tree/v0.2.0), replace the eight used pkg modules and LICENSE under docs/vendor/picoflash, and rerun the fixture, mock and hardware checks. The board adapter requires the official RP2350 BOOTSEL identity, QFN80 chip info and the 16 MiB flash descriptor. Older silicon with unreliable package reporting can be refused. BOOTSEL cannot authenticate an Adafruit PCB.

UF2 payloads must be 256-byte flash pages of the selected family. Unknown flags, mixed families, overlaps, bad numbering or out-of-range writes stop installation. The recognized picotool RP2350-E10 absolute marker is skipped. Partial sectors are read before erase. Each covered sector is erased, programmed and compared by readback. REBOOT2 selects RISC-V (Linux) or Arm (bridge). Browser success confirms readback and reboot request. A serial console is needed to confirm Linux boot.

The C6 path uses the Apache-2.0 [esptool-js v0.7.1](https://github.com/espressif/esptool-js/tree/v0.7.1) ESM bundle from the pinned npm package. Update bundle.js and LICENSE together. esptool-js uses Espressif's RAM stub, bounded serial writes and flash MD5. The site checks SHA256 before programming. Source and license links for the firmware are in the artifact repository.
