# The shipped 2.0.0 build against the release candidate (rc), pair by pair

Written by `benchmarks/score.py`. Change = shipped sheet lengths / rc sheet lengths - 1, per pair; one container per pair.

| Preset | Pairs | Same bytes | Shipped shorter | Shipped longer | Same length, other bytes | Sheets changed | Change: median | mean | min | max |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| fast | 175 | 175 | 0 | 0 | 0 | 0 | +0.000 % | +0.000 % | +0.000 % | +0.000 % |
| balanced | 175 | 46 | 66 | 62 | 1 | 0 | +0.000 % | +0.028 % | -3.782 % | +6.911 % |
| thorough | 175 | 27 | 74 | 71 | 3 | 0 | +0.000 % | -0.036 % | -2.024 % | +2.208 % |
