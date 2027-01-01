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


def check_import_review(directory):
    directory.mkdir()
    source = ('--db', directory / 'source.db')
    target = ('--db', directory / 'target.db')
    full = directory / 'full backup.json'
    config = directory / 'settings.json'
    encrypted = directory / 'locked.json'
    password = env.pop('MYGROK_BACKUP_PASSWORD')
    try:
        run(*source, 'web', 'First')
        run(*source, 'record', 'private-question', 'private-answer')
        run(*source, 'local', 'Middle', 'fixture')
        run(*source, 'web', 'Last')
        run(*source, 'export', full)
        run(*source, 'config', config)

        result = run(*target, '--debug', 'preview', full)
        assert 'private-' not in result.stdout + result.stderr
        report = json.loads(result.stdout)
        assert report['importKind'] == 'backup'
        assert [(row['index'], row['name']) for row in report['items']] == [(0, 'First'), (1, 'Middle'), (2, 'Last')]
        assert report['items'][0]['turns'] == 1
        receipt = report['receipt']
        assert re.fullmatch('[0-9a-f]{64}', receipt)
        assert json.loads(run(*target, 'accounts').stdout) == []

        run(*target, 'preview', full, '--receipt', receipt, fail=True)
        for args in [('0',), ('--confirm',), ('--receipt',), ('--receipt', 'abc', '0'),
                     ('--receipt', 'z' * 64, '0'), ('--receipt', receipt), ('--receipt', receipt, '0', '0'),
                     ('--receipt', receipt, '0', '--receipt', receipt, '1'), ('--receipt', receipt, '0', '3')]:
            failed = run(*target, 'import', full, *args, fail=True)
            assert not failed.stdout
        for invalid in ('', '-1', '+1', '0.5', '1x', ' 1', '256', '999999999999999999999'):
            run(*target, 'import', full, '--receipt', receipt, '0', invalid, fail=True)
        # A receipt for another file and any malformed suffix must leave the entire destination untouched.
        run(*target, 'import', config, '--receipt', receipt, '0', fail=True)
        assert json.loads(run(*target, 'accounts').stdout) == []
        applied = json.loads(run(*target, 'import', full, '--receipt', receipt, '2', '0').stdout)
        assert [p['name'] for p in applied['accounts']] == ['First', 'Last']
        assert applied['importedAccounts'] == [p['id'] for p in applied['accounts']]
        assert len(json.loads(run(*target, 'history').stdout)) == 1
        run(*target, 'import', full, '--receipt', receipt, '1', fail=True)
        assert len(json.loads(run(*target, 'accounts').stdout)) == 2

        settings = json.loads(run(*target, 'preview', config).stdout)
        assert settings['importKind'] == 'config'
        # Configuration entries are keyed by account ID and can have a different order from the backup.
        middle = next(row for row in settings['items'] if row['name'] == 'Middle')
        assert middle['action'] == 'add'
        blocked = [row for row in settings['items'] if row['action'] == 'blocked']
        assert len(blocked) == 2
        run(*target, 'import', config, '--receipt', settings['receipt'],
            str(middle['index']), str(blocked[0]['index']), fail=True)
        assert len(json.loads(run(*target, 'accounts').stdout)) == 2
        saved = json.loads(run(*target, 'import', config, '--receipt', settings['receipt'], str(middle['index'])).stdout)
        assert len(saved['importedAccounts']) == 1 and len(saved['accounts']) == 3
        assert next(p for p in saved['accounts'] if p['id'] == saved['importedAccounts'][0])['name'] == 'Middle'

        legacy = json.loads(run('--db', directory / 'legacy.db', 'import', full).stdout)
        assert len(legacy['importedAccounts']) == 3
        locked = ('--db', directory / 'locked.db')
        env['MYGROK_BACKUP_PASSWORD'] = password
        run(*source, 'export', encrypted)
        env['MYGROK_BACKUP_PASSWORD'] = 'wrong-review-password'
        run(*locked, 'preview', encrypted, fail=True)
        env['MYGROK_BACKUP_PASSWORD'] = password
        preview = run(*locked, 'preview', encrypted)
        assert password not in preview.stdout + preview.stderr
        assert json.loads(run(*locked, 'accounts').stdout) == []
        encrypted_receipt = json.loads(preview.stdout)['receipt']
        restored = json.loads(run(*locked, 'import', encrypted, '--receipt', encrypted_receipt, '1').stdout)
        assert [p['name'] for p in restored['accounts']] == ['Middle']
    finally:
        env['MYGROK_BACKUP_PASSWORD'] = password


def check_history_tools(directory):
    directory.mkdir()
    source = ('--db', directory / 'history.db')

    def read(*args):
        return json.loads(run(*source, *args).stdout)

    owner = read('web', 'Notebook')['owner']
    first = read('record', 'Red topic', 'Answer One')['chat']
    follow_up = read('--chat', first, 'record', 'Follow up', 'Needle in the answer')
    second = read('record', 'Blue topic', 'Answer Two')['chat']
    read('record', 'Unselected', 'Omitted answer')
    run(*source, 'exec', stdin=json.dumps(dict(op='mark', owner=owner, chat=first,
                                             turn=follow_up['turns'][-1]['id'], side='a', enabled=True)))
    run(*source, 'exec', stdin=json.dumps(dict(op='draft', owner=owner, chat=second, text='private-draft',
                                             fork='', previous='')))
    draft = read('history', '--filter', 'draft')
    assert [row['id'] for row in draft] == [second]
    assert draft[0]['hasDraft'] and not draft[0]['marked'] and draft[0]['turnCount'] == 1
    marked = read('history', '1', '--filter', 'marked', '--search', 'NEEDLE')
    assert [row['id'] for row in marked] == [first]
    assert marked[0]['marked'] and marked[0]['turnCount'] == 2
    assert not read('history', '2', '--filter', 'marked')
    assert not read('history', '--search', 'Blue', '--filter', 'marked')
    assert not read('history', '--search', 'private-draft')
    assert len(read('history', '--search', 'topic')) == 2
    for args in [('--filter',), ('--filter', 'all'), ('--filter', 'draft', '--filter', 'pinned'),
                 ('--search', ' '), ('--search', '--filter'), ('--search', 'a', '--search', 'b'),
                 ('--filter', 'marked', '2'), ('--unknown',)]:
        run(*source, 'history', *args, fail=True)

    read('web', 'Other')
    foreign = read('record', 'Other account', 'Other answer')['chat']
    assert not read('history', '--filter', 'marked')
    assert read('--owner', owner, 'history', '--filter', 'marked') == marked
    run(*source, 'use', owner)
    too_many = [f'{index:032x}' for index in range(51)]
    for args in [(first,), ('--confirm',), ('--confirm', first, second, foreign), ('--confirm', first, first),
                 ('--confirm', first, '--confirm'), ('--confirm', *too_many)]:
        run(*source, 'pin', *args, fail=True)
    run(*source, '--chat', first, 'pin', '--confirm', second, fail=True)
    assert not read('history', '--filter', 'pinned')
    message = run(*source, 'pin', '--confirm', first, second)
    assert '2 条对话' in message.stdout and 'topic' not in message.stdout
    run(*source, 'unpin', '--confirm', first, foreign, fail=True)
    assert {row['id'] for row in read('history', '--filter', 'pinned')} == {first, second}
    assert [row['id'] for row in read('history', '--filter', 'pinned', '--search', 'Blue')] == [second]

    rejected = directory / 'must not exist'
    for command in ('export', 'markdown'):
        for args in [(first,), ('--chats',), ('--chats', first, first), ('--chats', first, foreign),
                     ('--chats', first, '--chats', second), ('--chats', *too_many)]:
            run(*source, command, rejected, *args, fail=True)
        run(*source, '--chat', first, command, rejected, '--chats', second, fail=True)
    run(*source, 'config', rejected, '--chats', first, fail=True)
    run(*source, 'markdown', rejected, fail=True)
    run(*source, '--owner', '', 'export', rejected, fail=True)
    run(*source, '--owner', owner, '--chat', '', 'export', rejected, fail=True)
    assert not rejected.exists()

    selected = directory / 'selected chats.json'
    single = directory / 'single.json'
    password = env.pop('MYGROK_BACKUP_PASSWORD')
    try:
        run(*source, 'export', selected, '--chats', second, first)
        run(*source, '--owner', owner, '--chat', first, 'export', single)
    finally:
        env['MYGROK_BACKUP_PASSWORD'] = password
    accounts = json.loads(selected.read_text())['accounts']
    assert len(accounts) == 1 and accounts[0]['name'] == 'Notebook'
    assert [row['title'] for row in accounts[0]['chats']] == ['Blue topic', 'Red topic']
    assert 'private-draft' not in selected.read_text()
    assert [row['title'] for row in json.loads(single.read_text())['accounts'][0]['chats']] == ['Red topic']
    # Explicit owner overrides the active account without switching it.
    read('web', 'Now active')
    scoped = (*source, '--owner', owner)
    markdown = directory / 'notes with spaces.md'
    output = run(*scoped, '--debug', 'markdown', markdown, '--chats', second, first)
    assert '明文' in output.stderr and not output.stdout and 'Answer Two' not in output.stderr
    text = markdown.read_text()
    assert markdown.stat().st_mode & 0o077 == 0 and text.index('Answer Two') < text.index('Answer One')
    assert 'Needle in the answer' in text and 'Omitted answer' not in text and 'private-draft' not in text
    run(*scoped, 'markdown', markdown, '--chats', first, fail=True)
    assert markdown.read_text() == text
    encrypted = directory / 'selected encrypted.json'
    run(*scoped, 'export', encrypted, '--chats', first)
    assert 'Red topic' not in encrypted.read_text() and json.loads(encrypted.read_text())['format'] == 'my-grok-encrypted'
    restored = json.loads(run('--db', directory / 'copy.db', 'import', encrypted).stdout)
    assert len(restored['accounts']) == 1 and len(restored['chats']) == 1
    chat = restored['chats'][0]
    assert chat['title'] == 'Red topic' and chat['marked'] and chat['pinned'] and chat['turnCount'] == 2
    run(*scoped, 'unpin', '--confirm', second, first)
    assert not read('--owner', owner, 'history', '--filter', 'pinned')
    assert not read('history')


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
    for flag in ('--db', '-color', '--debug', '--verison', '示例', '默认', 'preview 路径', '--receipt', '从 0 开始',
                 '--filter draft|pinned|marked', '--search', '--chats', 'markdown 路径', 'pin --confirm', 'unpin --confirm'):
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
    restored = json.loads(run('--db', Path(work, 'copy.db'), 'import', backup).stdout)
    assert len(restored['importedAccounts']) == 3
    check_import_review(Path(work, 'import review'))
    check_history_tools(Path(work, 'history tools'))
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
    print('Packaged CLI: version, logs, vault, chat, history filters, batch pin, exports and encrypted restore passed')
