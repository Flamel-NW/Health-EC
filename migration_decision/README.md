# Frozen-F migration decision prototype

This standalone C++17/Python-standard-library entry implements the T4.3 design.
The historical `migration/` entry and its models/tests remain unchanged.

From the public repository root:

```bash
cmake -S migration_decision -B build-migration-decision -DCMAKE_BUILD_TYPE=Release
cmake --build build-migration-decision -j2
ctest --test-dir build-migration-decision --output-on-failure
python3 -B build-migration-decision/compare_migration_decisions.py \
  --model migration_decision/models/stress_20pct.json \
  --out /tmp/migration-decision-example \
  --scene stress_20pct --control native --seed 503013 \
  --strategy f_decision --history-window 8 --source-ratio 2 \
  --budget mid --ablation none --component-trace 1
```

Output must be new. The example uses an engineering seed and is not scientific
validation. No new fitting or calibration is provided. Models and numeric F are
byte copies of the accepted native model exports and frozen inference port.

`f_decision` supports W=8/16 and source ratio 1.5/2. The ten named ablations
are `window3`, `stripe_clear`, `no_recent_guard`, `target_mean`,
`highest_H_target`, `history_volume_rank`, `single_only`, `old_D_gate`,
`ungated_source`, and `fixed_tail30`.

For legacy comparisons, use the original strategy names `no_migration`,
`d12_budgeted`, `d2_a005_budgeted`, `d2_a010_budgeted`, and `f_utility`.
Engineering differential tests compare all original logical outputs and F
against the independently built historical binary. New target/guard rules do
not apply to those legacy strategies.

Requests preserve the original 14-byte layout. `components.bin.gz`, when
enabled, adds four data f64 values per request, and a parity-local-id u8 plus
parity f64 only when parity was actually issued. Sources/generations follow
the request stripe and prior successful actions. No unissued latency enters
the policy or this component trace.

`ledger.bin.gz` records each complete bin's distributions, observations/F,
source lineage hash, current read/D masks, visits and legacy estimate inputs.
`candidate_hashes.csv.gz` binds the complete canonical stream, including failed
member gates, legal/shortlisted targets, all considered assignments, signed
mode estimates, ordering, budget skips and selections. All new-policy fields
can be regenerated without a world/GT/latency generator:

```bash
gzip -dc /tmp/migration-decision-example/ledger.bin.gz > /tmp/decision-inputs.bin
build-migration-decision/replay_decisions /tmp/decision-inputs.bin /tmp/decision-replay.json
```

The replay JSON also hashes selected member/source/generation/target identities,
which are compared to the action CSV. Inputs and emitted hashes require their
production SHA256/size checks before replay. Canonical binary format v1 uses
little-endian IEEE754 on the frozen platform; malformed/truncated input is
rejected. SHA256 has known-vector regression tests.

`verify_components` independently reconstructs issued reads, H/S/D, distributions,
quantiles and the full policy from ledger + raw requests + component values. It
does not include `world.h`. Legacy historical gains are recomputed in that audit;
without component values legacy replay audits candidate selection only.

The old `actions.csv` column `tail_gain` is reserved/zero for the new policy;
its `latency_gain_ms` is the modeled per-request mean improvement. Actual modeled
tail/mean improvements under both couplings, cutoff and forecast visits are in
`utility.csv.gz`. They are predictions, not causal action outcomes. Counter
units differ: member checks are per shard/bin, component checks per stripe/bin,
assignment checks per group/target tuple, and selection skips per candidate group.
The full input ledger permits all concurrent predicates to be reconstructed.

Migration changes layouts immediately. Payload and copy I/O are counted but
do not add foreground delay. Neither the two synthetic couplings nor positive
estimated gains guarantee global P99 improvements, robustness to every
correlation structure, or real-world I/O gains. Engineering completion and
scientific effectiveness are reported separately.

Engineering archives may store requests as a direct same-world XOR against the
single `no_migration` run. `request_storage.json` binds the world, kernel, base
descriptor, physical containers and both logical SHA256 values. Delta chains
are rejected. Restore with the standalone standard-library reader:

```bash
python3 -B migration_decision/restore_requests.py /path/to/run /tmp/restored-requests.bin
```

Restoration checks all bytes before successful completion. Failed restoration
leaves its new partial output for inspection. `production.json` records the
intermediate producer gzip; after verified archival that container is retired
and `engineering_seal.json` binds the actual retained archive. The original raw
logical SHA remains unchanged. Audits of production happen before archival.
