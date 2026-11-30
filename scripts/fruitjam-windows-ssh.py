#!/usr/bin/env python3
"""Pair Windows OpenSSH with the Fruit Jam over its Linux USB console."""
import argparse
import base64
import hashlib
from ipaddress import IPv4Address
from pathlib import Path
import re
import secrets
import subprocess
import time

import serial
from serial.tools import list_ports


def command(port, text, timeout=10):
    marker = "fj" + secrets.token_hex(8)
    port.reset_input_buffer()
    port.write((text + "\recho " + marker + "-$?\r").encode())
    data = bytearray()
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        data.extend(port.read(port.in_waiting or 1))
        result = re.search(rb"[\r\n](?:[^\r\n]*[#$] )?" + marker.encode() +
                           rb"-(\d+)[\r\n]", data)
        if result:
            if int(result[1]):
                raise RuntimeError("Board command failed: " + text.split()[0])
            return data[:result.start()].decode(errors="replace")
    raise RuntimeError("Timed out waiting for the Linux serial shell")


def write_changed(path, content):
    if not path.exists() or path.read_bytes() != content:
        tmp = path.with_name(path.name + "." + secrets.token_hex(5))
        tmp.write_bytes(content)
        tmp.replace(path)


def station_address(port):
    status = command(port, "/sbin/ifconfig wlan0 || :")
    address = re.search(r"(?m)^\s*inet (?:addr:)?(\d+(?:\.\d+){3})\b", status)
    if address:
        ip = IPv4Address(address[1])
        return None if ip.is_unspecified else str(ip)
    if re.search(r"(?m)^wlan0\s", status):
        return None  # The interface exists and DHCP has not assigned an address yet.

    # Older hosted images have an ifconfig that can only set addresses.
    routes = command(port, "cat /proc/net/route")
    networks = []
    for iface, dest, mask in re.findall(
            r"\b(wlan0)\s+([0-9A-Fa-f]{8})\s+\S+\s+\S+\s+\S+\s+\S+\s+\S+\s+([0-9A-Fa-f]{8})", routes):
        if int(mask, 16):
            networks.append((int.from_bytes(bytes.fromhex(dest), "little"),
                             int.from_bytes(bytes.fromhex(mask), "little")))
    trie = command(port, "cat /proc/net/fib_trie")
    for candidate in re.findall(r"\|-- ([\d.]+)\s+/32 host LOCAL", trie):
        addr = IPv4Address(candidate)
        if any(int(addr) & mask == network for network, mask in networks):
            return str(addr)
    return None


def open_console(requested):
    until = time.monotonic() + 45
    while time.monotonic() < until:
        ports = [p.device for p in list_ports.comports()
                 if (p.vid, p.pid) == (0x0525, 0xA4A7)]
        if not requested and len(ports) > 1:
            raise SystemExit("Select the Fruit Jam Linux console with --port")
        device = requested or (ports[0] if ports else None)
        if device in ports:
            try:
                return serial.Serial(device, 115200, timeout=0.25, write_timeout=2)
            except serial.SerialException as error:
                # Windows can enumerate the port before its device handle is ready.
                if "FileNotFoundError" not in str(error):
                    raise
        time.sleep(0.4)
    raise SystemExit("The selected Fruit Jam Linux USB console did not become available")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", help="Linux console COM port (autodetected by USB ID)")
    args = parser.parse_args()
    sshdir = Path.home() / ".ssh"
    sshdir.mkdir(exist_ok=True)
    identity = sshdir / "id_ed25519_fruitjam"
    if not identity.exists():
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-f", str(identity),
                        "-N", "", "-C", "fruitjam-windows"], check=True)
    public = identity.with_suffix(".pub").read_text().split()
    if len(public) < 2 or public[0] != "ssh-ed25519" or not re.fullmatch(r"[A-Za-z0-9+/=]+", public[1]):
        raise SystemExit("Invalid Windows Fruit Jam public key")
    with open_console(args.port) as port:
        device = port.port
        port.dtr, port.rts = True, False
        time.sleep(0.3)
        command(port, "mkdir -p /mnt/sd/fruitjam")
        command(port, "echo '" + " ".join(public[:2]) + "' > /mnt/sd/fruitjam/windows.pub.new"
                " && mv /mnt/sd/fruitjam/windows.pub.new /mnt/sd/fruitjam/windows.pub")
        key = ip = None
        limit = time.monotonic() + 90
        while time.monotonic() < limit and (not key or not ip):
            try:
                if not key:
                    out = command(port, "dropbearkey -y -f /mnt/sd/fruitjam/host_ed25519")
                    key = re.search(r"(?m)^ssh-ed25519 ([A-Za-z0-9+/=]+)", out)
                if not ip:
                    ip = station_address(port)
            except RuntimeError:
                pass
            if not key or not ip:
                time.sleep(2)
    if not key or not ip:
        raise SystemExit("The board needs a wlan0 address and a persistent Ed25519 host key")
    hosts = sshdir / "known_hosts_fruitjam"
    record = ("fruitjam ssh-ed25519 " + key[1] + "\n").encode()
    if hosts.exists() and hosts.read_bytes().strip() != record.strip():
        raise SystemExit("The board identity differs from the previously paired Fruit Jam")
    write_changed(hosts, record)
    fragment = sshdir / "fruitjam_config"
    write_changed(fragment, ("Host fruitjam\n"
        f"    HostName {ip}\n    User root\n    HostKeyAlias fruitjam\n"
        "    IdentitiesOnly yes\n    IdentityFile ~/.ssh/id_ed25519_fruitjam\n"
        "    UserKnownHostsFile ~/.ssh/known_hosts_fruitjam\n"
        "    StrictHostKeyChecking yes\n").encode())
    config = sshdir / "config"
    current = config.read_bytes() if config.exists() else b""
    include = b"Include ~/.ssh/fruitjam_config"
    if include not in current.splitlines():
        if re.search(rb"(?im)^\s*Host\s+[^\r\n]*\bfruitjam\b", current):
            raise SystemExit("An existing fruitjam SSH alias needs to be reconciled")
        write_changed(config, include + b"\n" + current)
    fingerprint = base64.b64encode(hashlib.sha256(base64.b64decode(key[1])).digest()).decode().rstrip("=")
    print(f"Paired {ip} over {device}, host key SHA256:{fingerprint}")
    subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15", "fruitjam", "uname -m"], check=True)


if __name__ == "__main__":
    main()
