"""Exercise the production static CLI via HTTPS using two real SQLite stores."""
import base64
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import os
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
from threading import Thread

binary = Path(sys.argv[1]).resolve()


class Server(BaseHTTPRequestHandler):
    def authorized(self):
        if self.path != '/config.json' or self.headers.get('Authorization') != 'Basic ' + base64.b64encode(b'demo:fixture').decode():
            self.send_error(401)
            return False
        return True

    def do_GET(self):
        if not self.authorized():
            return
        if self.server.redirect:
            self.send_response(307)
            self.send_header('Content-Length', '0')
            self.send_header('Location', '/redirected')
            self.end_headers()
            return
        if self.server.file is None:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Length", str(len(self.server.file)))
        if self.server.etag:
            self.send_header('ETag', self.server.etag)
        self.end_headers()
        self.wfile.write(self.server.file)

    def do_PUT(self):
        data = self.rfile.read(int(self.headers["Content-Length"]))
        if not self.authorized():
            return
        if self.server.race or (self.headers.get('If-None-Match') != '*' if self.server.file is None
                                else self.headers.get('If-Match') != self.server.etag):
            self.send_error(412)
            return
        assert json.loads(data)['format'] == 'my-grok-encrypted'
        assert b'Laptop' not in data and b'fixture' not in data
        self.server.file = data
        self.server.writes += 1
        self.server.etag = f'"rev-{self.server.writes}"'
        self.send_response(201)
        self.send_header("Content-Length", "0")
        self.end_headers()


with tempfile.TemporaryDirectory() as tmp, HTTPServer(('127.0.0.1', 0), Server) as server:
    root = Path(tmp)
    cert, key = root / 'cert.pem', root / 'key.pem'
    subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1',
                    '-subj', '/CN=localhost', '-addext', 'subjectAltName=IP:127.0.0.1',
                    '-keyout', key, '-out', cert], check=True, stderr=subprocess.DEVNULL)
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(cert, key)
    server.socket = tls.wrap_socket(server.socket, server_side=True)
    server.file, server.etag, server.writes = None, None, 0
    server.redirect = server.race = False
    Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, MYGROK_DAV_URL=f'https://127.0.0.1:{server.server_port}/config.json',
               MYGROK_DAV_USER='demo', MYGROK_DAV_PASSWORD='fixture', MYGROK_SYNC_PASSWORD='sync-passphrase')

    def call(device, *args, fail=False, stdin=None, **options):
        result = subprocess.run([binary, '--db', root / device, *args], text=True, capture_output=True,
                                env=dict(env, **options), input=stdin, timeout=30)
        assert (result.returncode != 0) == fail, (device, args, result.stderr)
        assert 'fixture' not in result.stderr and 'sync-passphrase' not in result.stderr
        return result.stderr if fail else result.stdout

    def names(device):
        return {row['name'] for row in json.loads(call(device, 'accounts'))}

    call('a', 'dav', 'check', fail=True)
    env['CURL_CA_BUNDLE'] = str(cert)
    call('a', 'dav', 'check')
    call('a', 'dav', 'check', fail=True, MYGROK_DAV_PASSWORD='wrong')
    owner = json.loads(call('a', 'web', 'Laptop'))['owner']
    call('a', 'record', 'Private', 'Content')
    call('a', 'dav', 'sync')
    assert server.writes == 1
    call('b', 'dav', 'pull', fail=True, MYGROK_SYNC_PASSWORD='incorrect-password')
    assert not names('b')
    call('b', 'dav', 'pull')
    assert names('b') == {'Laptop'} and not json.loads(call('b', 'history'))
    call('b', 'dav', 'sync')
    assert server.writes == 1
    call('a', '--owner', owner, 'web', 'Desktop')
    call('a', 'dav', 'sync')
    call('b', 'local', 'CPU', 'local')
    server.race = True
    assert '变化' in call('b', 'dav', 'sync', fail=True)
    assert names('b') == {'Laptop', 'CPU'}
    server.race = False
    call('b', 'dav', 'sync')
    assert names('b') == {'Desktop', 'CPU'}
    call('a', 'dav', 'sync')
    assert names('a') == names('b')
    call('a', '--owner', owner, 'web', 'A')
    call('b', '--owner', owner, 'web', 'B')
    call('a', 'dav', 'sync')
    assert '两端' in call('b', 'dav', 'sync', fail=True)
    call('b', 'dav', 'both')
    assert len(names('b')) == 3
    call('a', 'dav', 'pull')
    assert names('a') == names('b') and len(json.loads(call('a', 'history'))) == 1
    server.redirect = True
    call('a', 'dav', 'check', fail=True)
    server.redirect = False
    server.etag = 'W/"unchanged"'
    call('a', 'web', 'Weak validator')
    assert 'ETag' in call('a', 'dav', 'push', fail=True)
    server.etag = None
    call('a', 'web', 'Extra')
    assert 'ETag' in call('a', 'dav', 'push', fail=True)
    server.etag = '"strong"'
    call('a', 'dav', 'push')
    call('b', 'dav', 'sync')
    assert names('a') == names('b')
    config = root / 'config.json'
    call('a', 'config', config)
    call('b', 'import', config)
    call('b', 'import', config)
    assert names('a') == names('b')
    env['MYGROK_VAULT_PASSWORD'] = 'temporary-local-master'
    settings = dict(op='dav', action='check', url=env['MYGROK_DAV_URL'], user='demo',
                    auth='fixture', password=env['MYGROK_SYNC_PASSWORD'], remember=True)
    saved = json.loads(call('b', 'exec', stdin=json.dumps(settings)))
    assert saved['dav'] == {'url': settings['url'], 'user': 'demo'}
    assert 'fixture' not in json.dumps(saved) and 'sync-passphrase' not in json.dumps(saved)
    assert b'sync-passphrase' not in (root / 'b').read_bytes()
    settings.update(auth='', password='', reuse=True)
    call('b', 'exec', stdin=json.dumps(settings))
    call('b', 'exec', stdin=json.dumps(dict(settings, user='other')), fail=True)
    call('b', 'exec', stdin=json.dumps(dict(settings, action='forget')))
    call('b', 'exec', stdin=json.dumps(settings), fail=True)
    server.shutdown()
    print('WebDAV HTTPS: trust, auth, encrypted merge, conflicts, CAS rollback and idempotent import passed')
