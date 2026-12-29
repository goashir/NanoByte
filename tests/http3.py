"""Local UDP-only HTTP/3, certificate rejection, and TCP fallback checks."""
import asyncio
import datetime
import http.server
import ipaddress
import os
from pathlib import Path
import socket
import ssl
import subprocess
import tempfile
import threading
import uuid

from aioquic.asyncio import QuicConnectionProtocol, serve
from aioquic.h3.connection import H3_ALPN, H3Connection
from aioquic.h3.events import HeadersReceived
from aioquic.quic.configuration import QuicConfiguration
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

HOST = '127.0.0.1'
PAYLOAD = bytes(range(251)) * 1024
requests = []


def certificate(tmp):
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(x509.NameOID.COMMON_NAME, 'NanoByte loopback test')])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name)
            .public_key(key.public_key()).serial_number(x509.random_serial_number())
            .not_valid_before(now - datetime.timedelta(minutes=1))
            .not_valid_after(now + datetime.timedelta(hours=1))
            .add_extension(x509.SubjectAlternativeName([x509.IPAddress(ipaddress.ip_address(HOST))]), False)
            .sign(key, hashes.SHA256()))
    pem = serialization.Encoding.PEM
    (tmp/'cert.pem').write_bytes(cert.public_bytes(pem))
    (tmp/'key.pem').write_bytes(key.private_bytes(
        pem, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))


class Endpoint(QuicConnectionProtocol):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.http = H3Connection(self._quic)

    def quic_event_received(self, event):
        for message in self.http.handle_event(event):
            if not isinstance(message, HeadersReceived):
                continue
            fields = dict(message.headers)
            path = fields[b':path']
            requests.append(path)
            body = b'over quic'
            headers = [(b':status', b'200'), (b'content-type', b'text/plain')]
            if path == b'/range' and fields.get(b'range') == b'bytes=1234-' and fields.get(b'accept-encoding') == b'identity':
                body = PAYLOAD[1234:]
                headers = [(b':status', b'206'), (b'content-range', b'bytes 1234-257023/257024')]
            headers.append((b'content-length', str(len(body)).encode()))
            self.http.send_headers(message.stream_id, headers)
            self.http.send_data(message.stream_id, body, end_stream=True)
            self.transmit()


class TcpOnly(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def do_GET(self):
        self.send_response(204 if self.path == '/tcp' else 404)
        self.end_headers()


class DenyProxy(http.server.BaseHTTPRequestHandler):
    def do_CONNECT(self):
        requests.append(b'CONNECT')
        self.send_error(403)


async def run():
    os.chdir(Path(__file__).resolve().parents[1])
    with (tempfile.TemporaryDirectory() as tmp,
          http.server.ThreadingHTTPServer((HOST, 0), TcpOnly) as tcp,
          http.server.ThreadingHTTPServer((HOST, 0), DenyProxy) as proxy,
          socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as silent):
        # Simulate a network silently dropping QUIC packets at the TCP origin.
        silent.bind((HOST, tcp.server_port))
        tmp = Path(tmp)
        certificate(tmp)
        cert, key = tmp/'cert.pem', tmp/'key.pem'
        config = QuicConfiguration(is_client=False, alpn_protocols=H3_ALPN)
        config.load_cert_chain(cert, key)
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.load_cert_chain(cert, key)
        tcp.socket = tls.wrap_socket(tcp.socket, server_side=True)
        threading.Thread(target=tcp.serve_forever, daemon=True).start()
        threading.Thread(target=proxy.serve_forever, daemon=True).start()
        quic = await serve(HOST, 0, configuration=config, create_protocol=Endpoint)
        try:
            port = quic._transport.get_extra_info('sockname')[1]
            for trusted in (False, True):
                env = dict(os.environ, BROWSER_TEST_ID=str(uuid.uuid4()),
                           NANOBYTE_TCP_PORT=str(tcp.server_port), NANOBYTE_PROXY_PORT=str(proxy.server_port))
                env.pop('NANOBYTE_TEST_CA', None)
                if trusted:
                    env['NANOBYTE_TEST_CA'] = str(cert)
                startup = subprocess.STARTUPINFO()
                startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
                startup.wShowWindow = subprocess.SW_HIDE
                await asyncio.to_thread(subprocess.run, ['build/test.exe', f'--http3={port}'],
                                        env=env, startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW,
                                        timeout=30, check=True)
            assert requests == [b'/preview', b'/range', b'CONNECT'], requests
            print('HTTP/3 over QUIC, range bytes, untrusted certificate, TCP fallback and proxy checks passed')
        finally:
            quic.close()
            tcp.shutdown()
            proxy.shutdown()


if __name__ == '__main__':
    asyncio.run(run())
