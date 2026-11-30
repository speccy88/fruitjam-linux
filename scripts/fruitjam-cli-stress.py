#!/usr/bin/env python3
"""Run destructive-to-scratch-only CLI regression cases on Hosted Fruit Jam Linux."""
import argparse
from concurrent.futures import ThreadPoolExecutor, TimeoutError as FutureTimeout
import hashlib
import importlib.util
import re
import secrets
import shlex
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path, PurePosixPath


def local(command, *, data=None, timeout=600):
    result = subprocess.run(command, input=data, capture_output=True, timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"{command[0]} exited {result.returncode}: "
                           + (result.stderr + result.stdout)[-1500:].decode(errors="replace"))
    return result.stdout


def serial_console(port):
    spec = importlib.util.spec_from_file_location(
        "fruitjam_cdc", Path(__file__).with_name("cdc-smoke-test.py"))
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    shell = module.CdcShell(port, 115200)
    shell.sync()
    return shell


def make_suite(root, tmp, cycles):
    cases = []

    def case(label, command, expected=0):
        # The command itself runs in the active CLI shell. Preserve its status.
        cases.append(f"{command}\nr=$?\necho FJ_CASE {label} {expected} $r")

    case("cwd", f"cd {root} || exit 1")
    case("bounded-tmp", "grep -q ' /tmp tmpfs .*budget_pages=32' /proc/mounts")
    # Never fill an unknown, potentially unbounded RAM filesystem.
    case("tmp-full", f"if grep -q ' /tmp tmpfs .*budget_pages=32' /proc/mounts; then "
         f"dd if=/dev/zero of={tmp}/full bs=4096 count=128; else false; fi", 1)
    case("tmp-reclaim", f"rm -f {tmp}/full && printf ok > {tmp}/ok && rm {tmp}/ok")
    case("limit-builtin", "ulimit -n")
    case("temp-usage", "df -k /tmp /dev/shm /run")
    case("adc", "fruitjam-adc read temp --samples 3")
    case("bad-adc-channel", "fruitjam-adc read 99", 1)
    case("bad-adc-option", "fruitjam-adc read temp --unknown", 1)
    case("file-copy", "cp sample copy")
    case("byte-count", "wc -c < copy")
    case("copy-exact-size", 'test "$(wc -c < copy)" -eq 9437184')
    case("missing-source", "cp nonexistent nowhere", 1)
    case("missing-dir", "du -s nonexistent", 1)
    case("bad-rm", "rm -Z", 1)
    case("no-match", "grep -q nonexistent tiny", 1)
    case("arg-error", "dd if=/dev/null bs=bad", 1)
    case("bad-script", "micropython -c 'if'", 1)
    case("readonly", "touch /etc/fj-cli-readonly-test", 1)
    case("directory", "kilo .", 1)
    case("large-editor", "kilo sample", 1)
    case("many-rows", "kilo rows", 1)
    case("long-line", "kilo longline", 1)
    case("binary-editor", "kilo binary", 1)
    case("pipeline", "cat tiny | tr a-z A-Z | grep -q FRUIT")
    case("text", "sed 's/fruit/jam/' tiny | grep -q jam")
    case("slice", "cut -d: -f2 tiny | grep -q board")
    case("tee", "cat tiny | tee mirrored | wc -l")
    case("args", "xargs echo < tiny")
    case("head", "head -n 1 sample | grep -qx fruit0000000000")
    case("tail", "tail -n 1 sample | grep -qx fruit0000589823")
    case("rename", "mv mirrored 'file with spaces' && cat 'file with spaces'")
    case("remove", "rm -- 'file with spaces'")
    deep = "/".join(["tree"] + ["d"] * 32)
    case("mkdir-deep", f"mkdir -p {deep} && cp tiny {deep}/leaf")
    case("walk-deep", f"du -a tree | grep -q '{deep}/leaf'")
    case("unlink-deep", "rm -r tree && test ! -e tree")
    case("no-follow", f"mkdir {tmp}/links && ln -s {root}/tiny {tmp}/links/link && "
         f"rm -r {tmp}/links && test -f tiny")
    case("heap-error", "micropython heap.py")
    case("berry", """berry -e 'print(6*7)'""")
    case("loopback", "wget -O /dev/null http://127.0.0.1/playground")
    case("helpers", "fruitjam-mem json && fruitjam-uptime && fruitjam-ps && fruitjam-services status")
    case("basename", 'test "$(basename /mnt/sd/example)" = example')
    case("dirname", 'test "$(dirname /mnt/sd/example)" = /mnt/sd')
    case("environment", "env FJ_SAMPLE=ok printenv FJ_SAMPLE | grep -q ok")
    case("working-dir", f'test "$(pwd)" = {root}')
    case("fixed-grep", "fgrep -q fruit tiny && egrep -q 'fru.t' tiny")
    case("bad-regex", "grep '[' tiny", 2)
    case("no-clobber", "rm .", 1)
    case("flags", "chmod 600 tiny && touch tiny && sync")
    case("system", "date && hostname && uname -a && uptime && free")
    case("interfaces", "ifconfig wlan0 && netstat -an")
    case("process-list", "ps && pgrep hush")
    case("process-lifecycle", 'sleep 30 & child=$!; kill -0 "$child" && kill "$child" && '
         'sleep 1 && ! kill -0 "$child" 2>/dev/null && { wait "$child"; test "$?" -eq 143; }')
    case("background-exit-status", 'false & child=$!; sleep 1; wait "$child"; test "$?" -eq 1')
    case("shell-status", "false || true")
    case("quoted-args", """printf '%s\\n' 'two words' | grep -q '^two words$'""")
    case("huge-buffer", "dd if=/dev/zero of=/dev/null bs=16777216 count=1", 1)
    for i in range(cycles):
        case(f"turnover-{i}", "micropython -c 'print(6*7)' && berry -e 'print(42)' && "
             "ls /bin > /dev/null && cat /proc/buddyinfo")
    case("keep-copy-for-hash", "mv copy checked")
    return "\n".join(["cat /proc/uptime", *cases, "cat /proc/uptime", "echo FJ_END", ""])


def verify(output, suite):
    results = re.findall(r"^FJ_CASE ([\w-]+) (\d+) (\d+)$", output, re.M)
    failures = [(label, expected, got) for label, expected, got in results if expected != got]
    expected_labels = re.findall(r"^echo FJ_CASE ([\w-]+)", suite, re.M)
    if failures or [r[0] for r in results] != expected_labels or "FJ_END" not in output.splitlines():
        raise RuntimeError(f"CLI failures {failures}, completed {len(results)}/{len(expected_labels)}")
    for marker in ("No space left on device", "FJ_HEAP_RECOVERED", "kilo: document limit",
                   "kilo: binary input", "kilo: regular text files only"):
        if marker not in output:
            raise RuntimeError("Missing diagnostic " + marker)
    return len(results)


def kernel_failures(log):
    diagnostic = re.compile(r"out of memory: killed process|oom-kill:|invoked oom-killer|"
                            r"kernel panic|Oops:|BUG:|unhandled signal|illegal instruction", re.I)
    # dmesg on the Hosted kernel timestamps each record. Keep the whole line
    # so a second occurrence of the same fault still counts as a new failure.
    return {line for line in log.splitlines() if diagnostic.search(line)}


def full_disk_editor(ssh, cdc, tmp, kilo="kilo"):
    filename = tmp + "/edit"
    cdc(f"printf 'A\\toriginal\\n' > {filename} && touch {tmp}/slot")
    cdc("grep -q ' /tmp tmpfs .*budget_pages=32' /proc/mounts")
    filled = cdc(f"if dd if=/dev/zero of={tmp}/fill bs=4096 count=64; then false; "
                 f"else rm {tmp}/slot; fi")
    if "No space left on device" not in filled:
        raise RuntimeError("Could not fill /tmp to its configured page budget")
    child = subprocess.Popen([*ssh[:-1], "-tt", ssh[-1], shlex.join([kilo, filename])],
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    screen = bytearray()

    def read():
        for chunk in iter(lambda: child.stdout.read1(1024), b""):
            screen.extend(chunk)

    reader = threading.Thread(target=read, daemon=True)
    reader.start()

    def expect(marker, start=0, reject=None):
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline and child.poll() is None:
            if screen.find(marker, start) >= 0:
                return
            if reject and screen.find(reject, start) >= 0:
                saved = cdc(f"cat {filename}")
                raise RuntimeError(f"Kilo reported saving to full tmpfs. File now contains {saved!r}")
            time.sleep(.05)
        raise RuntimeError(f"Missing Kilo message {marker!r}: {screen[-400:]!r}")

    def send(keys):
        child.stdin.write(keys)
        child.stdin.flush()

    try:
        expect(b"Ctrl-S = save")
        capacity = cdc(f"df -k {tmp}")
        if not re.search(r"^tmpfs\s+128\s+124\s+4\s", capacity, re.M):
            raise RuntimeError("Expected exactly one page for Kilo to create its staging inode")
        send(b"\x06original\redited-\x13")
        expect(b"No space left on device", reject=b"bytes written on disk")
        if cdc(f"cat {filename}") != "A\toriginal":
            raise RuntimeError("Failed save changed the original file")
        files = cdc(f"ls -1a {tmp}").splitlines()
        if "edit" not in files or any(name.startswith("edit.") for name in files):
            raise RuntimeError("Failed save left a staging file")
        cdc(f"rm {tmp}/fill")
        start = len(screen)
        send(b"\x13")
        expect(b"bytes written on disk", start)
        send(b"\x11")
        if child.wait(timeout=15) or cdc(f"cat {filename}") != "A\tedited-original":
            raise RuntimeError("Kilo did not save the edit at the tabbed search match")
        print("Kilo preserved the original on ENOSPC and saved the edit at the search match", flush=True)
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
        reader.join(timeout=2)
        child.stdin.close()
        child.stdout.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ssh", default="fruitjam")
    parser.add_argument("--cdc", required=True)
    parser.add_argument("--cycles", type=int, default=5)
    parser.add_argument("--ramfs-probe", type=Path,
                        help="cross-built scripts/fruitjam-ramfs-test.c binary")
    parser.add_argument("--bin-dir", type=PurePosixPath,
                        help="on-board directory with candidate hush and kilo binaries")
    opts = parser.parse_args()
    if opts.bin_dir and not opts.bin_dir.is_absolute():
        parser.error("--bin-dir requires an absolute path on the board")
    common = ["-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=yes", "-o", "ConnectTimeout=10"]
    ssh = ["ssh", *common, opts.ssh]
    tag = "fj-cli-" + secrets.token_hex(6)
    root, tmp = "/mnt/sd/" + tag, "/tmp/" + tag
    suite = make_suite(root, tmp, opts.cycles)
    hush, kilo = "/usr/bin/hush", "kilo"
    if opts.bin_dir:
        hush = str(opts.bin_dir / "hush")
        kilo = str(opts.bin_dir / "kilo")
        suite = f'export PATH={shlex.quote(str(opts.bin_dir))}:"$PATH"\n' + suite
    with tempfile.TemporaryDirectory() as work:
        base = Path(work)
        sample = base / "sample"
        with sample.open("wb") as fixture:
            for row in range(9 * 65536):
                fixture.write(f"fruit{row:010d}\n".encode("ascii"))
        (base / "suite").write_bytes(suite.encode())
        (base / "tiny").write_bytes(b"fruit:board\n")
        (base / "rows").write_bytes(b"x\n" * 385)
        (base / "longline").write_bytes(b"x" * 1025)
        (base / "binary").write_bytes(b"a\0b")
        (base / "heap.py").write_bytes(b"try:\n bytearray(2**20)\nexcept MemoryError:\n"
                                       b" print('FJ_HEAP_RECOVERED',len(bytearray(32)))\n"
                                       b"else:\n raise AssertionError\n")
        shell = serial_console(opts.cdc)

        def cdc(command, timeout=20):
            r = shell.run(command, timeout)
            if r.timed_out or r.rc:
                raise RuntimeError(f"CDC command failed: {command}: {r.output[-1200:]}")
            return r.output

        def batch(command):
            return local(["sftp", *common, "-q", "-b", "-", opts.ssh], data=command.encode())

        def monitored(function, *args):
            with ThreadPoolExecutor(max_workers=1) as pool:
                job = pool.submit(function, *args)
                while True:
                    try:
                        return job.result(timeout=45)
                    except FutureTimeout:
                        if job.done():
                            return job.result()
                        print("USB CDC during LAN work:", cdc("fruitjam-mem json"), flush=True)

        created = []
        try:
            boot = cdc("cat /proc/sys/kernel/random/boot_id")
            oom = cdc("grep '^oom_kill ' /proc/vmstat")
            if not re.fullmatch(r"[0-9a-f-]{36}", boot) or not re.fullmatch(r"oom_kill \d+", oom):
                raise RuntimeError("Could not read Linux boot ID and OOM-kill counter")
            previous_failures = kernel_failures(cdc("dmesg", 35))
            print(f"Board boot ID {boot}, {oom}", flush=True)
            for directory in (root, tmp):
                cdc(f"mkdir {directory}")
                created.append(directory)
            cdc("cat /proc/mounts")  # Confirm USB CDC works independently of ssh.
            if opts.ramfs_probe:
                probe = tmp + "/ramtest"
                batch(f'put "{opts.ramfs_probe.resolve().as_posix()}" {probe}\nchmod 700 {probe}\n')
                for mount in ("/dev/shm", "/run", "/tmp"):
                    stage = mount + "/" + tag + "-probe"
                    cdc(f"mkdir {stage}")
                    try:
                        print(mount, cdc(f"{probe} {stage}"), flush=True)
                    finally:
                        cdc(f"rm -r {stage}")
                cdc(f"rm {probe}")
            full_disk_editor(ssh, cdc, tmp, kilo)
            cdc(f"rm {tmp}/edit")
            names = ("tiny", "sample", "suite", "longline", "rows", "binary", "heap.py")
            print("Uploading 9 MiB and fixtures to", root, flush=True)
            monitored(batch, "".join(f'put "{(base / n).as_posix()}" {root}/{n}\n' for n in names))
            for transport in ("SSH", "USB CDC"):
                command = shlex.join([hush, root + "/suite"])
                print("Running CLI cases over", transport, flush=True)
                output = (monitored(local, [*ssh, command + " 2>&1"]).decode(errors="replace")
                          if transport == "SSH" else cdc(command, 600))
                output = output.replace("\r", "")
                print(output, flush=True)
                count = verify(output, suite)
                copy = base / "received"
                monitored(batch, f'get {root}/checked "{copy.as_posix()}"\nrm {root}/checked\n')
                if hashlib.sha256(copy.read_bytes()).digest() != hashlib.sha256(sample.read_bytes()).digest():
                    raise RuntimeError(transport + " large-file digest mismatch")
                if cdc("cat /proc/sys/kernel/random/boot_id") != boot:
                    raise RuntimeError("Board rebooted during the run")
                if cdc("grep '^oom_kill ' /proc/vmstat") != oom:
                    raise RuntimeError("Kernel OOM kill count increased")
                new_failures = kernel_failures(cdc("dmesg", 35)) - previous_failures
                if new_failures:
                    raise RuntimeError("New kernel diagnostic during " + transport + ":\n"
                                       + "\n".join(sorted(new_failures)))
                print(f"{transport}: {count} checks passed, 9 MiB copy SHA-256 verified", flush=True)
        finally:
            failed = sys.exc_info()[0] is not None
            try:
                if created:
                    cdc("rm -rf " + " ".join(created), 40)
            except Exception as cleanup:
                if not failed:
                    raise
                print(f"Could not clean up scratch directories: {cleanup}", file=sys.stderr)
            finally:
                shell.close()


if __name__ == "__main__":
    main()
