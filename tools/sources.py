"""Fetch the pinned upstream sources on GitHub-hosted runners."""
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import tarfile
import time
import urllib.request
import zipfile

# Require source-based dependencies in the checkout. Resolved Android runtime
# archives are checked separately against the Maven artifact and source locks.
for entry in subprocess.check_output(['git', 'ls-files', '-z']).decode().split('\0'):
    if entry.lower().endswith(('.a', '.so', '.lib', '.dll', '.jar', '.aar', '.exe', '.apk', '.dylib', '.o', '.obj')):
        raise ValueError(f'Precompiled file requires review: {entry}')

root = Path(__file__).resolve().parents[1] / 'deps'
root.mkdir(exist_ok=True)
licenses = root / 'notices'
licenses.mkdir(exist_ok=True)
inventory = []


def record(name, version, license_id, url, digest, algorithm='SHA-256'):
    notice = (licenses / (name + '.txt')).read_text(encoding='utf-8')
    marker = {'MIT': 'permission is hereby granted', 'curl': 'permission to use',
              'Apache-2.0': 'apache license', 'public domain': 'public domain'}
    if marker[license_id] not in notice.lower() or not url.startswith('https://'):
        raise ValueError(f'Unexpected license or source for {name}')
    inventory.append(dict(name=name, version=version, license=license_id, source=url,
                          digest=digest, algorithm=algorithm))



def fetch(url, digest, algorithm='sha256'):
    print('Fetching', url, flush=True)
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=60) as response:
                blob = response.read()
            break
        except OSError:
            if attempt == 3:
                raise
            time.sleep(2 ** attempt)
    if hashlib.new(algorithm, blob).hexdigest() != digest:
        raise ValueError(f'Invalid digest for {url}')
    return blob


def unpack(name, version, license_id, url, digest, notice):
    data = fetch(url, digest)
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        top = archive.getnames()[0].split('/')[0]
        archive.extractall(root, filter='data')
    destination = root / name
    if destination.exists():
        shutil.rmtree(destination)
    (root / top).rename(destination)
    shutil.copyfile(destination / notice, licenses / (name + '.txt'))
    record(name, version, license_id, url, digest)


sqlite_url = 'https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip'
sqlite_hash = 'd1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214'
sqlite = fetch(sqlite_url, sqlite_hash, 'sha3_256')
with zipfile.ZipFile(io.BytesIO(sqlite)) as archive:
    for file in ('sqlite3.c', 'sqlite3.h'):
        (root / file).write_bytes(archive.read('sqlite-amalgamation-3550000/' + file))
(licenses / 'sqlite.txt').write_text('SQLite 3.55.0, public domain. https://sqlite.org/copyright.html\n')
record('sqlite', '3.55.0', 'public domain', sqlite_url, sqlite_hash, 'SHA3-256')
json_url = 'https://raw.githubusercontent.com/nlohmann/json/v3.12.0/'
header = json_url + 'single_include/nlohmann/json.hpp'
header_hash = 'aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63'
(root / 'json.hpp').write_bytes(fetch(header, header_hash))
(licenses / 'json.txt').write_bytes(fetch(json_url + 'LICENSE.MIT',
    '46a65cffd1ea955132d95a8dd921640714a8d6b537d2e4e482d31145ae95b603'))
record('json', '3.12.0', 'MIT', header, header_hash)
unpack('curl', '8.24.0', 'curl', 'https://curl.se/download/curl-8.24.0.tar.xz',
       'fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174', 'COPYING')
unpack('mbedtls', '3.6.8', 'Apache-2.0', 'https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2',
           'bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b', 'LICENSE')
unpack('miniz', '3.1.2', 'MIT', 'https://codeload.github.com/richgel999/miniz/tar.gz/refs/tags/3.1.2',
       '98468f8924934b723276680f85238b6c78bf1f8b49b4459cc9b7214a20e2e9fb', 'LICENSE')
unpack('md4c', '0.6.0', 'MIT', 'https://codeload.github.com/mity/md4c/tar.gz/refs/tags/v0.6.0',
       '4d151298125a81da3b2efa2e0eed8bdb7a9318569804e4fa4d7a2375ab83ef70', 'LICENSE.md')
(root / 'native.json').write_text(json.dumps(inventory, indent=2), encoding='utf-8')
