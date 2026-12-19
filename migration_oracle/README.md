# Offline bounds on permanent data-shard migration

Build from the public repository root with CMake, a C++17 compiler and Python
3.11+ (standard library). The directory includes the existing sibling
`migration_decision` headers without changing the historical kernel.

```bash
cmake -S migration_oracle -B build/oracle -DCMAKE_BUILD_TYPE=Release
cmake --build build/oracle -j1
ctest --test-dir build/oracle --output-on-failure
build/oracle/micro overlap_4pct 761217001
build/oracle/oracle stress_20pct native 761218003 /tmp/health-ec-offline-example
python3 -B migration_oracle/verify.py /tmp/health-ec-offline-example
```

Use a new output directory. These examples are engineering inputs. The simulator
accepts the three scenes `realistic_2pct`, `overlap_4pct`, `stress_20pct` and
controls `native`, `healthy`, `hotspot_shift`, `target_degrades`, `mixed_adverse`.
Reproduce numerical values with the recorded GCC/libstdc++ and libm versions.
A full world has 100 disks, 5000 stripes and 100 bins of 10000 requests.

Each schedule starts from the same cyclic placement and workload. At most two
data members per stripe move together after a bin, to distinct disks outside
that stripe. A moved member skips the next boundary. The next request sees
its new disk and reset scores. Each run updates shared disk health from its
own issued reads. Copies cost 4096 bytes at each end and incur no simulated
foreground queueing delay. The decision maker knows future samples and may
move before a slowdown. These are offline finite-world comparisons.

## Outputs

- `candidates.csv` records the baseline `none` and eight candidate schedules
  at each budget. IDs 0/1, 2/3, 4/5 and 6/7 use baseline P99, 95% of that P99,
  18 and 17 ms respectively. Odd IDs triple the weight of baseline requests
  exceeding the cutoff. For each suffix the search ranks original data members
  by positive excess-count reduction across the 94 outside disks. Each member
  is moved at most once in this restricted set of witnesses. Plans are in
  `plans.csv` with zero-based bin and global shard IDs. `pre_onset_or_never`
  counts source actions before the first positive bin, including sources that
  never degrade. No detector gates are applied.
- `summary.csv` reports budgets (1,64), (4,256), (16,1024) in members per bin
  and per run. A larger budget can retain a smaller witness or do nothing.
  `lower_ms <= optimum P99 <= feasible_ms`. `achieved` and `upper` bound
  relative improvement over no migration. Their difference is the optimization
  gap. P99 uses linear interpolation at zero-based position .99(N-1).
- `none.bin`, `low.bin`, `mid.bin`, `high.bin` store complete request streams
  in little-endian `<IdBB` format (stripe, milliseconds, parity issued, decode).
  Each is checked in memory by a second read loop. The Python verifier also
  checks the exported bytes, schedule constraints, quantiles, selection,
  accounting and certificate arithmetic. To regenerate the certificate itself,
  rerun the solver on identical inputs in a new directory.

## Bound and exact check

For each threshold, untouched stripes use an upper envelope on each slowness
score. A parity request is allowed if any envelope exceeds the trigger. Both
parities are considered because the disk health order can change. For touched
stripes each distinct moved member is optimistically assigned zero latency,
and the faster parity is always available after bin zero. For each stripe the
16 possible sets of moved data members give a minimum number of forced misses
at each cost. A multiple-choice knapsack minimizes total forced misses subject
to cumulative budget. The maximum of the whole-run bound and the sum of five
separately relaxed segment bounds remains valid. A positive certificate at
threshold z needs at least N-floor(.99(N-1)) forced misses. The 0.01 ms
binary search grid controls discretization only. The relaxation can be loose.

The micro program tests eight disks (0–3, 96–99), three stripes, five bins of
40 reads at simulator epochs 0, 30, 45, 60, 75. It compares prefix
branch-and-bound with enumeration of legal action subsets and full reference
replay. Each CSV line contains scene, seed, bin/round caps, baseline, optimal,
enumerated and certified lower latencies, exhaustive schedule count, unpruned
leaves, pruned prefixes, moved members, forced and exact minimum miss counts
at 15, 20 and 30 ms, and a semicolon-separated bin/shard/destination plan.
Exactness applies to those small instances only.
