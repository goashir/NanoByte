"""Run after ./build.ps1 -TestBuild. Uses only loopback and an isolated profile."""
import collections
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
        if path == '/redirect':
            status = 302
            headers['Location'] = '/target'
        elif path == '/target':
            headers['Set-Cookie'] = 'demo=1; Path=/; HttpOnly'
        elif path == '/cookie':
            data = b'present' if 'demo=1' in self.headers.get('Cookie', '') else b'none'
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
        elif path in ('/file', '/changed'):
            data = b'X' * 262144
            headers['ETag'] = '"one"'
            if self.headers.get('Range'):
                start = int(self.headers['Range'][6:-1])
                ranges[path] = (start, self.headers.get('If-Range'))
                if path == '/file':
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
        self.end_headers()
        try:
            for i in range(0, len(data), 4096):
                self.wfile.write(data[i:i+4096])
                if path in ('/file', '/changed'):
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
        subprocess.run(['build/test.exe', f'--network={server.server_port}'],
                       env=dict(os.environ, BROWSER_TEST_ID=str(uuid.uuid4())),
                       startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW, check=True, timeout=45)
        assert len(connections) < 3, 'Expected connection reuse'
        assert not hits['/offline'] and hits['/cache'] == 1
        assert hits['/renew'] == 2 and hits['/conflict'] == 2
        for path in ('/file', '/changed'):
            start, validator = ranges[path]
            assert 0 < start < 262144 and validator == '"one"'
        print('Network checks passed', ranges)
