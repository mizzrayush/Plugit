# Plugit Real-Time DSP Benchmarks

- **Sample Rate:** `48000 Hz` | **Sub-Block Size:** `64 samples` (`kSubBlockSize = 64`)
- **Registered Built-in Nodes:** `604`
- **Workload:** 4,000 sub-blocks (~5.33s real-time audio per flagship showcase)

| Showcase ID | Top-Level Nodes | Tape Steps | Graph Compile (ms) | 5.33s Render (ms) | Single-Core CPU % |
|---|---:|---:|---:|---:|---:|
| `rhythm_808` | 15 | 17 | 0.32 | 97.16 | 1.82% |
| `nacre_reverb` | 8 | 8 | 0.81 | 263.30 | 4.94% |
| `radio_ambient` | 12 | 12 | 3.75 | 123.74 | 2.32% |
| `orbits_planetary` | 8 | 8 | 1.98 | 87.74 | 1.65% |
| `solstice_warm` | 9 | 9 | 5.33 | 159.21 | 2.99% |
| `matrix_dx_8op` | 9 | 10 | 0.38 | 106.05 | 1.99% |
| `westfold_buchla` | 11 | 11 | 0.52 | 146.39 | 2.74% |
| `spectral_glass` | 7 | 7 | 0.08 | 555.30 | 10.41% |

## Offline Audio Render Verification (Phase 7 `plugit-cli render`)

| Showcase ID | Duration (s) | Peak | RMS | Realtime Factor | Status |
|---|---:|---:|---:|---:|---|
| `init_poly` | 0.50 | 0.58 | 0.14 | 95.46x | OK |
| `rhythm_808` | 0.50 | 1.00 | 0.21 | 37.91x | OK |
| `solstice_warm` | 0.50 | 0.17 | 0.07 | 29.78x | OK |

Generated deterministically via `plugit-cli benchmark` + `OfflinePatchRenderer`.
