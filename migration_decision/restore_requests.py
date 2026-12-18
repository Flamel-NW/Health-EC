"""Standalone direct same-world XOR reader; exhaust iterator to verify raw SHA."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path


def signature(path):
    digest = hashlib.sha256()
    size = 0
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(14 * 4096), b''):
            digest.update(block)
            size += len(block)
    return dict(sha256=digest.hexdigest(), size=size)


def chunks(folder):
    folder = Path(folder)
    manifest = json.loads((folder / 'request_storage.json').read_text())
    if manifest['schema'] != 't4.3.requests.v1':
        raise ValueError('unknown request storage')
    name = manifest['file']
    if name in ('.', '..') or Path(name).name != name or (folder / name).is_symlink() or signature(folder / name) != manifest['physical']:
        raise ValueError('request container changed')
    base_stream = None
    base_digest = hashlib.sha256()
    if manifest['codec'] == 'xor-gzip':
        base = manifest['base']
        if Path(base['name']).name != base['name'] or base['name'] in ('.', '..', folder.name):
            raise ValueError('unsafe or cyclic base')
        base_folder = folder.parent / base['name']
        if base_folder.is_symlink():
            raise ValueError('symlink base')
        descriptor = json.loads((base_folder / 'request_storage.json').read_text())
        if descriptor['schema'] != manifest['schema'] or descriptor['codec'] != 'gzip' or descriptor['base'] is not None or descriptor['world'] != manifest['world']:
            raise ValueError('chained or wrong-world base')
        if signature(base_folder / 'request_storage.json') != base['manifest']:
            raise ValueError('base descriptor changed')
        base_name = descriptor['file']
        if base_name in ('.', '..') or Path(base_name).name != base_name or (base_folder / base_name).is_symlink():
            raise ValueError('unsafe base container')
        if descriptor['logical'] != base['logical'] or signature(base_folder / base_name) != descriptor['physical']:
            raise ValueError('base container changed')
        base_stream = gzip.open(base_folder / descriptor['file'], 'rb')
    elif manifest['codec'] != 'gzip' or manifest['base'] is not None:
        raise ValueError('invalid request codec')
    digest = hashlib.sha256()
    size = 0
    with gzip.open(folder / name, 'rb') as stream:
        try:
            while block := stream.read(14 * 4096):
                if base_stream:
                    left = base_stream.read(len(block))
                    if len(left) != len(block):
                        raise ValueError('base length differs')
                    base_digest.update(left)
                    block = (int.from_bytes(left, 'little') ^ int.from_bytes(block, 'little')).to_bytes(len(block), 'little')
                size += len(block)
                if size > manifest['logical']['size']:
                    raise ValueError('request length exceeds manifest')
                digest.update(block)
                yield block
            if base_stream and base_stream.read(1):
                raise ValueError('base length exceeds delta')
        finally:
            if base_stream:
                base_stream.close()
    if dict(size=size, sha256=digest.hexdigest()) != manifest['logical']:
        raise ValueError('logical request SHA differs')
    if manifest['base'] and dict(size=size, sha256=base_digest.hexdigest()) != manifest['base']['logical']:
        raise ValueError('base logical request SHA differs')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    with args.output.open('xb') as stream:
        for block in chunks(args.folder):
            stream.write(block)


if __name__ == '__main__':
    main()
