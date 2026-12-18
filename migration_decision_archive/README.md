# T4.3 logical archives

`archive.py` is a standalone Python standard library reader for the new T4.3.4
physical representation. It never imports the detector, policy or generator.

Restore one run to a **new** directory:

```sh
python3 -B migration_decision_archive/archive.py /absolute/archive/run /absolute/new-output
```

Keep the same-world `no_migration` sibling beside each dependent run. A delta
cannot refer to another delta, another world, itself, a symlink or a parent path.
Both physical payload and restored logical bytes must match SHA-256 and size.
Every double and every original record is restored exactly. The ledger codec
only transposes serialization fields; it performs no scientific computation.

`production.json` in the archive remains the original producer record. Its gzip
signatures identify intermediate containers. The current representation is bound
by `storage.json` and `seal.json`. Restored gzip containers may have different
headers; the restored working manifest explicitly records this transformation
and preserves the original producer signature. Do not present it as an original
production manifest. Old T4.3.3 artifacts and original scientific sources remain
unchanged.
