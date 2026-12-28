"""Run both sides of the actual 20 MiB packaging boundary on hosted runners."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.pack import pack, LIMIT

with tempfile.TemporaryDirectory() as work:
    path = Path(work)
    exact = path / 'boundary'
    with exact.open('wb') as file:
        file.truncate(LIMIT)
    assert LIMIT == 20971520 and not pack(exact)
    source = path / 'large.c'
    source.write_text('volatile unsigned char data[21*1024*1024]={42};\n'
                      'int main(void){return data[0]!=42 || data[sizeof(data)-1]!=0;}\n')
    program = path / ('large.exe' if os.name == 'nt' else 'large')
    cc = 'x86_64-w64-mingw32-clang.exe' if os.name == 'nt' else 'gcc'
    subprocess.run([cc, '-static', '-s', source, '-o', program], check=True)
    original = program.stat().st_size
    assert original > LIMIT
    subprocess.run([program], check=True, timeout=20)
    assert pack(program)
    assert program.stat().st_size < original
    subprocess.run([program], check=True, timeout=20)
    print('UPX boundary and post-pack execution passed', original, '->', program.stat().st_size)
