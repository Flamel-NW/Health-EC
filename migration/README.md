# Closed-loop shard migration simulator

Independent C++17/Python 3.10+ entry; CMake >=3.16. It simulates first-k reads,
policy-local layout changes and migration I/O accounting. It does not execute
Reed–Solomon encoding, real copies, queues or concurrent storage I/O.

From the repository root:

```sh
cmake -S migration -B build-migration -DCMAKE_BUILD_TYPE=Release
cmake --build build-migration -j2
ctest --test-dir build-migration --output-on-failure
build-migration/compare_migration_policies \
  --model migration/models/stress_20pct.json --scene stress_20pct \
  --control native --seed 403013 --strategy f_utility \
  --lookback 3 --tau 30 --budget mid --out /tmp/migration-example
```

Output must not already exist. Seeds in this example are engineering seeds;
repeating them does not create independent scientific evidence. Model fixtures
must be explicitly labeled `engineering_fixture` and cannot replace frozen
models in formal comparisons.

At each completed bin the kernel emits only disk count/mean. Python returns
frozen F decisions before the next request. Policy code holds observations and
up to three bins of issued request history; it has no world/schedule interface.
Targets use current observed H and mean latency. Single and same-stripe pair
utilities are recomputed with the issued pattern held fixed. Budgets count
successful shards, and pairs are atomic. No migration occurs at bin 99.

Budget `(per-bin shards, round shards)` is low `(1,64)`, mid `(4,256)`, high
`(16,1024)`, with 4096-byte shards. Unused per-bin allowance expires. The main
`f_utility` gate requires ready/confirmed/non-OOD F and five current-generation
reads. The old D baselines and four ablations are selectable via `--help`.
All policies use the same keyed exogenous latency and Zipf request stream.
`hotspot_shift` changes stripe identity at bin 50 while retaining exogenous rank
weights; AR innovations use the documented fixed salt in `world.h`.

Each output contains metrics, disk observations, F predictions, action evidence,
rejection counters, fixed opportunities, policy-local event diagnostics, model
identity and production SHA-256/size receipts. A compressed raw request stream
uses little-endian `<IdBB>` records: stripe u32, completion f64, issued parity u8,
decode u8; record order is request index. Other CSV raw bytes are also compressed
losslessly with original hashes retained. Metrics distinguish fixed-cohort recall,
net positive exposures, action false positives and policy-local event counts.
Migration bytes are separate from simulated read latency.

This is an engineering implementation. Frozen model provenance is in
[SOURCE.md](SOURCE.md); formal independent validation/test are separate work.
