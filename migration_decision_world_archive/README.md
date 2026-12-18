# Same-world lossless archive

This independent storage layer retains exact logical bytes. It does not run or
change a detector, simulator, decision rule, statistical method, or seed plan.
It uses only Python's standard library and the frozen sibling
`migration_decision_archive/archive.py` ledger parser/inverse.

Each world stores independent compressed frames. A frame contains original bytes
or exact shared records and direct selection indexes. Reading one member does
not depend on another run, another world, or simulation regeneration.
Components retain their original gzip containers; scientific metadata is copied
without modification. Logical and physical SHA-256/size are checked on reading.

Validate an archive:

```sh
python3 -B migration_decision_world_archive/archive.py WORLD_DIRECTORY
```

Restore a member to a new directory:

```sh
python3 -B migration_decision_world_archive/archive.py WORLD_DIRECTORY \
  --member MEMBER_NAME --output NEW_DIRECTORY
```

Restoration explicitly marks the working production manifest and newly generated
gzip identities. It never substitutes regenerated gzip hashes for original
production-container identities. Original producers remain in the archive.
Capacity and scientific eligibility require separate measured campaign receipts.
