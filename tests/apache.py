"""Run the packaged client against Apache mod_dav, over a disposable loopback TLS endpoint."""
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    web = root / 'web'
    web.mkdir()
    cert = root / 'cert.pem'
    key = root / 'key.pem'
    subprocess.run(['openssl', 'req', '-newkey', 'rsa:2048', '-x509', '-nodes', '-days', '1',
                    '-keyout', key, '-out', cert, '-subj', '/CN=localhost',
                    '-addext', 'subjectAltName=IP:127.0.0.1'], check=True, stderr=subprocess.DEVNULL)
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    config = root / 'httpd.conf'
    modules = ['mpm_event', 'log_config', 'authz_core', 'authz_host', 'dav', 'dav_fs', 'ssl']
    if not Path('/usr/lib/apache2/modules/mod_log_config.so').exists():
        modules.remove('log_config')
    config.write_text('\n'.join(f'LoadModule {mod}_module /usr/lib/apache2/modules/mod_{mod}.so' for mod in modules) + f'''
ServerRoot "{root}"
ServerName localhost
PidFile "{root}/httpd.pid"
ErrorLog "{root}/error.log"
CustomLog "{root}/requests.log" "%m %>s %{{ETag}}o"
DefaultRuntimeDir "{root}"
Listen 127.0.0.1:{port}
DavLockDB "{root}/dav-lock"
DocumentRoot "{web}"
SSLEngine on
SSLCertificateFile "{cert}"
SSLCertificateKeyFile "{key}"
<Directory "{web}">
    Require local
    Dav On
    FileETag INode MTime Size
</Directory>
''')
    env = dict(os.environ, CURL_CA_BUNDLE=str(cert), MYGROK_SYNC_PASSWORD='test-apache-encryption',
               MYGROK_DAV_URL=f'https://127.0.0.1:{port}/native.json')

    def command(db, *args):
        return subprocess.check_output([binary, '--db', root / db, *args], env=env, timeout=30, text=True)

    server = subprocess.Popen(['/usr/sbin/apache2', '-X', '-f', config], cwd=root)
    try:
        for _ in range(100):
            if server.poll() is not None:
                raise RuntimeError('Apache stopped')
            try:
                socket.create_connection(('127.0.0.1', port), timeout=0.2).close()
                break
            except OSError:
                time.sleep(.1)
        first = json.loads(command('one', 'web', 'First'))['owner']
        chat = json.loads(command('one', 'record', 'private question', 'private answer'))['chat']
        command('one', 'dav', 'sync')
        command('two', 'dav', 'pull')
        command('two', 'web', 'Second')
        command('two', 'dav', 'sync')
        command('one', 'dav', 'sync')
        assert len(json.loads(command('one', 'accounts'))) == 2
        assert 'First' not in (web / 'native.json').read_text()
        command('two', 'use', first)
        assert not json.loads(command('two', 'history'))
        command('one', 'dav', 'history', '--confirm')
        command('two', 'dav', 'history', '--confirm')
        imported = json.loads(command('two', 'history'))[0]['id']
        assert json.loads(command('two', 'show', imported))[0]['a'] == 'private answer'
        command('one', '--chat', chat, 'record', 'more', 'text')
        command('one', 'dav', 'history', '--confirm')
        command('two', 'dav', 'history', '--confirm')
        assert len(json.loads(command('two', 'show', imported))) == 2
        command('one', '--chat', chat, 'record', 'branch', 'alpha')
        command('two', '--chat', imported, 'record', 'branch', 'beta')
        command('one', 'dav', 'history', '--confirm')
        command('two', 'dav', 'history', '--confirm')
        command('one', 'dav', 'history', '--confirm')
        for db in ('one', 'two'):
            command(db, 'dav', 'history', '--confirm')
            chats = json.loads(command(db, 'history'))
            assert len(chats) == 2
            assert {json.loads(command(db, 'show', c['id']))[-1]['a'] for c in chats} == {'alpha', 'beta'}
        history = (web / f'native.json.history-{first}.json').read_text()
        assert 'private question' not in history and json.loads(history)['format'] == 'my-grok-encrypted'
        print('Optional history: encrypted append, divergent branches and repeat sync passed')
        print('Apache mod_dav HTTPS: initial create, pull, conditional update and merge passed')
    except Exception:
        if (root / 'requests.log').exists():
            print((root / 'requests.log').read_text()[-1200:])
        if (root / 'error.log').exists():
            print((root / 'error.log').read_text()[-2500:])
        raise
    finally:
        if server.poll() is None:
            server.terminate()
            server.wait(timeout=15)
