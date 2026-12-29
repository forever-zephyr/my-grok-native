"""Run the packaged Linux client against isolated files and a real HTTP socket."""
import json
import fcntl
import os
import pty
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from http.server import BaseHTTPRequestHandler, HTTPServer
from threading import Thread

binary = Path(sys.argv[1]).resolve()
version = Path('VERSION').read_text().strip()
env = dict(os.environ, MYGROK_API_KEY='example-api-fixture', MYGROK_VAULT_PASSWORD='test-local-master')
stamp = r'^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d \['


def run(*args, fail=False, stdin=None):
    result = subprocess.run([binary, *args], input=stdin, env=env, timeout=30, capture_output=True, text=True)
    assert (result.returncode != 0) == fail, (args, result.stderr)
    assert all(re.match(stamp, line) for line in result.stderr.splitlines()), result.stderr
    assert '\033' not in result.stderr and env['MYGROK_API_KEY'] not in result.stdout + result.stderr
    return result


class Model(BaseHTTPRequestHandler):
    def do_POST(self):
        assert self.path == '/v1/chat/completions'
        data = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        assert data['messages'][-1]['content'] == 'Hello'
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b'data: {"choices":[{"delta":{"content":"Hello!"},"finish_reason":"stop"}]}\n\ndata: [DONE]\n\n')


with tempfile.TemporaryDirectory() as work:
    env['XDG_DATA_HOME'] = work
    for flag in ('--version', '--verison', '-v'):
        assert run(flag).stdout.strip() == 'My Grok Native v' + version
    help_text = run('-h').stdout
    for flag in ('--db', '-color', '--debug', '--verison', '示例', '默认'):
        assert flag in help_text
    for flag in ('-d', '-debug', '--debug'):
        assert '[DEBUG]' in run(flag, '-color', 'accounts').stderr
    assert '[DEBUG]' not in run().stderr
    master, slave = pty.openpty()
    try:
        terminal = dict(env, TERM='xterm')
        terminal.pop('NO_COLOR', None)
        subprocess.run([binary, '-color', '-d', 'accounts'], env=terminal, stderr=slave, check=True, timeout=15)
        assert b'\033[36m' in os.read(master, 8192)
    finally:
        os.close(master)
        os.close(slave)
    run('--bad', fail=True)
    run('api', 'cloud', 'grok-4.7')
    db = Path(work, 'mygrok/chat.db')
    assert db.stat().st_mode & 0o077 == 0 and b'example-api-fixture' not in db.read_bytes()
    with db.open('rb') as handle:
        fcntl.flock(handle, fcntl.LOCK_EX)
        assert '正在使用' in run('accounts', fail=True).stderr
    run('logout', fail=True)
    assert not json.loads(run('logout', '--confirm').stdout)['accounts'][0]['ready']
    run('login', 'Example', fail=True)
    run('login', 'Example', '--consent', fail=True)
    assert len(json.loads(run('accounts').stdout)) == 1
    owner = json.loads(run('local', 'CPU', 'local').stdout)['owner']
    with HTTPServer(('127.0.0.1', 8080), Model) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            assert run('ask', '-', stdin='Hello').stdout.strip() == 'Hello!'
        finally:
            server.shutdown()
    chat = json.loads(run('history', '1').stdout)[0]['id']
    assert not json.loads(run('history', '2').stdout)
    run('history', '0', fail=True)
    assert json.loads(run('--chat', chat, 'model', 'alternate').stdout)['model'] == 'alternate'
    assert json.loads(run('show', chat).stdout)[0]['a'] == 'Hello!'
    run('web', 'offline')
    run('record', 'one', 'two')
    run('use', owner)
    backup = Path(work, 'backup.json')
    env['MYGROK_BACKUP_PASSWORD'] = 'encrypted-backup'
    run('export', backup)
    run('export', backup, fail=True)
    assert 'offline' not in backup.read_text()
    run('--db', Path(work, 'copy.db'), 'import', backup)
    assert len(json.loads(run('exec', stdin='{"op":"view"}').stdout)['accounts']) == 3
    assert json.loads(run('search', 'TWO').stdout)['items'][0]['name'] == 'offline'
    run('search', 'abc', '0', fail=True)
    run('--owner', owner, 'labels', 'Work', 'CPU', 'local only', 'pin')
    assert json.loads(run('accounts').stdout)[0]['pinned']
    listing = Path(work, 'accounts.csv')
    listing.write_text('name,type,group\noffline,web,Team\nspare,api,Team\n')
    preview = json.loads(run('batch', listing).stdout)
    assert preview['added'] == preview['skipped'] == 1 and len(json.loads(run().stdout)) == 3
    run('batch', listing, '--confirm')
    spare = next(p['id'] for p in json.loads(run().stdout) if p['name'] == 'spare')
    dry = json.loads(run('proxy', 'http://localhost:8888', spare).stdout)
    assert dry['changed'] == 1 and dry['items'][0]['from'] == ''
    assert next(p for p in json.loads(run().stdout) if p['id'] == spare)['proxy'] == ''
    run('proxy', '  ', '--confirm', spare, fail=True)
    listing.write_bytes(b'x' * (512 * 1024 + 1))
    assert '512 KiB' in run('batch', listing, fail=True).stderr
    run('proxy', 'http://localhost:8888', '--confirm', spare, owner, fail=True)
    run('proxy', 'http://localhost:8888', '--confirm', spare)
    assert next(p for p in json.loads(run().stdout) if p['id'] == spare)['route'] == 'HTTP'
    run('proxy', 'direct', '--confirm', spare)
    run('api', 'Keyed', 'grok-4.7')
    bundle = Path(work, 'credentials.mglogin')
    run('credentials', bundle)
    assert 'example-api-fixture' not in bundle.read_text()
    imported_db = Path(work, 'credentials-copy.db')
    run('--db', imported_db, 'import', bundle)
    assert len(json.loads(run('--db', imported_db, 'accounts').stdout)) == 1
    run('--db', imported_db, 'import', bundle)
    assert len(json.loads(run('--db', imported_db, 'accounts').stdout)) == 1
    print('Packaged CLI: version, logs, vault, chat, history, encrypted restore passed')
