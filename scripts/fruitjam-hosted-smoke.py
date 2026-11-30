#!/usr/bin/env python3
"""Exercise the Fruit Jam using unmodified OpenSSH clients and HTTP from the LAN."""
import argparse
import hashlib
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request


def run(command, *, stdin=None):
    result = subprocess.run(command, input=stdin, capture_output=True, timeout=120)
    if result.returncode:
        raise RuntimeError(f"{command[0]} exited {result.returncode}: "
                           + result.stderr.decode(errors="replace")[-1000:])
    return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ssh", default="fruitjam", help="provisioned SSH alias")
    parser.add_argument("--ip", required=True, help="current wlan0 address")
    parser.add_argument("--minutes", type=float, default=60)
    options = parser.parse_args()
    common = ["-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=yes",
              "-o", "ConnectTimeout=12"]
    ssh = ["ssh", *common, options.ssh]
    sftp = ["sftp", *common, "-b", "-", options.ssh]
    remote = "/mnt/sd/fruitjam/smoke-" + secrets.token_hex(6)
    previous_uptime = 0
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        sample = folder / "payload.bin"
        sample.write_bytes(os.urandom(100_007))
        expected_hash = hashlib.sha256(sample.read_bytes()).hexdigest()
        script = folder / "fetch.py"
        script.write_text(
            'import requests, socket, sys\n'
            'print(socket.getaddrinfo("example.com", 443)[0][-1])\n'
            'with requests.get("https://example.com", stream=True) as r:\n'
            '    assert r.status_code == 200\n'
            '    print("FJ_HTTPS_OPEN")\n'
            '    sys.stdout.flush()\n'
            '    assert sys.stdin.readline().strip() == "continue"\n'
            '    received = sum(len(chunk) for chunk in r.iter_content(512))\n'
            '    assert received > 0\n'
            '    print("FJ_HTTPS_OK", received)\n'
            'with open("/proc/uptime") as f:\n'
            '    print("FJ_UPTIME", f.read().split()[0])\n', encoding="ascii")
        paths = [sample.as_posix(), (folder / "received.bin").as_posix(), script.as_posix()]
        def batch(*commands):
            return run(sftp, stdin=("\n".join(commands) + "\n").encode())
        iteration = 0
        batch(f"mkdir {remote}")
        try:
            for name, flags in (("scp-default", []), ("scp-classic", ["-O"])):
                scp = ["scp", *common, *flags]
                target = f"{options.ssh}:{remote}/{name}"
                download = folder / name
                run([*scp, str(sample), target])
                run([*scp, target, str(download)])
                if hashlib.sha256(download.read_bytes()).hexdigest() != expected_hash:
                    raise ValueError(f"{name} round-trip hash mismatch")
                print(f"{name}: {sample.stat().st_size} bytes, SHA256 {expected_hash}", flush=True)
            for port in (21, 23):
                try:
                    with socket.create_connection((options.ip, port), timeout=5):
                        raise RuntimeError(f"Unexpected listener on {options.ip}:{port}")
                except ConnectionRefusedError:
                    print(f"TCP {port} refused", flush=True)
                except OSError as error:
                    raise RuntimeError(f"Could not confirm refusal on {options.ip}:{port}: {error}") from error
            run(["scp", *common, str(script), f"{options.ssh}:{remote}/fetch.py"])
            end = time.monotonic() + 60 * options.minutes
            while iteration == 0 or time.monotonic() < end:
                iteration += 1
                batch(f'put "{paths[0]}" {remote}/upload',
                      f'rename {remote}/upload {remote}/sample', f'ls {remote}',
                      f'get {remote}/sample "{paths[1]}"', f'rm {remote}/sample')
                if hashlib.sha256(Path(paths[1]).read_bytes()).hexdigest() != expected_hash:
                    raise ValueError("SFTP round-trip hash mismatch")
                proc = subprocess.Popen([*ssh, f"micropython {remote}/fetch.py && cat /proc/buddyinfo"],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                prefix = []
                def wait_for_https():
                    for line in iter(proc.stdout.readline, b""):
                        prefix.append(line)
                        if line.strip() == b"FJ_HTTPS_OPEN":
                            return
                reader = threading.Thread(target=wait_for_https, daemon=True)
                reader.start()
                try:
                    reader.join(timeout=90)
                    if reader.is_alive() or not prefix or prefix[-1].strip() != b"FJ_HTTPS_OPEN":
                        if proc.poll() is not None:
                            prefix.append(proc.stderr.read())
                        raise RuntimeError("MicroPython did not open HTTPS: " +
                                           b"".join(prefix).decode(errors="replace"))
                    with urllib.request.urlopen(f"http://{options.ip}/", timeout=8) as response:
                        if response.status != 200 or not response.read(32):
                            raise ValueError("missing LAN web page")
                    out, err = proc.communicate(input=b"continue\n", timeout=120)
                    out = b"".join(prefix) + out
                finally:
                    if proc.poll() is None:
                        proc.kill()
                        proc.wait()
                if proc.returncode or b"FJ_HTTPS_OK" not in out or b"Normal" not in out:
                    raise RuntimeError((out + err).decode(errors="replace"))
                uptime = float(next(line.split()[1] for line in out.splitlines()
                                    if line.startswith(b"FJ_UPTIME ")))
                if uptime < previous_uptime:
                    raise RuntimeError("Fruit Jam rebooted during the soak")
                previous_uptime = uptime
                print(f"cycle {iteration}: " + out.decode(errors="replace").strip(), flush=True)
                time.sleep(max(0, min(15, end - time.monotonic())))
        finally:
            failing = sys.exc_info()[0] is not None
            try:
                batch(f"-rm {remote}/upload", f"-rm {remote}/sample", f"-rm {remote}/fetch.py",
                      f"-rm {remote}/scp-default", f"-rm {remote}/scp-classic",
                      f"-rmdir {remote}")
            except (RuntimeError, subprocess.SubprocessError) as error:
                if not failing:
                    raise
                print(f"Cleanup of {remote} also failed: {error}", file=sys.stderr)


if __name__ == "__main__":
    main()
