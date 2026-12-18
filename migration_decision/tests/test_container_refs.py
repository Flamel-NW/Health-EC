"""Standalone public reader contracts; no workflow dependencies."""
import gzip
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from container_refs import chunks, signature, normalized_signature


class Tests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name);self.base = self.root / 'base';self.child = self.root / 'child'
        self.base.mkdir();self.child.mkdir();self.name = 'predictions.jsonl.gz'
        self.expected = gzip.compress(b'exact scientific records\n' * 20, mtime=20)
        (self.base / self.name).write_bytes(gzip.compress(b'exact scientific records\n' * 20, mtime=10))
        own = self.root / 'own.gz';own.write_bytes(self.expected)
        self.manifest = dict(schema='t4.3.container-refs.v1', files={self.name: dict(
            base_run='base', base_signature=signature(self.base / self.name),
            original_signature=signature(own), mtime_hex=self.expected[4:8].hex())})
        (self.child / 'container_refs.json').write_text(json.dumps(self.manifest))

    def test_original_gzip_and_raw_are_exact(self):
        restored = b''.join(chunks(self.child, self.name))
        self.assertEqual(restored, self.expected)
        self.assertEqual(gzip.decompress(restored), b'exact scientific records\n' * 20)

    def test_corrupt_base_rejected(self):
        file = self.base / self.name;file.write_bytes(file.read_bytes() + b'x')
        with self.assertRaises(ValueError):list(chunks(self.child, self.name))

    def test_unsafe_reference_rejected(self):
        self.manifest['files'][self.name]['base_run'] = '../outside'
        with self.assertRaises(ValueError):list(chunks(self.child, self.name, manifest=self.manifest))


if __name__ == '__main__':
    unittest.main()
