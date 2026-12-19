# Paired experiments on redundant reads, temporary caching and migration

From the public repository root use a C++17 compiler, CMake and Python 3.11+
with the standard library. Keep the sibling migration_oracle and
migration_decision directories. For numerical reproduction use the toolchain,
libstdc++ and libm from the campaign receipt.

```bash
cmake -S migration_alternatives -B build/alternatives -DCMAKE_BUILD_TYPE=Release
cmake --build build/alternatives -j1
ctest --test-dir build/alternatives --output-on-failure
build/alternatives/alternatives stress_20pct mixed_adverse 762217004 /tmp/alternatives-grid
python3 -I -B migration_alternatives/verify.py /tmp/alternatives-grid
build/alternatives/oracle stress_20pct mixed_adverse 762217004 /tmp/alternatives-bank
python3 -I -B migration_oracle/verify.py /tmp/alternatives-bank
```

Use fresh output directories. The example is an engineering world. The
standalone grid produces all 23 rules under each budget. For a paired replay,
use the corresponding lock.csv saved with the world. The example below
creates a fixed engineering lock from the grid for demonstration.

```bash
python3 - <<'PY'
import csv
with open('/tmp/alternatives-grid/metrics.csv') as f, open('/tmp/alternatives-lock.csv','x') as out:
    w = csv.writer(out)
    w.writerow(['profile','family','rule','winner'])
    for r in csv.DictReader(f):
        if r['rule'] in ('direct','cache_15','delay_1_15','eager1','eager2',
                          'delay_cache_2_12','eager1_cache','eager2_cache'):
            winner = 'delay_cache' if r['profile']=='tight' else 'eager2_cache'
            w.writerow([r['profile'],r['family'],r['rule'],int(r['family']==winner)])
PY
build/alternatives/alternatives stress_20pct mixed_adverse 762217004 /tmp/alternatives-pair /tmp/alternatives-bank/plans.csv /tmp/alternatives-lock.csv
python3 -I -B migration_alternatives/verify.py /tmp/alternatives-pair /tmp/alternatives-lock.csv /tmp/alternatives-bank
```

Pair the same scene, control and seed. Check the original oracle output first.
The runner replays all 24 schedules for the selected rule and never reads a
validation metric to adapt a schedule. The full campaign selects by mean P99
on independent validation worlds, breaking ties by mean physical bytes, decode
requests, fills and configuration name. Each lock has one representative per
family and one overall winner per resource profile. Empty schedules are legal.

## Read rules and costs

Each request needs four of six responses. Cached data arrive at time zero.
Direct reads request only data. Delayed hedges issue one or two parity reads
after 8, 12, 15 or 20 ms if data are outstanding. Eager hedges issue immediately.
A single parity read uses member 4. The cache-only rule replaces the slowest
data member of the previous stripe visit with parity if it took over 15 or
25 ms and the data are uncached. It does not race the replaced member.
Combinations cache only data reconstructed by winning parity responses.
Tags track the last 64 distinct stripes, refreshed on every access. Tags,
payload and bypass marks reset every 10000 requests.

Each bin starts with 2500 or 20000 extra reads. Hits release credits, and
hedges are truncated at the available balance. Across one million requests
the physical limits are 4250000 and 6000000 blocks, including both ends of
every migration. Each block is 4096 bytes. All issued requests are charged.
There is no simulated CPU delay or copy queueing. Each schedule starts from
the same initial placement. The speed witness minimizes full P99. The cost
witness minimizes physical I/O subject to 101% of the locked no-move P99.
Both include all smaller-budget candidates and the empty schedule.

## Evidence

- input.txt identifies the world and SHA-256 of the little-endian uint32
  stripe stream. windows.csv records each bin of every replay. metrics.csv
  includes full P95 and P99, counts, and SHA-256 of the concatenated per-request
  little-endian uint16 event and binary64 delay pairs. The packed column
  hashes the uint16 events alone. Occupancy is summed over requests in shards.
- Each retained winner's .bin has one little-endian uint16 per request.
  Bits 0–3 mark hits, 4–7 mark reconstructed data, 8–9 count parity reads,
  10–11 count additional reads, 12–14 identify the fourth response.
  Rebuild its latency from the world, active plan and winning member, adding
  the timer for delayed parity. A winning cached member contributes zero.
  All other runs can be replayed from the stored inputs and compared by hash.
- proof.csv records witness IDs, a P99 lower bound, whole and five segment
  exceedance counts, and floors on physical blocks, decodes and cache fills.
  Unmoved stripes allow every attainable cache mask under relaxed throttling.
  Moved stripes may have perfect cache hits on warm tags and zero latency
  on moved members. A multiple-choice knapsack charges each distinct member
  at least once. At least 10001 forced exceedances certify a positive threshold.
  Cost floors grant the largest possible stripe savings up to the move limit.
  The original oracle bound applies only to the original rule.
- The public verifier checks identities, accounting, packed records, witness
  selection and bound arithmetic. Recompute the full proof by running the
  solver again. The C++ tests check all 4416 single-move micro paths. No exact
  optimum is claimed for a full world.
