"""Exercise a Linux MicroPython executable (optionally under qemu-user).

Run on a Linux build host with OpenSSL 3.5, passing the interpreter command
as arguments. The fixture listens only on loopback and makes no external calls.
"""
import contextlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import threading

PKG = Path(__file__).resolve().parents[1]
PAYLOAD = bytes(range(256)) * 1024


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(302 if self.path == "/downgrade" else 200)
        if self.path == "/downgrade":
            self.send_header("Location", "http://localhost/")
            self.end_headers()
            return
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        for start in range(0, len(PAYLOAD), 500):
            chunk = PAYLOAD[start:start + 500]
            self.wfile.write(("%x\r\n" % len(chunk)).encode() + chunk + b"\r\n")
        self.wfile.write(b"0\r\n\r\n")

    def log_message(self, *_):
        pass


@contextlib.contextmanager
def serve(cert, key):
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as httpd:
        httpd.socket = context.wrap_socket(httpd.socket, server_side=True)
        t = threading.Thread(target=httpd.serve_forever, daemon=True)
        t.start()
        try:
            yield httpd.server_port
        finally:
            httpd.shutdown()
            t.join()


def main(command, work):
    def openssl(*args):
        subprocess.run(["openssl", *args], check=True, cwd=work,
                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)

    def mp(script, expect_success):
        result = subprocess.run(command + ["-c", script], capture_output=True,
                                cwd=work, env=dict(os.environ, MICROPYPATH=str(PKG)), timeout=30)
        if expect_success != (result.returncode == 0):
            raise AssertionError((result.returncode, result.stdout, result.stderr))
        return result.stdout + result.stderr

    def expect_rejection(script, message):
        error = mp(script, False)
        if message not in error:
            raise AssertionError(error)

    openssl("req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256",
            "-nodes", "-subj", "/CN=FruitJam Test CA", "-keyout", "ca.key", "-out", "ca.pem")
    openssl("x509", "-in", "ca.pem", "-outform", "DER", "-out", "ca.der")
    openssl("req", "-new", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256",
            "-nodes", "-subj", "/CN=localhost", "-keyout", "server.key", "-out", "server.csr")
    (work / "ext").write_text("subjectAltName=DNS:localhost\nbasicConstraints=CA:FALSE\n")
    prefix = 'import ssl,requests; c=ssl.create_default_context(); c.load_verify_locations("ca.der"); '
    for name, dates in (
        ("valid", []),
        ("expired", ["-not_before", "20200101000000Z", "-not_after", "20210101000000Z"]),
        ("future", ["-not_before", "20500101000000Z", "-not_after", "20510101000000Z"]),
    ):
        cert = work / (name + ".pem")
        openssl("x509", "-req", "-in", "server.csr", "-CA", "ca.pem", "-CAkey", "ca.key",
                "-set_serial", "42", "-extfile", "ext", "-out", str(cert), *dates)
        with serve(cert, work / "server.key") as port:
            url = "https://localhost:%d/" % port
            request = 'requests.get("%s", context=c)' % url
            if name == "valid":
                mp(prefix + "r=" + request + '; f=open("out.bin","wb")\n'
                   "for block in r.iter_content(): f.write(block)\nf.close(); r.close()", True)
                assert (work / "out.bin").read_bytes() == PAYLOAD
                expect_rejection('import requests; requests.get("%s")' % url, b"trusted CA")
                expect_rejection(prefix + request.replace("localhost", "127.0.0.1"), b"does not match")
                expect_rejection(prefix + request.replace('/"', '/downgrade"'), b"downgrade")
            else:
                expect_rejection(prefix + request, b"expired" if name == "expired" else b"future")
    print("PASS streaming, unknown CA, wrong name, expired/future validity, downgrade")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        main(sys.argv[1:], Path(directory))
