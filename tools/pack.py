"""Run the official UPX tool only on oversized stand-alone programs, before hashing."""
import hashlib
import io
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

LIMIT = 20 * 1024 * 1024
ARCHIVES = {
    'linux': ('upx-5.3.1-amd64_linux.tar.xz', 'a559745c9de96101f77cab4a71c396556181b748fcade73e51cc5a6268dcecad'),
    'win32': ('upx-5.3.1-win64.zip', '9ff51d1646153b33e8c595b02a4f042fe76be6e7f0abcb752918373ac1f9af04'),
}


def pack(binary, limit=LIMIT):
    size = binary.stat().st_size
    print(f'{binary.name}: {size} bytes, UPX threshold {limit}', flush=True)
    if size <= limit:
        return False
    archive, digest = ARCHIVES[sys.platform]
    with urllib.request.urlopen('https://github.com/upx/upx/releases/download/v5.3.1/' + archive, timeout=90) as response:
        data = response.read()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError('UPX digest mismatch')
    with tempfile.TemporaryDirectory() as directory:
        if os.name == 'nt':
            tool = Path(directory, 'upx.exe')
            with zipfile.ZipFile(io.BytesIO(data)) as z:
                tool.write_bytes(z.read(archive.removesuffix('.zip') + '/upx.exe'))
        else:
            tool = Path(directory, 'upx')
            with tarfile.open(fileobj=io.BytesIO(data)) as z:
                tool.write_bytes(z.extractfile(archive.removesuffix('.tar.xz') + '/upx').read())
            tool.chmod(0o700)
        subprocess.run([tool, '--best', binary], check=True)
        subprocess.run([tool, '-t', binary], check=True)
    return True


if __name__ == '__main__':
    pack(Path(sys.argv[1]))
