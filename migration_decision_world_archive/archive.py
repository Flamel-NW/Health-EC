"""Lossless same-world record pools. Standard library; no simulation dependency."""
import argparse
import gzip
import hashlib
import importlib.util
import io
import json
import lzma
import os
from pathlib import Path
import struct
import zlib

SCHEMA = 't4.3.world-pack.v1'
MAGIC = b'HECWPOOL1\n'
MAX_FRAME = 32 * 1024 ** 2
MAX_FILE = 128 * 1024 ** 2
MAX_PART = 4 * 1024 ** 2
MISSING = 0xffffffff
_spec = importlib.util.spec_from_file_location('frozen_logical_ledger', Path(__file__).resolve().parents[1] / 'migration_decision_archive/archive.py')
ledger = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ledger)


def require(value, message):
    if not value:
        raise ValueError(message)


def safe(name):
    require(isinstance(name, str) and 0 < len(name) <= 240 and Path(name).name == name and name not in ('.', '..'), 'unsafe archive name')
    return name


def signature(path):
    h = hashlib.sha256(); size = 0
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 ** 2), b''):
            h.update(block); size += len(block)
    return dict(sha256=h.hexdigest(), size=size)


def exact(stream, count):
    require(0 <= count <= MAX_FRAME, 'record length exceeds bound')
    block = stream.read(count)
    require(len(block) == count, 'truncated archive')
    return block


def ledger_parts(stream):
    header, stripes, modern = ledger.ledger_header(stream)
    yield header
    for bin_index in range(100):
        prefix = exact(stream, 4)
        require(struct.unpack('<I', prefix)[0] == bin_index, 'ledger bin differs')
        count = exact(stream, 4); size = struct.unpack('<I', count)[0]
        require(size == 64, 'layout hash length differs')
        yield prefix + count + exact(stream, size + 8)
        yield exact(stream, 171 * 100)
        visits = bytearray(); sm = bytearray(); dm = bytearray(); values = bytearray(); support = bytearray()
        for _ in range(stripes):
            visits.extend(exact(stream, 4)); a, b = exact(stream, 2)
            require(a < 16 and b < 16, 'invalid stripe masks')
            sm.append(a); dm.append(b)
            for member in range(4):
                values.extend(exact(stream, 8) if b & (1 << member) else bytes(8))
            support.extend(exact(stream, 8) if not modern else bytes(8))
        yield bytes(visits + sm + dm + values + support)
        item = bytearray(exact(stream, 4)); count = struct.unpack('<I', item)[0]
        require(count <= stripes * 10, 'candidate count exceeds bound')
        for _ in range(count):
            prefix = exact(stream, 5); n = prefix[-1]
            require(n in (1, 2), 'candidate size differs')
            item.extend(prefix); item.extend(exact(stream, 16 * n + 24))
        yield bytes(item)
    require(not stream.read(1), 'trailing ledger bytes')


def parts(stream, kind):
    if kind == 'ledger':
        yield from ledger_parts(stream)
    elif kind in ('predictions', 'observations'):
        if kind == 'observations':
            yield stream.readline()
        while True:
            lines = [stream.readline() for _ in range(100)]
            blob = b''.join(lines)
            if not blob:
                break
            require(len(blob) <= MAX_PART, 'line group exceeds bound')
            yield blob
    else:
        size = 14 * 4096 if kind == 'requests' else 65536
        require(kind in ('requests', 'blocks'), 'unknown logical kind')
        while blob := stream.read(size):
            require(kind != 'requests' or len(blob) % 14 == 0, 'partial request record')
            yield blob


def lengths(values):
    return struct.pack('<' + 'I' * len(values), *(MISSING if v is None else len(v) for v in values))


def literal(values):
    return struct.pack('<H', len(values)) + lengths(values) + b''.join(v for v in values if v is not None)


def pool(values, width):
    cells = (max((len(v) for v in values if v is not None), default=0) + width - 1) // width
    padded = [(v or b'').ljust(cells * width, b'\0') for v in values]
    counts = bytearray(); records = bytearray(); selectors = [bytearray() for _ in values]
    for start in range(0, cells * width, width):
        seen = {}
        for row, blob in enumerate(padded):
            value = blob[start:start + width]; index = seen.get(value)
            if index is None:
                index = len(seen); seen[value] = index; records.extend(value)
            selectors[row].append(index)
        counts.append(len(seen))
    planes = b''.join(records[i::width] for i in range(width))
    return struct.pack('<HHII', len(values), width, cells, sum(counts)) + lengths(values) + counts + planes + b''.join(selectors)


def unpack_literal(blob, selected=None):
    stream = io.BytesIO(blob); n, = struct.unpack('<H', exact(stream, 2))
    require(0 < n <= 65, 'invalid member count')
    require(selected is None or 0 <= selected < n, 'member index exceeds frame')
    sizes = struct.unpack('<' + 'I' * n, exact(stream, 4 * n)); result = []
    for row, size in enumerate(sizes):
        require(size == MISSING or size <= MAX_PART, 'literal part exceeds bound')
        value = None if size == MISSING else exact(stream, size)
        if selected is None or row == selected:
            result.append(value)
    require(not stream.read(1), 'trailing literal bytes')
    return result


def unpack_pool(blob, selected=None):
    stream = io.BytesIO(blob); n, width, cells, unique = struct.unpack('<HHII', exact(stream, 12))
    require(0 < n <= 65 and width in (8, 14) and cells * width <= MAX_PART and unique <= cells * n, 'invalid pool shape')
    require(selected is None or 0 <= selected < n, 'member index exceeds frame')
    sizes = struct.unpack('<' + 'I' * n, exact(stream, 4 * n))
    require(all(v == MISSING or v <= cells * width for v in sizes), 'invalid pool part length')
    counts = exact(stream, cells)
    require(sum(counts) == unique and all(0 < x <= n for x in counts), 'invalid unique counts')
    planes = exact(stream, width * unique); records = bytearray(len(planes))
    for column in range(width):
        records[column::width] = planes[column * unique:(column + 1) * unique]
    selectors = exact(stream, n * cells); require(not stream.read(1), 'trailing pool bytes')
    outputs = []; chosen = range(n) if selected is None else (selected,)
    for row in chosen:
        out = bytearray(); offset = 0
        for pos, count in enumerate(counts):
            index = selectors[row * cells + pos]; require(index < count, 'invalid record selector')
            start = (offset + index) * width; out.extend(records[start:start + width]); offset += count
        size = sizes[row]
        require(not any(out[0 if size == MISSING else size:]), 'nonzero pool padding')
        outputs.append(None if size == MISSING else bytes(out[:size]))
    return outputs


def encode_frame(values, kind):
    require(0 < len(values) <= 65 and all(v is None or len(v) <= MAX_PART for v in values), 'invalid frame members')
    forms = [(2, literal(values))]
    if kind in ('ledger', 'requests'):
        forms.append((0, pool(values, 14 if kind == 'requests' else 8)))
    best = None
    for form, raw in forms:
        require(len(raw) <= MAX_FRAME, 'normalized frame exceeds bound')
        for mode, encoded in ((form, zlib.compress(raw, 6)), (form + 1, lzma.compress(raw, preset=6))):
            candidate = (len(encoded), mode, len(raw), encoded)
            if best is None or candidate[0] < best[0]:
                best = candidate
    size, mode, raw_size, encoded = best
    return struct.pack('<BII', mode, size, raw_size) + encoded


def decode_frame(mode, raw_size, encoded, selected=None):
    require(mode in range(4) and 0 <= raw_size <= MAX_FRAME, 'invalid frame envelope')
    if mode % 2:
        d = lzma.LZMADecompressor(memlimit=192 * 1024 ** 2); raw = d.decompress(encoded, max_length=MAX_FRAME + 1)
        require(d.eof and not d.unused_data, 'truncated or concatenated XZ frame')
    else:
        d = zlib.decompressobj(); raw = d.decompress(encoded, MAX_FRAME + 1)
        require(d.eof and not d.unused_data and not d.unconsumed_tail, 'truncated or concatenated zlib frame')
    require(len(raw) == raw_size <= MAX_FRAME, 'decoded frame length differs')
    return unpack_pool(raw, selected) if mode < 2 else unpack_literal(raw, selected)


def frames(path, selected=None):
    with Path(path).open('rb') as stream:
        require(exact(stream, len(MAGIC)) == MAGIC, 'unknown pool schema')
        while True:
            mode, size, raw_size = struct.unpack('<BII', exact(stream, 9))
            if mode == 255:
                require(size == raw_size == 0 and not stream.read(1), 'trailing pool payload')
                return
            require(0 < size <= MAX_FRAME, 'compressed frame exceeds bound')
            yield decode_frame(mode, raw_size, exact(stream, size), selected)


class Restore:
    def __init__(self, kind):
        self.kind = kind; self.count = 0; self.header = None

    def consume(self, part):
        if self.kind != 'ledger':
            self.count += 1; return part
        index = self.count; self.count += 1
        if index == 0:
            self.header = part
            _, self.stripes, self.modern = ledger.ledger_header(io.BytesIO(part))
            return part
        require(index <= 400, 'too many ledger parts')
        if (index - 1) % 4 != 2:
            return part
        # Delegate the exact stripe inverse to the frozen standalone reader.
        iterator = ledger.restore_ledger(iter((self.header, b'', b'', part)))
        next(iterator); next(iterator); next(iterator)
        return next(iterator)

    def finish(self):
        require(self.kind != 'ledger' or self.count == 401, 'incomplete ledger')


def write_pack(path, streams, kind, logical):
    path = Path(path); require(not path.exists() and 0 < len(streams) <= 65, 'pool already exists or wrong members')
    iters = [iter(parts(s, kind)) for s in streams]; count = 0
    with path.open('xb') as out:
        out.write(MAGIC)
        while True:
            values = [next(it, None) for it in iters]
            if all(v is None for v in values):
                break
            out.write(encode_frame(values, kind)); count += 1
            require(out.tell() <= MAX_FILE, 'physical payload exceeds limit')
        out.write(struct.pack('<BII', 255, 0, 0))
        require(out.tell() <= MAX_FILE, 'physical payload exceeds limit')
        out.flush(); os.fsync(out.fileno())
    entry = dict(kind=kind, logical=logical, physical=signature(path), frames=count)
    verify_pack(path, entry)
    return entry


def verify_pack(path, entry):
    require(signature(path) == entry['physical'], 'pool physical signature differs')
    n = len(entry['logical']); states = [Restore(entry['kind']) for _ in range(n)]
    digests = [hashlib.sha256() for _ in range(n)]; sizes = [0] * n; ended = [False] * n; count = 0
    for values in frames(path):
        require(len(values) == n, 'pool member count differs'); count += 1
        for row, value in enumerate(values):
            if value is None:
                ended[row] = True; continue
            require(not ended[row], 'member restarted after end')
            raw = states[row].consume(value); digests[row].update(raw); sizes[row] += len(raw)
            require(sizes[row] <= MAX_FILE, 'restored logical file exceeds limit')
    require(count == entry['frames'], 'pool frame count differs')
    for state, digest, size, expected in zip(states, digests, sizes, entry['logical']):
        state.finish(); require(dict(sha256=digest.hexdigest(), size=size) == expected, 'restored logical signature differs')


class Archive:
    def __init__(self, folder):
        self.folder = Path(folder); require(not self.folder.is_symlink(), 'symlink archive')
        self.value = json.loads(self.path('storage.json').read_text())
        seal_path = self.path('seal.json')
        if seal_path.exists():
            seal = json.loads(seal_path.read_text())
            require(seal['schema'] == 't4.3.world-seal.v1' and seal['pass_'] and seal['all_logical_members_restored'], 'unqualified world seal')
            require(signature(self.path('storage.json')) == seal['files']['storage.json'], 'world manifest changed after sealing')
        require(self.value['schema'] == SCHEMA and 0 < len(self.value['members']) <= 65, 'unknown world archive')
        self.members = self.value['members']; require(len(set(self.members)) == len(self.members), 'duplicate members')
        require(set(self.value['runs']) == set(self.members), 'metadata member set differs')
        for name in self.members:
            safe(name)

    def path(self, name):
        p = self.folder / safe(name); require(not p.is_symlink(), 'symlink payload'); return p

    def metadata_path(self, member, name):
        safe(member); safe(name); p = self.folder / 'runs' / member / name
        require(not (self.folder / 'runs').is_symlink() and not p.parent.is_symlink() and not p.is_symlink(), 'symlink metadata')
        return p

    def chunks(self, member, name):
        index = self.members.index(safe(member)); safe(name)
        if name == 'components.bin':
            component = self.value['runs'][member]['component']; p = self.metadata_path(member, component['file'])
            require(signature(p) == component['physical'], 'component container differs')
            h = hashlib.sha256(); size = 0
            with gzip.open(p, 'rb') as stream:
                while blob := stream.read(65536):
                    h.update(blob); size += len(blob); require(size <= MAX_FILE, 'component exceeds limit'); yield blob
            require(dict(sha256=h.hexdigest(), size=size) == component['logical'], 'component raw differs')
            return
        entry = self.value['files'][name]; p = self.path(entry['file'])
        require(signature(p) == entry['physical'], 'pool physical signature differs')
        state = Restore(entry['kind']); digest = hashlib.sha256(); size = 0; ended = False; count = 0
        for values in frames(p, index):
            count += 1; value = values[0]
            if value is None:
                ended = True; continue
            require(not ended, 'member restarted after end')
            blob = state.consume(value); size += len(blob); digest.update(blob)
            require(size <= MAX_FILE, 'logical file exceeds limit'); yield blob
        state.finish()
        require(count == entry['frames'] and dict(sha256=digest.hexdigest(), size=size) == entry['logical'][index], 'restored member differs')

    def verify(self):
        for name, entry in self.value['files'].items():
            require(len(entry['logical']) == len(self.members), 'logical member count differs')
            verify_pack(self.path(entry['file']), entry)
        for member, value in self.value['runs'].items():
            require(member in self.members, 'unknown metadata member')
            for name, expected in value['metadata'].items():
                require(signature(self.metadata_path(member, name)) == expected, 'metadata signature differs')
            if value.get('component'):
                for _ in self.chunks(member, 'components.bin'):
                    pass

    def materialize(self, member, output):
        output = Path(output); output.mkdir(exist_ok=False); value = self.value['runs'][member]
        names = list(self.value['files']) + (['components.bin'] if value.get('component') else [])
        for name in names:
            with gzip.open(output / (safe(name) + '.gz'), 'xb', compresslevel=6) as out:
                for block in self.chunks(member, name):
                    out.write(block)
        for name, expected in value['metadata'].items():
            p = self.metadata_path(member, name); require(signature(p) == expected, 'metadata changed')
            (output / safe(name)).write_bytes(p.read_bytes())
        production = json.loads((output / 'production.json').read_text())
        production['files'] = {p.name:signature(p) for p in output.iterdir() if p.is_file() and p.name != 'production.json'}
        for name, item in production['raw_files'].items():
            item['gzip'] = signature(output / (name + '.gz'))
        production['restored_from_logical_archive'] = dict(world_storage=signature(self.path('storage.json')), member=member,
                                                         original_production=value['metadata']['production.json'])
        (output / 'production.json').write_text(json.dumps(production, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path); parser.add_argument('--member'); parser.add_argument('--output', type=Path)
    args = parser.parse_args(); archive = Archive(args.folder)
    if args.member:
        archive.materialize(args.member, args.output)
    else:
        archive.verify()
