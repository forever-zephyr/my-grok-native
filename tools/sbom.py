"""Generate a per-artifact CycloneDX inventory using only Python's standard library."""
import concurrent.futures
import hashlib
import io
import json
import os
from pathlib import Path
import re
import sys
import time
from urllib import request
from xml.etree import ElementTree
import zipfile


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def reference(kind, url, digest=None, algorithm='SHA-256'):
    ref = {'type': kind, 'url': url}
    if digest:
        ref['hashes'] = [{'alg': algorithm, 'content': digest}]
    return ref


def component(name, version, license_id, source, group=None):
    identity = f'{group or "native"}:{name}:{version}'
    license_key = 'name' if license_id == 'public domain' else 'id'
    result = {'type': 'library', 'name': name, 'version': version, 'bom-ref': identity,
              'licenses': [{'license': {license_key: license_id}}],
              'externalReferences': [source]}
    if group:
        result.update(group=group, purl=f'pkg:maven/{group}/{name}@{version}')
    return result


def download(url, limit):
    for attempt in range(4):
        try:
            with request.urlopen(url, timeout=25) as response:
                data = response.read(limit + 1)
            if len(data) > limit:
                raise ValueError(f'Response too large: {url}')
            return data
        except OSError:
            if attempt == 3:
                raise
            time.sleep(2 ** attempt)


def android_component(line):
    group, name, version, filename, digest = line.split('\t')
    if not all(re.fullmatch(r'[\w.+-]+', field) for field in (group, name, version, filename)):
        raise ValueError('Invalid Maven coordinates')
    repo = ('https://dl.google.com/dl/android/maven2' if group.startswith('androidx.')
            else 'https://repo.maven.apache.org/maven2')
    base = f"{repo}/{group.replace('.', '/')}/{name}/{version}/{name}-{version}"
    pom = ElementTree.fromstring(download(base + '.pom', 1024 * 1024))
    titles = [n.text or '' for n in pom.findall('./{*}licenses/{*}license/{*}name')]
    if not titles or any('apache' not in title.lower() or '2' not in title for title in titles):
        raise ValueError(f'License review required: {group}:{name} {titles}')
    url = base + '-sources.jar'
    data = download(url, 32 * 1024 * 1024)
    with zipfile.ZipFile(io.BytesIO(data)) as jar:
        if not any(i.file_size > 0 and i.filename.endswith(('.kt', '.java')) for i in jar.infolist()):
            raise ValueError(f'No source files in {url}')
    result = component(name, version, 'Apache-2.0', reference('distribution', url, sha256(data)), group)
    result['hashes'] = [{'alg': 'SHA-256', 'content': digest}]
    result['properties'] = [{'name': 'mygrok:artifact', 'value': filename}]
    result['externalReferences'].append(reference('license', base + '.pom'))
    print('Verified', result['bom-ref'], flush=True)
    return result


def android():
    runtime = Path('android/app/build/reports/runtime.tsv').read_text().splitlines()
    approved = Path('tools/android-runtime.lock').read_text().splitlines()
    if not runtime or runtime != approved:
        for line in sorted(set(runtime) ^ set(approved)):
            print('Runtime inventory change:', line)
        raise ValueError('Android release dependency set changed. Review sources, licenses and hashes.')
    with concurrent.futures.ThreadPoolExecutor(max_workers=5) as pool:
        tasks = [pool.submit(android_component, line) for line in runtime]
        errors = [str(t.exception()) + ' for ' + line.split('\t')[1]
                  for t, line in zip(tasks, runtime) if t.exception()]
        if errors:
            raise ValueError('\n'.join(errors))
        return [t.result() for t in tasks]


def main():
    binary = Path(sys.argv[1])
    components = []
    for item in json.loads(Path('deps/native.json').read_text()):
        ref = reference('distribution', item['source'], item['digest'], item['algorithm'])
        components.append(component(item['name'], item['version'], item['license'], ref))
    if binary.suffix == '.apk':
        components += android()
    app = {'type': 'application', 'name': binary.name, 'version': os.environ['GITHUB_SHA'],
           'hashes': [{'alg': 'SHA-256', 'content': sha256(binary.read_bytes())}],
           'licenses': [{'license': {'id': 'AGPL-3.0-only'}}],
           'externalReferences': [reference('vcs', 'https://github.com/' + os.environ['GITHUB_REPOSITORY'])]}
    bom = {'bomFormat': 'CycloneDX', 'specVersion': '1.6', 'version': 1,
           'metadata': {'component': app}, 'components': components}
    binary.with_name('sbom.cdx.json').write_text(json.dumps(bom, indent=2) + '\n', encoding='utf-8')
    summary = f'{binary.name}: {len(components)} components, {binary.stat().st_size} bytes'
    print(summary)
    with open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8') as report:
        print(summary, file=report)


if __name__ == '__main__':
    main()
