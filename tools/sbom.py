"""Generate a per-artifact CycloneDX inventory using only Python's standard library."""
import concurrent.futures
import hashlib
import io
import json
import os
from pathlib import Path
import re
import sys
import subprocess
import tempfile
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


SOURCE_HASHES = dict(line.split('\t') for line in Path('tools/android-sources.lock').read_text().splitlines())


def download(url, limit):
    central = 'https://repo.maven.apache.org/maven2/'
    locations = [url]
    if url.startswith(central):
        locations.append(url.replace(central, 'https://maven-central.storage-download.googleapis.com/maven2/'))
    for attempt in range(4):
        try:
            with request.urlopen(locations[attempt % len(locations)], timeout=25) as response:
                data = response.read(limit + 1)
            if len(data) > limit:
                raise ValueError(f'Response too large: {url}')
            return data
        except OSError:
            if attempt == 3:
                raise
            time.sleep(2 ** attempt)


# These compatibility artifacts moved their implementations into the base modules.
# Accept source-free archives only when the locked runtime has no executable code.
COMPAT = {
    ('androidx.activity', 'activity-ktx'): 'activity',
    ('androidx.collection', 'collection-ktx'): 'collection-jvm',
    ('androidx.lifecycle', 'lifecycle-common-java8'): 'lifecycle-common-jvm',
    ('androidx.lifecycle', 'lifecycle-runtime-ktx-android'): 'lifecycle-runtime-android',
    ('androidx.lifecycle', 'lifecycle-viewmodel-ktx'): 'lifecycle-viewmodel-android',
    ('androidx.savedstate', 'savedstate-ktx'): 'savedstate-android',
}


def check_metadata_only(digest):
    data = Path('android/app/build/reports/runtime', digest).read_bytes()
    if sha256(data) != digest:
        raise ValueError('Runtime artifact hash mismatch')
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        for item in archive.infolist():
            name = item.filename
            if name == 'res/values/values.xml':
                resources = ElementTree.fromstring(archive.read(item))
                if resources.tag != 'resources' or len(resources) or (resources.text or '').strip():
                    raise ValueError('Unexpected resource definitions in compatibility archive')
            elif name == 'classes.jar':
                with zipfile.ZipFile(io.BytesIO(archive.read(item))) as classes:
                    for entry in classes.namelist():
                        if not entry.endswith('/') and not entry.startswith('META-INF/'):
                            raise ValueError(f'Unexpected entry inside classes.jar: {entry}')
                        if entry.lower().endswith(('.class', '.so', '.dex', '.jar')):
                            raise ValueError(f'Unexpected executable: {entry}')
            elif not (item.is_dir() or name in ('AndroidManifest.xml', 'R.txt', 'public.txt', 'proguard.txt')
                      or name.startswith('META-INF/')) or name.lower().endswith(('.class', '.so', '.dex', '.jar')):
                raise ValueError(f'Unexpected compatibility archive entry: {name}')


def android_component(line):
    group, name, version, filename, digest = line.split('\t')
    if not all(re.fullmatch(r'[\w.+-]+', field) for field in (group, name, version, filename)):
        raise ValueError('Invalid Maven coordinates')
    repo = ('https://dl.google.com/dl/android/maven2' if group.startswith('androidx.')
            else 'https://repo.maven.apache.org/maven2')
    base = f"{repo}/{group.replace('.', '/')}/{name}/{version}/{name}-{version}"
    license_url = base + '.pom'
    pom = ElementTree.fromstring(download(license_url, 1024 * 1024))
    if (group, name, version) == ('com.google.guava', 'listenablefuture', '1.0') and pom.find('./{*}licenses') is None:
        parent = tuple(pom.findtext('./{*}parent/{*}' + k) for k in ('groupId', 'artifactId', 'version'))
        if parent != ('com.google.guava', 'guava-parent', '26.0-android'):
            raise ValueError(f'Unexpected Guava parent: {parent}')
        license_url = repo + '/com/google/guava/guava-parent/26.0-android/guava-parent-26.0-android.pom'
        pom = ElementTree.fromstring(download(license_url, 1024 * 1024))
    titles = [n.text or '' for n in pom.findall('./{*}licenses/{*}license/{*}name')]
    if not titles or any('apache' not in title.lower() or '2.0' not in title for title in titles):
        raise ValueError(f'License review required: {group}:{name} {titles}')
    url = base + '-sources.jar'
    data = download(url, 32 * 1024 * 1024)
    if sha256(data) != SOURCE_HASHES.get(f'{group}:{name}:{version}'):
        raise ValueError(f'Source archive changed for {group}:{name}:{version}')
    with zipfile.ZipFile(io.BytesIO(data)) as jar:
        has_code = any(i.file_size > 0 and i.filename.endswith(('.kt', '.java')) for i in jar.infolist())
    if not has_code:
        if (group, name) not in COMPAT:
            raise ValueError(f'No source files in {url}')
        check_metadata_only(digest)
    result = component(name, version, 'Apache-2.0', reference('distribution', url, sha256(data)), group)
    result['hashes'] = [{'alg': 'SHA-256', 'content': digest}]
    result['properties'] = [{'name': 'mygrok:artifact', 'value': filename}]
    if not has_code:
        target = f'{group}:{COMPAT[group, name]}:{version}'
        result['properties'].append({'name': 'mygrok:metadata-only', 'value': target})
        print('No executable code in', name, 'implementation in', target, flush=True)
    result['externalReferences'].append(reference('license', license_url))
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
        results = [t.result() for t in tasks]
        implementations = {r['bom-ref'] for r in results if len(r['properties']) == 1}
        for result in results:
            for prop in result['properties']:
                if prop['name'] == 'mygrok:metadata-only' and prop['value'] not in implementations:
                    raise ValueError(f'Missing source-bearing implementation: {prop}')
        return results


def check_apk_native(binary):
    # Compose loads AndroidX PathIterator by its own library name. Require
    # byte-for-byte provenance from the approved AAR, not just a familiar name.
    abi = 'arm64-v8a'
    path_library = 'libandroidx.graphics.path.so'
    approved = {f'lib/{abi}/libclient.so', f'lib/{abi}/{path_library}'}
    entry = next(line for line in Path('tools/android-runtime.lock').read_text().splitlines()
                 if line.startswith('androidx.graphics\tgraphics-path\t1.0.1\t'))
    digest = entry.split('\t')[-1]
    archive = Path('android/app/build/reports/runtime', digest).read_bytes()
    if sha256(archive) != digest:
        raise ValueError('AndroidX graphics-path AAR checksum mismatch')
    with zipfile.ZipFile(io.BytesIO(archive)) as aar:
        upstream = aar.read(f'jni/{abi}/{path_library}')
    with zipfile.ZipFile(binary) as apk, tempfile.TemporaryDirectory() as temp:
        native = [f.filename for f in apk.infolist() if not f.is_dir() and
                  (f.filename.startswith('lib/') or f.filename.endswith('.so'))]
        if set(native) != approved or len(native) != len(approved):
            raise ValueError(f'Unexpected APK native libraries: {native}')
        for name in native:
            library = Path(temp) / Path(name).name
            data = apk.read(name)
            if library.name == path_library and data != upstream:
                raise ValueError('Packaged PathIterator differs from the reviewed AndroidX archive')
            library.write_bytes(data)
            report = subprocess.check_output(['readelf', '-W', '-d', library], text=True)
            needed = set(re.findall(r'\(NEEDED\).*?\[([^]]+)\]', report))
            allowed = {'libc.so', 'libm.so', 'libdl.so', 'liblog.so', 'libandroid.so'}
            if 'libc.so' not in needed or not needed <= allowed:
                raise ValueError(f'Unexpected native dependencies for {name}: {needed}')
            print('APK native imports:', library.name, sha256(data), ', '.join(sorted(needed)), flush=True)


def main():
    binary = Path(sys.argv[1])
    components = []
    for item in json.loads(Path('deps/native.json').read_text()):
        ref = reference('distribution', item['source'], item['digest'], item['algorithm'])
        components.append(component(item['name'], item['version'], item['license'], ref))
    if binary.suffix == '.apk':
        check_apk_native(binary)
        components += android()
    app = {'type': 'application', 'name': binary.name, 'version': Path('VERSION').read_text().strip(),
           'properties': [{'name': 'mygrok:commit', 'value': os.environ['GITHUB_SHA']}],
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
