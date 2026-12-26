# Made-up scans with damaged colour profiles

One synthetic white Polaroid 600 on white (1186 x 1400, 286 dpi), saved as JPEG seven times with a different
ICC block each. The profile is Apple's Display P3 (548 bytes) from the public phone photos, changed as below.

| file | ICC block | `fkcli export FILE --out-dir o --format png` at 2ef09df |
|---|---|---|
| `ok.jpg` | the profile as it is | written |
| `tail8.jpg` | 8 bytes behind the profile, as the phone photos have (#156) | written |
| `v4_odd.jpg` | 549 bytes, header says 549 (version 4, not a multiple of 4) | written |
| `claims_more.jpg` | 548 bytes, header says 10000 | `error [io_write]: Writing PNG failed — Incorrect data in iCCP` |
| `short100.jpg` | the first 100 bytes only | `error [io_write]: Writing PNG failed — ICC profile too short` |
| `garbage600.jpg` | 600 bytes that are no profile, header says 600 | `error [internal]: Verification failed: ICC profile differs` |
| `claims_less_200.jpg` | 548 bytes, header says 200 | `error [internal]: Verification failed: ICC profile differs` |

`--format tif` and `--format jpg` write a file for all seven.
