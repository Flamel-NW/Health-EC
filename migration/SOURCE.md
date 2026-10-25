# Source and model identity

This independent simulator implements the T4.2 engineering protocol. Historical
maintenance sources are read-only and are not linked into this build. Workload,
keyed latency, H/S/D and read decisions are explicit adaptations of the frozen
maintenance runner. Candidate-1 inference is copied from frozen v3/v5/v6/v9
numeric functions; fitting and calibration are not provided here.

| Frozen source | SHA-256 |
|---|---|
| `compare_policies.cpp` | `443345aca082756f8ec03edacc7b28b9e35ffa5f157ee5a07d0790eb593d2483` |
| `workload_generator.cpp` | `cb331d5c129b3ef911ebad44243b275dadc04dc637db513716c538ff66fe8e4a` |
| `read_scheduler.h` | `dd855cdcbce451846970979209224aad400e46d0e8abf2048ed5e11523c7ecd6` |
| `disk_detector_v3.py` | `2676d5590e8fc0a46cf989e1e15ec4bbba04d44f735b4d7c1fdc2fcffa4c022b` |
| `disk_detector_v5.py` | `4b59948366dcbd01a1ae44e8e3946bc4b3c2aec25dbc1cb24979e6ef3e2bce84` |
| `disk_detector_v6.py` | `e5a69ce68cfb2034d8565901fac2be03707171006f5996777888c70fa378cf6b` |
| `disk_detector_v9.py` | `e18b8c35d470bd6b2e74d6510315fcb63ee7cae1aae89b5a4652f07c71383827` |

The bundled model exports select `health_ec/native/1` for each scenario from the
original 1,249,427,479-byte models.json (SHA-256
`33ade61279c756f2d3aab2f04c94be5a7f3c5804d63e601ea582ba6b6155302a`).
Each export contains a source group and signature. Fit seeds 31001–31020 and
calibration seeds 32001–32020 remain unchanged. Training residual arrays are
removed; all inference numbers and support summaries are preserved.

The port supports only contrast_offset/current/mirror_min3/q=.995/h=3 and the
100-bin horizon. OOD inference is preserved; the migration gate rejects OOD.
No claim of detector accuracy or migration effectiveness follows from the port.
