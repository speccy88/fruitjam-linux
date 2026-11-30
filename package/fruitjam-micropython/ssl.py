"""Small Python SSL facade for MicroPython's native mbedTLS context."""
import tls
from tls import CERT_NONE, CERT_OPTIONAL, CERT_REQUIRED, PROTOCOL_TLS_CLIENT, PROTOCOL_TLS_SERVER


class SSLContext:
    def __init__(self, protocol):
        self._context = tls.SSLContext(protocol)
        if protocol == PROTOCOL_TLS_CLIENT:
            self._context.verify_mode = CERT_REQUIRED

    @property
    def verify_mode(self):
        return self._context.verify_mode

    @verify_mode.setter
    def verify_mode(self, value):
        self._context.verify_mode = value

    def load_verify_locations(self, cafile=None, cadata=None):
        if cafile is not None:
            if cadata is not None:
                raise ValueError("use cafile or cadata")
            with open(cafile, "rb") as f:
                cadata = f.read(16385)
            if len(cadata) > 16384:
                raise ValueError("custom CA exceeds 16 KiB")
        self._context.load_verify_locations(cadata)

    def wrap_socket(self, sock, **kwargs):
        return self._context.wrap_socket(sock, **kwargs)


def create_default_context():
    return SSLContext(PROTOCOL_TLS_CLIENT)
