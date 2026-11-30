# Programming the Fruit Jam C6 from Windows

Build the merged C6 image from the repository root with the Docker command in
[`build-fruitjam-hosted-c6.sh`](../../../../scripts/build-fruitjam-hosted-c6.sh).
The output is `buildroot-output-docker-images/fruitjam-esp32c6-esp-hosted-3.1.0.bin`.

Use the [Firmware Manager](https://github.com/speccy88/FruitJam-ESP32C6-Firmware-Manager#install-a-firmware)
to load its `SerialESPPassthrough.ino.uf2`. The Fruit Jam then appears as a new
COM port with USB VID/PID `239A:CAFE`. The Pico debug probe has a different USB
identity. The manager's usual custom-image install includes backup and verification.

If the manager stops at “No serial data received” on Windows, keep the
passthrough loaded and close the manager's serial operation. The bridge needs
DTR asserted to transmit. The commands below use the manager's cached esptool
5.3.0 and the supplied line-control configuration. Run them from the Linux
repository root in PowerShell, substituting the actual passthrough COM port.

```powershell
$port = 'COM9'
$esp = Join-Path $env:LOCALAPPDATA 'FruitJamC6FirmwareManager\tools\v5.3.0\Windows-AMD64\esptool.exe'
$image = (Resolve-Path 'buildroot-output-docker-images\fruitjam-esp32c6-esp-hosted-3.1.0.bin').Path
$hash = ((Get-Content "$image.sha256") -split '\s+')[0]
if ((Get-FileHash $image).Hash -ne $hash) { throw 'Image checksum mismatch' }
$dir = Join-Path $env:LOCALAPPDATA 'FruitJamC6FirmwareManager\backups'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$backup = Join-Path $dir ("before-hosted-" + (Get-Date -Format yyyyMMdd-HHmmss) + ".bin")
if (Test-Path $backup) { throw 'Use a new backup filename' }
$prior = $env:ESPTOOL_CFGFILE
$env:ESPTOOL_CFGFILE = (Resolve-Path 'board\adafruit\adafruit_fruit_jam_rp2350\hosted-c6\esptool-passthrough.cfg').Path
function Invoke-C6 {
    & $esp --chip esp32c6 --port $port --baud 115200 --before default-reset --after no-reset @args
    if ($LASTEXITCODE -ne 0) { throw "esptool failed ($LASTEXITCODE)" }
}
try {
    Invoke-C6 chip-id
    $flash = Invoke-C6 flash-id
    if (($flash -join ' ') -notmatch 'flash size:\s*4\s*MB\b') { throw 'Expected 4 MiB C6 flash' }
    Invoke-C6 read-flash 0 ALL $backup
    if ((Get-Item $backup).Length -ne 4194304) { throw 'Incomplete private C6 backup' }
    (Get-FileHash $backup).Hash | Set-Content -Encoding ascii "$backup.sha256"
    Invoke-C6 write-flash 0 $image
    Invoke-C6 verify-flash 0 $image
} finally {
    $env:ESPTOOL_CFGFILE = $prior
}
```

The backup includes per-device state and may contain saved Wi-Fi credentials.
To restore it, use the manager's **Restore backup** operation. The same direct
commands can restore a full backup by setting `$image` to that backup and using
its saved SHA-256.

With the passthrough active, a 1200-baud DTR transition returns the RP2350
to BOOTSEL. Run this with pySerial installed:

```powershell
py -3.12 -c "import serial,sys,time; s=serial.Serial(sys.argv[1],1200); s.dtr=True; time.sleep(0.15); s.dtr=False; s.close()" $port
picotool info -a
```

Confirm the displayed chip ID belongs to the Fruit Jam, install the matching
RP2350 Linux UF2 with `picotool load -u -v`, and boot it using
`picotool reboot -a -c riscv`. Select the board by serial with `--ser` if
multiple devices are attached.
