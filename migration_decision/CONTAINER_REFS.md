# Exact gzip container references

The engineering archive can share identical compressed prediction/observation
bodies between runs. A `container_refs.json` binds a direct physical base, its
SHA256/size, the original four gzip mtime bytes and the original container SHA.
Only gzip header mtime bytes differ. No decompression/recompression, precision
change, sampling or detector change is involved. Each original compressed byte,
including its production-time header, is recoverable.

References are direct siblings within the same campaign `runs` directory.
Chains, self references, unsafe paths, symlinks and SHA mismatches are rejected.
The producer manifest and original engineering seal keep their original meaning.
References share storage; run identities and statistical sample counts remain
separate. Sharing does not imply independent worlds or scientific effectiveness.

Restore a missing gzip container to a new output path:

```bash
python3 -B migration_decision/container_refs.py /path/to/runs/RUN \
  predictions.jsonl.gz /tmp/original-predictions.jsonl.gz
```

The standard-library reader checks the entire base and restored stream before
successful completion. Failed restoration retains the new partial output.
Then use ordinary gzip readers for the restored container. Validate the
reference-manifest provenance against its archival receipt before consuming it.

Run the standalone reader checks from the public repository root:

```bash
python3 -B migration_decision/tests/test_container_refs.py
```
