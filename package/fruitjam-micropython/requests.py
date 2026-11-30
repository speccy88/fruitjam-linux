"""Bounded HTTP/1.1 GET client for Linux MicroPython. Responses support streaming."""
import json
import socket
import ssl
import time


def _line(stream):
    line = stream.readline(1025)
    if len(line) > 1024 or not line.endswith(b"\r\n"):
        raise ValueError("truncated or oversized HTTP line")
    return line[:-2]


def _parts(url):
    if len(url) > 2048 or any(ord(c) <= 32 or ord(c) >= 127 for c in url):
        raise ValueError("invalid URL")
    scheme, rest = url.split("://", 1)
    if scheme not in ("http", "https"):
        raise ValueError("unsupported URL scheme")
    rest = rest.split("#", 1)[0]
    cut = len(rest)
    for separator in "/?":
        pos = rest.find(separator)
        if pos >= 0:
            cut = min(cut, pos)
    authority, path = rest[:cut], rest[cut:]
    if not authority or "@" in authority or len(authority) > 260:
        raise ValueError("invalid hostname")
    if not path.startswith("/"):
        path = "/" + path
    parts = authority.split(":")
    if len(parts) > 2 or not parts[0]:
        raise ValueError("IPv4 or DNS hostname required")
    port = int(parts[1]) if len(parts) == 2 else (443 if scheme == "https" else 80)
    if not 0 < port <= 65535:
        raise ValueError("invalid port")
    return scheme, authority, parts[0], port, path


class Response:
    def __init__(self, stream, status, length, chunked):
        self._stream = stream
        self.status_code = status
        self._remaining = length
        self._chunked = chunked
        self._chunk = 0
        self._done = length == 0 and not chunked

    def __enter__(self):
        return self

    def __exit__(self, *unused):
        self.close()

    def close(self):
        if self._stream is not None:
            self._stream.close()
            self._stream = None

    def iter_content(self, chunk_size=1024):
        if not 1 <= chunk_size <= 8192:
            raise ValueError("chunk size must be 1..8192")
        while not self._done:
            count = chunk_size
            if self._chunked:
                if not self._chunk:
                    value = _line(self._stream).split(b";", 1)[0]
                    if not value or len(value) > 8 or any(c not in b"0123456789abcdefABCDEF" for c in value):
                        raise ValueError("invalid chunk size")
                    self._chunk = int(value, 16)
                    if self._chunk == 0:
                        for _ in range(32):
                            if not _line(self._stream):
                                break
                        else:
                            raise ValueError("too many trailers")
                        self._done = True
                        return
                count = min(count, self._chunk)
            elif self._remaining is not None:
                count = min(count, self._remaining)
            data = self._stream.read(count)
            if not data:
                if self._chunked or self._remaining:
                    raise ValueError("truncated HTTP body")
                self._done = True
                return
            if self._chunked:
                self._chunk -= len(data)
                if self._chunk == 0 and _line(self._stream):
                    raise ValueError("invalid chunk terminator")
            elif self._remaining is not None:
                self._remaining -= len(data)
                self._done = self._remaining == 0
            yield data

    @property
    def content(self):
        data = bytearray()
        for chunk in self.iter_content():
            if len(data) + len(chunk) > 8192:
                raise ValueError("response exceeds 8 KiB; use iter_content()")
            data.extend(chunk)
        return bytes(data)

    def json(self):
        return json.loads(self.content)


def _request(url, timeout, context):
    scheme, authority, host, port, path = _parts(url)
    address = socket.getaddrinfo(host, port, socket.AF_INET, socket.SOCK_STREAM)[0][-1]
    stream = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        stream.settimeout(timeout)
        stream.connect(address)
        if scheme == "https":
            if time.time() < 1735689600:
                raise ValueError("set the Fruit Jam clock before HTTPS")
            ctx = context if context is not None else ssl.create_default_context()
            if ctx.verify_mode != ssl.CERT_REQUIRED:
                raise ValueError("verified TLS context required")
            stream = ctx.wrap_socket(stream, server_hostname=host)
        request = ("GET " + path + " HTTP/1.1\r\nHost: " + authority +
                   "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n").encode()
        while request:
            written = stream.write(request)
            if not written:
                raise OSError("socket write failed")
            request = request[written:]
        status_line = _line(stream).split(b" ", 2)
        if len(status_line) < 2 or not status_line[0].startswith(b"HTTP/1."):
            raise ValueError("bad HTTP response")
        status = int(status_line[1])
        length, chunked, location = None, False, None
        for _ in range(64):
            line = _line(stream)
            if not line:
                break
            name, value = line.split(b":", 1)
            name, value = name.lower(), value.strip()
            if name == b"content-length":
                parsed = int(value)
                if parsed < 0 or (length is not None and length != parsed):
                    raise ValueError("invalid content length")
                length = parsed
            elif name == b"transfer-encoding":
                if value.lower() != b"chunked":
                    raise ValueError("unsupported transfer encoding")
                chunked = True
            elif name == b"location":
                location = value.decode()
        else:
            raise ValueError("too many HTTP headers")
        return Response(stream, status, length, chunked), location
    except:
        stream.close()
        raise


def get(url, stream=False, timeout=15, context=None):
    for _ in range(5):
        response, location = _request(url, timeout, context)
        if response.status_code not in (301, 302, 303, 307, 308) or location is None:
            return response
        response.close()
        scheme, authority, host, port, path = _parts(url)
        if location.startswith("//"):
            location = scheme + ":" + location
        elif "://" not in location:
            if location.startswith("?"):
                location = path.split("?", 1)[0] + location
            elif not location.startswith("/"):
                location = path.split("?", 1)[0].rsplit("/", 1)[0] + "/" + location
            location = scheme + "://" + authority + location
        if scheme == "https" and not location.startswith("https://"):
            raise ValueError("refusing HTTPS downgrade")
        url = location
    raise ValueError("too many redirects")
