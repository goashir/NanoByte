"""Run after ./build.ps1 -TestBuild. Uses only loopback and an isolated profile."""
import base64
import hashlib
import collections
import gzip
import http.server
import os
from pathlib import Path
import subprocess
import contextlib
import ssl
import tempfile
import shutil
import threading
import time
import uuid

hits = collections.Counter()
ranges = {}
connections = set()


class Fixture(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def handle(self):
        try:
            super().handle()
        except ConnectionError:
            pass

    def do_GET(self):
        path = self.path
        hits[path] += 1
        if path in ('/target', '/redirect', '/cache'):
            connections.add(self.client_address)
        status = 200
        headers = {}
        data = b'ok'
        if path == '/socket':
            key = self.headers['Sec-WebSocket-Key'] + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11'
            self.send_response(101)
            self.send_header('Upgrade', 'websocket')
            self.send_header('Connection', 'Upgrade')
            self.send_header('Sec-WebSocket-Accept', base64.b64encode(hashlib.sha1(key.encode()).digest()).decode())
            self.end_headers()
            self.close_connection = True
            for opcode in (1, 2):
                first, size = self.rfile.read(2)
                assert first == 128 + opcode and 128 <= size < 254
                mask = self.rfile.read(4)
                payload = bytes(v ^ mask[i % 4] for i, v in enumerate(self.rfile.read(size - 128)))
                self.wfile.write(bytes([opcode, 1]) + payload[:1] + bytes([128, len(payload)-1]) + payload[1:])
            self.wfile.write(bytes([136, 2, 3, 232]))
            return
        if path == '/redirect':
            status = 302
            headers['Location'] = '/target'
        elif path == '/loop':
            status = 302
            headers['Location'] = '/loop'
        elif path in ('/target', '/set'):
            headers['Set-Cookie'] = 'demo=1; Path=/; HttpOnly'
        elif path.startswith('/hard-reload-'):
            headers['Cache-Control'] = 'public, max-age=120'
            if path == '/hard-reload-page' and hits[path] > 1:
                if self.headers.get('Cache-Control') != 'no-cache':
                    status = 400
            data = str(hits[path]).encode()
        elif path == '/cookie':
            data = b'present' if 'demo=1' in self.headers.get('Cookie', '') else b'none'
        elif path == '/gzip':
            headers['Content-Encoding'] = 'gzip'
            data = gzip.compress(b'uncompressed')
        elif path in ('/br', '/zstd'):
            encoding = path[1:]
            assert encoding in self.headers.get('Accept-Encoding', '')
            headers['Content-Encoding'] = encoding
            # Encoded forms of b'uncompressed' avoid optional Python dependencies.
            data = bytes.fromhex('8b0580756e636f6d7072657373656403' if encoding == 'br'
                                 else '28b52ffd200c610000756e636f6d70726573736564')
        elif path == '/':
            # Browser freshness is zero, even though a CDN may reuse it for a day.
            headers['Cache-Control'] = 'max-age=0, public, s-maxage=86400, stale-while-revalidate=604800'
            headers['Last-Modified'] = 'Mon, 28 Dec 2026 17:43:15 GMT'
            if self.headers.get('If-Modified-Since') == headers['Last-Modified'] and hits[path] in (2, 3):
                status, data = 304, b''
            else:
                headers['Vary'] = 'Accept-Encoding'
                headers['Content-Encoding'] = 'gzip'
                data = gzip.compress(str(hits[path]).encode())
        elif path in ('/vary', '/encoding'):
            headers['Cache-Control'] = 'public, max-age=120'
            headers['Vary'] = 'Accept-Encoding'
            data = str(hits[path]).encode()
        elif path == '/scroll':
            data = b'line 1\nline 2\nline 3\n' * 200
        elif path == '/big':
            data = bytes(range(251)) * 8192
        elif path in ('/persist', '/private-only'):
            headers['Cache-Control'] = 'public, max-age=120'
        elif path == '/modified':
            headers['Cache-Control'] = 'public, no-cache'
            headers['Last-Modified'] = 'Wed, 21 Oct 2015 07:28:00 GMT'
            if self.headers.get('If-Modified-Since') == headers['Last-Modified']:
                status, data = 304, b''
            elif hits[path] > 1:
                data = b'wrong'
        elif path == '/promote':
            if hits[path] == 1:
                headers['Cache-Control'] = 'public, no-cache'
                headers['Last-Modified'] = 'Wed, 21 Oct 2015 07:28:00 GMT'
            elif hits[path] == 2 and self.headers.get('If-Modified-Since'):
                status, data = 304, b''
                headers['ETag'] = '"promoted"'
            elif self.headers.get('If-None-Match') == '"promoted"':
                status, data = 304, b''
                headers['Cache-Control'] = 'public, max-age=120'
            else:
                data = b'wrong'
        elif path == '/renew':
            headers['ETag'] = '"fresh"'
            if self.headers.get('If-None-Match') == '"fresh"':
                status = 304
                headers['Cache-Control'] = 'public, max-age=120'
                data = b''
            else:
                headers['Cache-Control'] = 'public, max-age=0'
        elif path == '/conflict':
            headers['Cache-Control'] = 'public, max-age=60'
            data = str(hits[path]).encode()
        elif path.startswith('/lru/'):
            headers['Cache-Control'] = 'public, max-age=120'
            data = str(hits[path]).encode()
        elif path.startswith('/budget/'):
            headers['Cache-Control'] = 'public, max-age=120'
            data = b'Z' * 65536
        elif path in ('/cache', '/nostore'):
            headers['Cache-Control'] = 'public, max-age=120' if path == '/cache' else 'no-store'
            data = str(hits[path]).encode()
        elif path in ('/file', '/changed', '/drop', '/switch'):
            data = b'X' * 262144
            headers['ETag'] = '"one"'
            if self.headers.get('Range'):
                start = int(self.headers['Range'][6:-1])
                ranges[path] = (start, self.headers.get('If-Range'))
                if path != '/changed':
                    status = 206
                    headers['Content-Range'] = f'bytes {start}-262143/262144'
                    data = data[start:]
                else:
                    headers['ETag'] = '"two"'
            elif path == '/changed':
                data = b'Y' * 262144
        elif path.startswith('http://') and path.endswith('/proxy'):
            status = 201
            data = b'proxy'
        self.send_response(status)
        self.send_header('Content-Type', 'text/plain')
        self.send_header('Content-Length', str(len(data)))
        for key, value in headers.items():
            self.send_header(key, value)
        if path == '/conflict':
            self.send_header('Cache-Control', 'no-store')
        if path == '/vary':
            self.send_header('Vary', 'Cookie')
        self.end_headers()
        if path == '/drop' and not self.headers.get('Range'):
            self.close_connection = True
            data = data[:16384]
        try:
            for i in range(0, len(data), 4096):
                self.wfile.write(data[i:i+4096])
                if path in ('/file', '/changed', '/switch', '/drop'):
                    time.sleep(.012)
        except ConnectionError:
            pass


if __name__ == '__main__':
    os.chdir(Path(__file__).resolve().parents[1])
    with contextlib.ExitStack() as stack:
        def serve():
            server = stack.enter_context(http.server.ThreadingHTTPServer(('127.0.0.1', 0), Fixture))
            return server

        openssl = shutil.which('openssl') or 'C:/Program Files/Git/usr/bin/openssl.exe'
        if Path(openssl).is_file():
            tmp = Path(stack.enter_context(tempfile.TemporaryDirectory()))
            subprocess.run([openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-nodes',
                            '-subj', '/CN=localhost', '-days', '1', '-keyout', tmp/'key',
                            '-out', tmp/'cert'], check=True, stderr=subprocess.DEVNULL)
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(tmp/'cert', tmp/'key')
            tls = serve()
            tls.socket = ctx.wrap_socket(tls.socket, server_side=True)
            threading.Thread(target=tls.serve_forever, daemon=True).start()
            stack.callback(tls.shutdown)
            os.environ['NANOBYTE_TLS_PORT'] = str(tls.server_port)
        server = serve()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        stack.callback(server.shutdown)
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
        for backend in ('libcurl', 'WinHTTP'):
            hits.clear()
            ranges.clear()
            connections.clear()
            env = dict(os.environ, BROWSER_TEST_ID=str(uuid.uuid4()))
            env.pop('NANOBYTE_TEST_WINHTTP', None)
            if backend == 'WinHTTP':
                env['NANOBYTE_TEST_WINHTTP'] = '1'
            subprocess.run(['build/test.exe', f'--network={server.server_port}'],
                           env=env, startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW,
                           check=True, timeout=45)
            env['NANOBYTE_CACHE_RESTART'] = '1'
            subprocess.run(['build/test.exe', f'--network={server.server_port}'],
                           env=env, startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW,
                           check=True, timeout=20)
            assert hits['/persist'] == hits['/private-only'] == 1
            assert hits['/modified'] == 2
            assert hits['/promote'] == 3
            assert hits['/'] == 4 and hits['/scroll'] == 1 and hits['/vary'] == 2
            assert hits['/encoding'] == 2
            assert len(connections) < 3, 'Expected connection reuse'
            assert not hits['/offline'] and hits['/cache'] == 1
            assert hits['/renew'] == 2 and hits['/conflict'] == 2
            assert 1 < hits['/loop'] <= 9
            for path in ('/file', '/changed', '/drop', '/switch'):
                start, validator = ranges[path]
                assert 0 < start < 262144 and validator == '"one"'
            print(backend, 'network checks passed', ranges)
