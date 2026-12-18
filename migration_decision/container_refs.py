"""Restore original gzip bytes from a direct reference plus its four mtime bytes.

Python standard library only. References never change raw scientific records.
Exhaust chunks() to check both the base and restored container SHA256/size.
"""
import argparse
import hashlib
import json
from pathlib import Path

MANIFEST = 'container_refs.json'
CHUNK = 1024 * 1024


def signature(path):
    digest = hashlib.sha256();size = 0
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(CHUNK), b''):
            digest.update(block);size += len(block)
    return dict(size=size, sha256=digest.hexdigest())


def safe_name(name):
    if not isinstance(name, str) or not name or Path(name).name != name or name in ('.', '..'):
        raise ValueError('unsafe container name')
    return name


def normalized_signature(path):
    digest = hashlib.sha256();size = 0
    with Path(path).open('rb') as stream:
        head = stream.read(8)
        if len(head) != 8 or head[:3] != bytes.fromhex('1f8b08') or head[3] & 2:
            raise ValueError('unsupported gzip header')
        digest.update(head[:4] + bytes(4));size += 8
        for block in iter(lambda: stream.read(CHUNK), b''):
            digest.update(block);size += len(block)
    return dict(size=size, sha256=digest.hexdigest()), head[4:8].hex()


def chunks(folder, name, *, manifest=None):
    folder = Path(folder);name = safe_name(name)
    path = folder / MANIFEST
    metadata = manifest if manifest is not None else (json.loads(path.read_text()) if path.exists() else None)
    if metadata is not None and metadata.get('schema') != 't4.3.container-refs.v1':
        raise ValueError('unknown container references')
    if metadata is None or name not in metadata.get('files', {}):
        target = folder / name
        if target.is_symlink():
            raise ValueError('symlink container')
        with target.open('rb') as stream:
            yield from iter(lambda: stream.read(CHUNK), b'')
        return
    entry = metadata['files'][name]
    base_name = safe_name(entry['base_run'])
    if base_name == folder.name:
        raise ValueError('self reference')
    base_folder = folder.parent / base_name
    if base_folder.is_symlink() or (base_folder / name).is_symlink():
        raise ValueError('symlink base')
    base_manifest = base_folder / MANIFEST
    if base_manifest.exists() and name in json.loads(base_manifest.read_text()).get('files', {}):
        raise ValueError('chained reference')
    timestamp = bytes.fromhex(entry['mtime_hex'])
    if len(timestamp) != 4:
        raise ValueError('invalid gzip mtime')
    original = hashlib.sha256();restored = hashlib.sha256();size = 0
    with (base_folder / name).open('rb') as stream:
        block = stream.read(CHUNK)
        if len(block) < 8 or block[:3] != bytes.fromhex('1f8b08') or block[3] & 2:
            raise ValueError('unsupported base gzip header')
        original.update(block);size += len(block)
        changed = block[:4] + timestamp + block[8:]
        restored.update(changed);yield changed
        for block in iter(lambda: stream.read(CHUNK), b''):
            original.update(block);restored.update(block);size += len(block);yield block
    if dict(size=size, sha256=original.hexdigest()) != entry['base_signature']:
        raise ValueError('base gzip SHA differs')
    if dict(size=size, sha256=restored.hexdigest()) != entry['original_signature']:
        raise ValueError('restored gzip SHA differs')


def original_signature(folder, name, *, manifest=None):
    digest = hashlib.sha256();size = 0
    for block in chunks(folder, name, manifest=manifest):
        digest.update(block);size += len(block)
    return dict(size=size, sha256=digest.hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('name')
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    with args.output.open('xb') as stream:
        for block in chunks(args.folder, args.name):
            stream.write(block)


if __name__ == '__main__':
    main()
