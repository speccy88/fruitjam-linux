# Fruit Jam ESP-Hosted Linux

The network-first Buildroot target is `adafruit_fruit_jam_rp2350_hosted_defconfig`. It pairs the RP2350 with Fruit Jam ESP32-C6 station firmware built from ESP-Hosted v3.1.0. Linux owns the `wlan0` address, routes, DNS and sockets. Use `fruitjam-wifi scan`, `fruitjam-wifi status` and `fruitjam-wifi join` on the USB console. The last command reads `SSID=` and `PASSWORD=` from `/mnt/sd/fruitjam/wifi.conf`. The network service retries association and owns DHCP and clock synchronization.

## Windows access

With a writable microSD card installed, provision the Wi-Fi file locally. Then pair the Windows OpenSSH client over the Linux USB console. Close the serial terminal first. This command needs Python with pySerial installed.

```powershell
py -3.12 scripts/fruitjam-windows-ssh.py
ssh fruitjam
scp .\demo.py fruitjam:/mnt/sd/demo.py
ssh fruitjam "micropython /mnt/sd/demo.py"
sftp fruitjam
```

Pairing creates a dedicated Windows Ed25519 identity, sends its public key to the SD card, and pins the board's persistent public host key over USB. Re-run pairing if the DHCP address changes. The board admits one SSH, SCP or SFTP connection at a time on TCP 22. The hosted image omits the FTP server and Telnet utilities. Put user pages in `/mnt/sd/www` and visit `http://<wlan0-address>/` from the LAN. Open `http://<wlan0-address>/playground` for live status, the three button states, NeoPixel controls, and ADC reads. The board's loopback playground provides the full set of controls, including Berry scripts and BOOTSEL.

Use `ifconfig wlan0` to see the current IPv4 address and interface counters. The Linux USB console remains available at 115200 baud. On the Windows test PC it enumerated as COM13.

```powershell
py -3.12 -m serial.tools.miniterm COM13 115200
```

Press Ctrl+] to close miniterm before running the USB pairing command.

### Editing on the board

Kilo is the hosted image's default editor. Open a file on the writable SD card from PowerShell.

```powershell
ssh -t fruitjam "kilo /mnt/sd/demo.py"
```

Type to edit. Press Ctrl+S to save, Ctrl+F to find text, and Ctrl+Q to quit. Kilo uses the terminal's reported dimensions, with an 80×24 fallback on serial consoles and SSH sessions that supply no dimensions.

Kilo accepts regular text files up to 16 KiB of editor text, including line endings and charging each tab as eight bytes. It also limits documents to 384 rows and 1,024 bytes per line. Saving writes to a temporary file in the same directory, flushes it, and replaces the original only after those steps succeed. If the filesystem runs out of space, free some space and press Ctrl+S again. Saving through symbolic links or to multiply linked files is unsupported.

## MicroPython and web requests

MicroPython uses Linux sockets and the DHCP resolver. Trusted public roots are indexed in CramFS. HTTPS requires a current clock. Use streaming for downloads larger than the interpreter heap.

```python
import requests
import socket

print(socket.getaddrinfo("example.com", 443)[0][-1])
with requests.get("https://example.com/", stream=True) as response:
    print(response.status_code)
    with open("/mnt/sd/example.html", "wb") as output:
        for chunk in response.iter_content(1024):
            output.write(chunk)
```

The shell command `wget -O /mnt/sd/example.html https://example.com/` uses the same HTTPS client. The [Toybox measurements](hosted-toybox-comparison.md) explain the choice of command-line utilities.

The no-MMU kernel reserves 1 MiB early in boot. It keeps 896 KiB available for executable mappings and lets ordinary private buffers use the upper 128 KiB when general RAM fragments. Closing a program releases its pages for reuse. The hosted profile also reduces the TCP source-port selection table from 256 KiB to 16 KiB. MicroPython has a separate bounded heap. Import Python modules from `/usr/lib/micropython` or put your own modules in `/mnt/sd/lib`.

The Hosted image bounds its RAM-backed filesystems to 128 KiB on `/tmp`, 96 KiB on `/run`, and 64 KiB on `/dev/shm`. Each limit includes file data and a page per inode. A sparse file consumes capacity according to its logical length. An unlinked file held open by a process or a shared mapping retains its charge until that reference is released. Check available space with `df -k /tmp /run /dev/shm` and use `/mnt/sd` for larger files.

## Build and program

Build the C6 image with `scripts/build-fruitjam-hosted-c6.sh`. Use the repository's Docker Buildroot workflow for Linux, selecting the hosted defconfig and a clean target output when switching profiles. Export `bootloader.bin`, `Image`, `adafruit_fruit_jam_rp2350_hosted.dtb`, `rootfs.tar` and `flash-image.bin` together. Convert the BIN with `picotool uf2 convert flash-image.bin flash-image.uf2 --family rp2350-riscv`. Run `python scripts/validate-fruitjam-hosted.py <export-directory>`.

In Fruit Jam ESP32-C6 Firmware Manager, select the custom merged C6 binary at offset zero, back up the current C6 to a private directory, and write and verify the new image. Return the RP2350 to BOOTSEL, write and verify the hosted Linux UF2, and boot the RISC-V core. Keep the original C6 backup paired with the previous Linux UF2 for recovery.

For a Windows passthrough that needs DTR asserted, see the [C6 programming and backup commands](../board/adafruit/adafruit_fruit_jam_rp2350/hosted-c6/WINDOWS.md).

The Windows acceptance run uses `py -3.12 scripts/fruitjam-hosted-smoke.py --ip <wlan0-address> --minutes 60`. It checks both modern and classic SCP, verifies that TCP ports 21 and 23 refuse connections, and then runs repeated SFTP transfers for the requested duration. Each cycle compares file hashes and fetches the board's web page while MicroPython holds an HTTPS connection open over SSH. The test records Linux uptime and `/proc/buddyinfo` on each cycle. Use the serial console to check the kernel log for allocation failures.

### CLI and filesystem regression

Run the suite from the host with the pinned `fruitjam` SSH alias and the Linux USB CDC console free. It creates uniquely named scratch directories on the microSD and RAM-backed filesystems and fills the bounded `/tmp` during the editor test. Run it while other users and programs are idle.

```powershell
python scripts/fruitjam-cli-stress.py --cdc COM13 --cycles 8 --ramfs-probe path/to/ramtest
```

To check a userspace build before flashing it, put its `hush` and `kilo` executables in a temporary directory on an executable filesystem on the board and pass that directory with `--bin-dir`. The suite runs those two binaries and searches the same directory first for other utilities. The board runs its installed kernel and services throughout the check.

Build `scripts/fruitjam-ramfs-test.c` using the Hosted Buildroot output's `host/bin/riscv32-linux-gcc -Os -fPIC -static -Wl,-elf2flt=-r` and set the probe's stack to 4 KiB with the matching `riscv32-linux-flthdr -s 4096`. The optional probe verifies shared mappings, sparse-write rejection, truncate, file lifetime after unlink, and reclamation on each bounded mount. The main suite runs file operations, process and shell checks, application calls, and memory-allocation recovery over both SSH and USB CDC. It downloads each 9 MiB copy for host-side SHA-256 verification, checks that the boot ID and OOM-kill count stay unchanged, and compares timestamped kernel diagnostics with those present at the start of the run.

### November 30, 2026 physical checks

With one page free on `/tmp`, the earlier Kilo build reported writing 16 bytes but replaced the file with an empty file. The corrected build uses checked writes before replacing the original. The same test over Windows SSH reported ENOSPC, left the original bytes intact, removed its staging file, and saved the pending edits when space was freed. A separate USB CDC session opened a new microSD file, saved the expected text, and exited. The OOM-kill count remained zero. The RP2350 image used for those checks was verified by `picotool` and had UF2 SHA-256 `097598353d689b8b07760e386d9cd20fa6ff95cfdab66d2c3700d3ae765d6fb7`.

The scratch filesystem probe passed on `/tmp`, `/run`, and `/dev/shm` before the editor change. The probe kept a shared mapping live after unlink and checked that capacity returned after unmapping. It also verified that failed writes and truncates left the mapping contents and accounting intact.

The compact Hush shell previously returned zero for the most recent background child after it had already been reaped. The source fix keeps that child's status in builds that omit job control. The CLI suite exercises a normal nonzero exit and termination by signal.

## Kilo image verification on November 29, 2026

The flashed RP2350 UF2 has SHA-256 `cac830455fef2c3b8658d0f13288dee1604a2a86b71f149c4fdda625b82fc60b`. The hosted image installs Kilo at `/usr/bin/kilo` and sets `EDITOR` in the login profile. The 49,908-byte Kilo executable replaces the 96,156-byte BusyBox `vi` executable. The compressed root filesystem is 36 KiB smaller.

The physical board saved the expected bytes to microSD using Kilo over both Windows SSH and USB CDC. The SSH test also used Ctrl+F and exercised the 80×24 fallback with a client that supplied no terminal dimensions.

After the flash, the board rejoined Wi-Fi and passed a short Windows regression check covering SFTP, both SCP modes, LAN HTTP, MicroPython HTTPS, and HTTPS with `wget`.

## Network acceptance before the Kilo update on November 29, 2026

| Component | Verified image | SHA-256 |
| --- | ---: | --- |
| RP2350 Linux UF2 | 19,496,960 bytes | `c37e4826ac27eca1ee7da69a28df9f3f9d8ee60328cfb5e5949debdab9781648` |
| ESP32-C6 merged binary | 1,161,632 bytes | `d2387458c8917cd1b89a4f29250bc9af384a5d7d4f1510ffcd667b221a58ba3f` |

`picotool` verified the flashed RP2350 image. The C6 programmed bytes matched the merged binary on readback, and Linux reported firmware version `3.1.0` over SPI. The Linux kernel occupied 2,393,068 bytes and the compressed root filesystem occupied 3,457,024 bytes. Removing the FTP and Telnet utilities reduced the compressed filesystem by 288 KiB relative to the preceding hosted build.

Windows `sftp`, default `scp`, and `scp -O` each uploaded and downloaded a 133,119-byte binary. All three downloads matched the original SHA-256. The service list showed SSH on TCP 22 and HTTP on TCP 80. A Windows TCP connection to either 21 or 23 received a refusal. An interactive SSH terminal and a noninteractive remote command both succeeded.

MicroPython sent a UDP query to the DHCP-provided resolver, fetched HTTP, and rejected wrong-host, expired, and untrusted TLS certificates. A deliberate 256 KiB Python allocation raised `MemoryError`; the same interpreter then completed a verified HTTPS request and read all 577 response bytes.

After a physical power cycle, Linux obtained a DHCP lease, Windows logged in with the previously pinned key, and the board completed 89 consecutive test cycles over an uninterrupted hour. Each cycle round-tripped 100,007 bytes over SFTP, resolved DNS, streamed a verified HTTPS response from MicroPython over SSH, and served HTTP to Windows. The 81 USB console samples all succeeded. Sampled Linux `MemAvailable` ranged from 468 to 1,408 KiB and `MemFree` from 436 to 1,552 KiB. Uptime increased continuously. The kernel log contained no allocation failure, OOM kill, or panic. Eight invalid SPI frames counted during startup stayed at eight throughout the test. The driver reported zero SPI transfer errors, receive allocation failures, and receive backlog drops at the end.

With the same image, an SFTP-uploaded MicroPython script streamed 111,436 bytes over verified HTTPS to the SD card in 1 KiB chunks. The file downloaded to Windows over SFTP matched SHA-256 `18460ff5649a4ae0c9731e962ee48bd5d397cf086c5000cd91575b8d7b1cdfa5`. MicroPython reported 64,176 heap bytes free before the request, 50,144 with the TLS stream open, and 63,104 after cleanup and garbage collection.

| Workload at the time of the USB sample | Linux `MemAvailable` | Largest free block in the normal buddy allocator |
| --- | ---: | ---: |
| Idle before the measurements | 1,220 KiB | 128 KiB |
| Authenticated SSH shell | 968 KiB | 64 KiB |
| Active SFTP download | 972 KiB | 64 KiB |
| MicroPython HTTPS over SSH | 660 KiB | 64 KiB |
| Idle after cleanup | 1,384 KiB | 128 KiB |

These samples include the small `/proc` reader running on the board. The kernel's reserved executable pool is separate from the normal buddy allocator. The microSD reported a FAT dirty-volume warning at boot. All tested file hashes matched; filesystem repair was outside these tests.

One unplug/reconnect of Fruit Jam power was witnessed on this image. Linux rejoined the LAN, resolved DNS, and accepted its existing Windows SSH key. Three software-initiated restarts also passed on the preceding hosted build. The two additional physical power cycles in the acceptance plan are pending. The SD card was returned to read-write mode when the follow-up test window closed.
