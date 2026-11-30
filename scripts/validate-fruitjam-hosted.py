#!/usr/bin/env python3
"""Check the exported Fruit Jam Hosted image before writing the board."""
import hashlib
from pathlib import Path
import struct
import sys
import tarfile


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def main(directory):
    binary = (directory / "flash-image.bin").read_bytes()
    boot = (directory / "bootloader.bin").read_bytes()
    tree = (directory / "adafruit_fruit_jam_rp2350_hosted.dtb").read_bytes()
    kernel = (directory / "Image").read_bytes()
    require(len(boot) and tree.startswith(bytes.fromhex("d00dfeed")), "missing bootloader or DTB")
    require(b"adafruit,fruitjam-esp-hosted\0" in tree, "missing Hosted device")
    require(b"RISCV" in kernel[:64], "wrong Linux architecture")
    require(len(boot) + len(tree) + len(kernel) <= 6 << 20, "kernel overlaps filesystem")
    require(binary.startswith(boot + tree + kernel), "combined boot image mismatch")
    magic, length = struct.unpack_from("<II", binary, 6 << 20)
    require(magic == 0x28CD3D45 and 0 < length <= 10 << 20, "invalid CramFS partition")
    require((6 << 20) + length <= len(binary) <= 16 << 20, "flash extent mismatch")
    expected = ["usr/bin/kilo", "usr/bin/fruitjam-wifi", "usr/sbin/dropbear", "usr/libexec/sftp-server",
                "usr/bin/micropython", "usr/libexec/fruitjam/busybox", "usr/sbin/fruitjam-networkd",
                "bin/rm", "usr/bin/nc", "usr/bin/wget"]
    with tarfile.open(directory / "rootfs.tar") as archive:
        members = {m.name.removeprefix("./"): m for m in archive}
        for name in expected:
            obj = members.get(name)
            require(obj and obj.isfile() and obj.mode & 0o111 and
                    archive.extractfile(obj).read(4) == b"bFLT", "invalid executable " + name)
        for name in ("usr/bin/fruitjam-fetch",
                     "etc/ssl/fruitjam-roots", "usr/lib/micropython/requests.py"):
            require(name in members and members[name].size, "missing " + name)
        require("usr/bin/airliftctl" not in members, "stale NINA payload")
        require(not {"bin/vi", "usr/bin/vi"} & members.keys(), "stale vi executable")
        editor = members.get("etc/profile.d/editor.sh")
        require(editor and archive.extractfile(editor).read().strip() == b"export EDITOR=/usr/bin/kilo",
                "missing Kilo editor profile")
        wget = archive.extractfile(members["usr/bin/wget"]).read()
        require(b"/usr/bin/fruitjam-fetch\0" in wget, "wget is missing the hosted HTTPS client")
        scp = members.get("usr/bin/scp")
        require(scp and scp.issym() and scp.linkname == "../sbin/dropbear",
                "missing Dropbear scp applet")
        require("usr/bin/fruitjam-shell" not in members and
                not any("telnet" in Path(name).name.lower() for name in members),
                "unexpected telnet entry in SSH profile")
        services = archive.extractfile(members["usr/bin/fruitjam-services"]).read()
        require(not {"usr/sbin/fruitjam-ftpd", "usr/sbin/ftpd"} & members.keys(),
                "unexpected FTP server in SSH profile")
        require(b"telnetd" not in services and b"fruitjam-ftpd" not in services,
                "service manager includes a retired remote service")
    uf2 = (directory / "flash-image.uf2").read_bytes()
    blocks = (len(binary) + 255) // 256
    require(len(uf2) == blocks * 512, "incorrect UF2 size")
    for i in range(blocks):
        block = uf2[i * 512:(i + 1) * 512]
        start, tag, flags, addr, size, index, count, family = struct.unpack_from("<8I", block)
        require((start, tag, flags, addr, size, index, count, family) ==
                (0x0A324655, 0x9E5D5157, 0x2000, 0x10000000 + i * 256, 256, i, blocks, 0xE48BFF5A)
                and block[-4:] == bytes.fromhex("306fb10a"), f"invalid UF2 block {i}")
        payload = binary[i * 256:(i + 1) * 256]
        require(block[32:32 + len(payload)] == payload, f"UF2 data mismatch at block {i}")
    print(f"kernel {len(kernel):,} bytes; CramFS {length:,} bytes; "
          f"UF2 {len(uf2):,} bytes; SHA256 {hashlib.sha256(uf2).hexdigest()}")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
