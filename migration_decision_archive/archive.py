"""Lossless T4.3 formal archives. Only Python's standard library is required.

Original gzip containers are intermediate producers; logical bytes are exact.
No policy, detector, world generator, or private workflow import is used here.
"""
import argparse
import gzip
import hashlib
import io
import json
from pathlib import Path
import struct
import zlib

LIMIT = 128 * 1024**2
SCHEMA = 't4.3.logical-archive.v1'


def require(value, message):
    if not value:
        raise ValueError(message)


def sig_bytes(blob):
    return dict(size=len(blob), sha256=hashlib.sha256(blob).hexdigest())


def signature(path):
    return sig_bytes(Path(path).read_bytes())


def safe(name):
    require(isinstance(name, str) and name not in ('', '.', '..') and Path(name).name == name, 'unsafe archive name')
    return name


def read_exact(stream, count):
    require(0 <= count <= LIMIT, 'oversized record')
    value = stream.read(count)
    require(len(value) == count, 'truncated record')
    return value


def integer(stream):
    return struct.unpack('<I', read_exact(stream, 4))[0]


def string(stream):
    count = integer(stream)
    require(count <= 256, 'oversized ledger string')
    return read_exact(stream, count)


def ledger_header(stream):
    start = stream.tell()
    require(string(stream) == b't4.3.decision.inputs.v1', 'unknown ledger schema')
    stripes = integer(stream)
    require(0 < stripes <= 5000, 'invalid stripe count')
    modern = string(stream) == b'f_decision'
    read_exact(stream, 48)  # lookback, tau, two budgets, alpha, theta, W, rho
    string(stream)  # ablation
    end = stream.tell()
    stream.seek(start)
    return read_exact(stream, end - start), stripes, modern


def ledger_parts(blob):
    stream = io.BytesIO(blob)
    header, stripes, modern = ledger_header(stream)
    yield header
    for bin_index in range(100):
        start = stream.tell()
        require(integer(stream) == bin_index and len(string(stream)) == 64, 'invalid bin prefix')
        read_exact(stream, 8)
        end = stream.tell()
        stream.seek(start)
        yield read_exact(stream, end - start)
        yield read_exact(stream, 171 * 100)
        visits = bytearray(); sm = bytearray(); dm = bytearray(); values = bytearray(); support = bytearray()
        for _ in range(stripes):
            visits.extend(read_exact(stream, 4))
            a, b = read_exact(stream, 2)
            require(a < 16 and b < 16, 'invalid stripe mask')
            sm.append(a); dm.append(b)
            for member in range(4):
                values.extend(read_exact(stream, 8) if b & (1 << member) else bytes(8))
            support.extend(read_exact(stream, 8) if not modern else bytes(8))
        yield bytes(visits + sm + dm + values + support)
        start = stream.tell(); candidates = integer(stream)
        require(candidates <= stripes * 10, 'oversized legacy candidate set')
        for _ in range(candidates):
            read_exact(stream, 4); count = read_exact(stream, 1)[0]
            require(count in (1, 2), 'invalid candidate size')
            read_exact(stream, 16 * count + 24)
        end = stream.tell(); stream.seek(start)
        yield read_exact(stream, end - start)
    require(not stream.read(1), 'trailing ledger bytes')


def restore_ledger(parts):
    header = next(parts); _, stripes, modern = ledger_header(io.BytesIO(header))
    yield header
    for _ in range(100):
        yield next(parts); yield next(parts)
        columns = next(parts)
        require(len(columns) == stripes * 46, 'invalid normalized stripe size')
        result = bytearray()
        for stripe in range(stripes):
            result.extend(columns[4 * stripe:4 * stripe + 4])
            a = columns[4 * stripes + stripe]; b = columns[5 * stripes + stripe]
            require(a < 16 and b < 16, 'invalid normalized mask')
            result.extend((a, b))
            for member in range(4):
                offset = 6 * stripes + stripe * 32 + member * 8
                value = columns[offset:offset + 8]
                if b & (1 << member):
                    result.extend(value)
                else:
                    require(value == bytes(8), 'nonzero masked padding')
            offset = 38 * stripes + 8 * stripe
            if not modern:
                result.extend(columns[offset:offset + 8])
            else:
                require(columns[offset:offset + 8] == bytes(8), 'nonzero modern padding')
        yield bytes(result); yield next(parts)
    require(next(parts, None) is None, 'extra normalized ledger parts')


def parts(blob, kind):
    require(len(blob) <= LIMIT, 'oversized logical file')
    if kind == 'ledger':
        yield from ledger_parts(blob)
    elif kind == 'lines':
        yield from blob.splitlines(keepends=True)
    elif kind == 'requests':
        require(len(blob) % 14 == 0, 'partial request record')
        # Reversible byte planes; do not parse or round any floating-point value.
        for start in range(0, len(blob), 14 * 4096):
            block = blob[start:start + 14 * 4096]
            yield b''.join(block[column::14] for column in range(14))
    elif kind == 'blocks':
        for start in range(0, len(blob), 65536):
            yield blob[start:start + 65536]
    else:
        raise ValueError('unknown transform')


def xor(left, right):
    size = max(len(left), len(right))
    return (int.from_bytes(left, 'little') ^ int.from_bytes(right, 'little')).to_bytes(size, 'little')


def encode(blob, kind, base=None):
    compressor = zlib.compressobj(6)
    result = bytearray()
    baseline = iter(parts(base, kind)) if base is not None else iter(())
    for part in parts(blob, kind):
        other = next(baseline, b'')
        result.extend(compressor.compress(struct.pack('<II', len(part), len(other)) + xor(part, other)))
    result.extend(compressor.compress(struct.pack('<II', 0xffffffff, 0)))
    result.extend(compressor.flush())
    return bytes(result)


def decode(encoded, kind, base=None):
    inflater = zlib.decompressobj()
    normalized = inflater.decompress(encoded, LIMIT + 1)
    require(len(normalized) <= LIMIT and inflater.eof and not inflater.unused_data and not inflater.unconsumed_tail, 'oversized, truncated or concatenated archive')
    stream = io.BytesIO(normalized)
    baseline = iter(parts(base, kind)) if base is not None else iter(())

    def restored_parts():
        while True:
            size, base_size = struct.unpack('<II', read_exact(stream, 8))
            if size == 0xffffffff:
                require(base_size == 0 and not stream.read(1), 'trailing transformed bytes')
                return
            require(size <= LIMIT and base_size <= LIMIT, 'oversized part')
            other = next(baseline, b'')
            require(len(other) == base_size, 'base part length differs')
            yield xor(read_exact(stream, max(size, base_size)), other)[:size]

    output = bytearray()
    iterator = restored_parts()
    if kind == 'ledger':
        iterator = restore_ledger(iterator)
    for part in iterator:
        if kind == 'requests':
            require(len(part) % 14 == 0, 'invalid request plane')
            count = len(part) // 14; row = bytearray(len(part))
            for column in range(14):
                row[column::14] = part[column * count:(column + 1) * count]
            part = row
        output.extend(part)
        require(len(output) <= LIMIT, 'oversized restored file')
    return bytes(output)


def manifest(folder):
    folder = Path(folder)
    require(not folder.is_symlink() and not (folder / 'storage.json').is_symlink(), 'symlink archive')
    value = json.loads((folder / 'storage.json').read_text())
    require(value['schema'] == SCHEMA, 'unknown archive schema')
    return value


def read(folder, name):
    folder = Path(folder); safe(name); value = manifest(folder)
    item = value['files'][name]; path = folder / safe(item['file'])
    require(not path.is_symlink(), 'symlink payload')
    physical = path.read_bytes()
    require(sig_bytes(physical) == item['physical'], 'physical hash differs')
    base = None
    if item['delta']:
        claim = value['base']; safe(claim['name'])
        require(claim['name'] != folder.name, 'self reference')
        base_folder = folder.parent / claim['name']; base_meta = manifest(base_folder)
        require(base_meta['base'] is None and base_meta['world'] == value['world'], 'chained or wrong-world base')
        require(signature(base_folder / 'storage.json') == claim['manifest'], 'base manifest changed')
        require(not base_meta['files'][name]['delta'], 'file delta chain')
        base = read(base_folder, name)
    logical = decode(physical, item['kind'], base)
    require(sig_bytes(logical) == item['logical'], 'logical hash differs')
    return logical


def materialize(folder, output):
    output = Path(output); output.mkdir(exist_ok=False)
    value = manifest(folder)
    for name in value['files']:
        blob = read(folder, name)
        with gzip.open(output / (safe(name) + '.gz'), 'xb', compresslevel=6) as stream:
            stream.write(blob)
    for name, expected in value['metadata'].items():
        path = Path(folder) / safe(name)
        require(not path.is_symlink() and signature(path) == expected, 'retained metadata differs')
        (output / name).write_bytes(path.read_bytes())
    # This is explicitly a restored working manifest, never an original producer.
    production = json.loads((output / 'production.json').read_text())
    production['files'] = {p.name: signature(p) for p in output.iterdir() if p.is_file() and p.name != 'production.json'}
    for name, expected in production['raw_files'].items():
        expected['gzip'] = signature(output / (name + '.gz'))
    production['restored_from_logical_archive'] = dict(storage=signature(Path(folder) / 'storage.json'), original_production=value['metadata']['production.json'])
    (output / 'production.json').write_text(json.dumps(production, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path); parser.add_argument('output', type=Path)
    args = parser.parse_args(); materialize(args.folder, args.output)
