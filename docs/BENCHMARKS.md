# Plugit Real-Time DSP Benchmarks

- **Sample Rate:** `48000 Hz` | **Sub-Block Size:** `64 samples` (`kSubBlockSize = 64`)
- **Registered Built-in Nodes:** `599`
- **Workload:** 4,000 sub-blocks (~5.33s real-time audio per flagship showcase)

| Showcase ID | Top-Level Nodes | Tape Steps | Graph Compile (ms) | 5.33s Render (ms) | Single-Core CPU % |
|---|---:|---:|---:|---:|---:|
| `rhythm_808` | 12 | 15 | 0.66 | 43.99 | 0.82% |
| `nacre_reverb` | 8 | 8 | 1.09 | 354.50 | 6.65% |
| `radio_ambient` | 9 | 9 | 3.82 | 95.92 | 1.80% |
| `orbits_planetary` | 7 | 7 | 0.99 | 63.99 | 1.20% |
| `solstice_warm` | 9 | 9 | 3.58 | 107.94 | 2.02% |
| `matrix_dx_8op` | 9 | 9 | 0.39 | 79.90 | 1.50% |
| `westfold_buchla` | 10 | 10 | 0.16 | 114.31 | 2.14% |
| `spectral_glass` | 7 | 7 | 0.05 | 414.44 | 7.77% |

Generated deterministically via `plugit-cli benchmark`.
