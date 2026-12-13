# dunnock against the six rivals

Written by `benchmarks/score.py`. Rules: see the script's docstring. Inputs and their sha256 at the end.

## Summary

| Preset (level) | Set | Wins per seed | Robust wins | Won on every seed | Gap to best rival, median (mean) | Seconds raw | Seconds normalized | Runs over the level (raw / normalized) |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| fast (10 s) | public | 20/18/17/18/19 | 19 of 23 | 15 | -0.88 % (-1.93 %) | median 8.23 s, max 13.46 s, min 2.82 s | median 7.73 s, max 13.00 s, min 2.90 s | 27 / 18 of 115 |
| balanced (60 s) | public | 16/20/17/18/17 | 18 of 23 | 13 | -0.79 % (-1.35 %) | median 49.25 s, max 92.17 s, min 38.32 s | median 45.09 s, max 82.90 s, min 36.51 s | 15 / 9 of 115 |
| thorough (600 s) | public | 19/20/18/20/17 | 20 of 23 | 11 | -0.58 % (-1.96 %) | median 553.23 s, max 828.44 s, min 389.60 s | median 511.89 s, max 781.30 s, min 352.29 s | 30 / 16 of 115 |
| fast (10 s) | held-out | 11/9/12/12/10 | 12 of 12 | 8 | -1.45 % (-1.55 %) | median 10.21 s, max 13.46 s, min 5.08 s | median 9.61 s, max 13.87 s, min 4.74 s | 32 / 24 of 60 |
| balanced (60 s) | held-out | 11/11/11/11/12 | 12 of 12 | 9 | -1.22 % (-1.25 %) | median 49.21 s, max 71.82 s, min 31.46 s | median 47.98 s, max 57.16 s, min 27.17 s | 7 / 0 of 60 |
| thorough (600 s) | held-out | 9/7/11/9/8 | 8 of 12 | 6 | -0.39 % (-0.48 %) | median 590.01 s, max 777.47 s, min 412.16 s | median 527.21 s, max 723.55 s, min 354.38 s | 29 / 19 of 60 |

## Per rival

Robust wins against the rival's best run and its median run; gap = median over the cases of the mean gap over the seeds.

| Preset | Set | Rival | Cases | Robust wins vs best run | Gap vs best run, median (mean) | Robust wins vs median run | Gap vs median run, median |
| --- | --- | --- | --- | --- | --- | --- | --- |
| fast | public | packingsolver | 22 | 20 | -2.51 % (-3.89 %) | 20 | -2.51 % |
| fast | public | sparrow | 13 | 11 | -0.74 % (-0.86 %) | 12 | -1.69 % |
| fast | public | ironnest | 18 | 17 | -15.90 % (-13.58 %) | 18 | -18.20 % |
| fast | public | deepnest | 14 | 14 | -10.97 % (-11.56 %) | 14 | -13.41 % |
| fast | public | svgnest | 8 | 8 | -14.99 % (-14.73 %) | 8 | -18.19 % |
| fast | public | libnest2d | 23 | 23 | -16.77 % (-18.35 %) | 23 | -29.89 % |
| balanced | public | packingsolver | 22 | 20 | -1.26 % (-1.48 %) | 20 | -1.26 % |
| balanced | public | sparrow | 13 | 9 | -0.46 % (-0.65 %) | 13 | -1.74 % |
| balanced | public | ironnest | 17 | 17 | -11.97 % (-13.56 %) | 17 | -17.72 % |
| balanced | public | deepnest | 16 | 16 | -8.91 % (-10.55 %) | 16 | -9.60 % |
| balanced | public | svgnest | 12 | 12 | -11.49 % (-12.97 %) | 12 | -15.39 % |
| balanced | public | libnest2d | 23 | 23 | -17.52 % (-19.94 %) | 23 | -30.52 % |
| thorough | public | packingsolver | 21 | 21 | -0.80 % (-1.18 %) | 21 | -0.80 % |
| thorough | public | sparrow | 13 | 10 | -0.54 % (-0.62 %) | 13 | -1.31 % |
| thorough | public | ironnest | 18 | 18 | -12.55 % (-13.42 %) | 18 | -14.65 % |
| thorough | public | deepnest | 22 | 22 | -9.42 % (-9.92 %) | 22 | -10.22 % |
| thorough | public | svgnest | 14 | 14 | -11.25 % (-12.17 %) | 14 | -12.07 % |
| thorough | public | libnest2d | 23 | 23 | -18.03 % (-21.31 %) | 23 | -31.62 % |
| fast | held-out | packingsolver | 12 | 12 | -2.49 % (-2.13 %) | 12 | -2.49 % |
| fast | held-out | sparrow | 12 | 12 | -1.69 % (-2.27 %) | 12 | -2.62 % |
| fast | held-out | ironnest | 12 | 12 | -23.60 % (-23.58 %) | 12 | -25.34 % |
| fast | held-out | deepnest | 12 | 12 | -12.98 % (-15.13 %) | 12 | -15.31 % |
| fast | held-out | svgnest | 6 | 6 | -19.60 % (-19.13 %) | 6 | -22.03 % |
| fast | held-out | libnest2d | 12 | 12 | -20.55 % (-22.72 %) | 12 | -32.52 % |
| balanced | held-out | packingsolver | 12 | 12 | -1.41 % (-1.79 %) | 12 | -1.41 % |
| balanced | held-out | sparrow | 12 | 12 | -1.85 % (-1.90 %) | 12 | -2.36 % |
| balanced | held-out | ironnest | 12 | 12 | -19.87 % (-21.56 %) | 12 | -21.95 % |
| balanced | held-out | deepnest | 12 | 12 | -12.45 % (-13.64 %) | 12 | -13.61 % |
| balanced | held-out | svgnest | 12 | 12 | -15.67 % (-16.66 %) | 12 | -16.94 % |
| balanced | held-out | libnest2d | 12 | 12 | -22.39 % (-24.52 %) | 12 | -34.05 % |
| thorough | held-out | packingsolver | 12 | 9 | -0.66 % (-0.71 %) | 9 | -0.66 % |
| thorough | held-out | sparrow | 12 | 11 | -1.64 % (-1.40 %) | 12 | -2.41 % |
| thorough | held-out | ironnest | 12 | 12 | -19.92 % (-22.16 %) | 12 | -22.32 % |
| thorough | held-out | deepnest | 12 | 12 | -11.83 % (-12.65 %) | 12 | -12.52 % |
| thorough | held-out | svgnest | 12 | 12 | -13.52 % (-14.94 %) | 12 | -14.87 % |
| thorough | held-out | libnest2d | 12 | 12 | -24.16 % (-25.92 %) | 12 | -35.30 % |

## One sheet and more sheets

| Preset | Set | One-sheet cases: gap median (mean), n | More-sheet cases: gap median (mean), n |
| --- | --- | --- | --- |
| fast | public | -0.27 % (-0.63 %), 13 | -3.66 % (-3.61 %), 10 |
| balanced | public | -0.21 % (-0.47 %), 13 | -1.77 % (-2.50 %), 10 |
| thorough | public | -0.34 % (-0.44 %), 13 | -1.64 % (-3.94 %), 10 |
| fast | held-out | -1.45 % (-1.55 %), 12 | n/a |
| balanced | held-out | -1.22 % (-1.25 %), 12 | n/a |
| thorough | held-out | -0.39 % (-0.48 %), 12 | n/a |

## Not won robustly (mean gap to the best rival, %)

- fast, public: albano +0.001, blaz1 +0.387, mao +0.004, gardeyn9 +2.477
- balanced, public: dagli +0.216, jakobs1 -0.698, shapes1 +0.036, gardeyn4 +0.179, gardeyn9 +0.046
- thorough, public: jakobs1 +0.036, shirts +0.018, gardeyn1 -0.006
- fast, held-out: none
- balanced, held-out: none
- thorough, held-out: han +0.708, poly2a +0.184, poly2b -0.189, poly4b +0.462

## Faults, errors and missing rows

- fast, public: none
- balanced, public: none
- thorough, public: none
- fast, held-out: none
- balanced, held-out: none
- thorough, held-out: none

## Other measures

| Preset | Set | CPU seconds | Peak RSS MB |
| --- | --- | --- | --- |
| fast | public | median 8.50 s, max 13.64 s, min 3.13 s | median 145.6, max 420.4 |
| balanced | public | median 48.87 s, max 90.93 s, min 38.09 s | median 145.5, max 561.4 |
| thorough | public | median 544.82 s, max 815.77 s, min 383.81 s | median 145.6, max 772.7 |
| fast | held-out | median 10.49 s, max 13.65 s, min 5.38 s | median 145.5, max 145.7 |
| balanced | held-out | median 48.70 s, max 70.97 s, min 31.32 s | median 145.5, max 145.7 |
| thorough | held-out | median 580.83 s, max 765.74 s, min 405.85 s | median 145.5, max 158.0 |

## Inputs

| File | sha256 |
| --- | --- |
| `rivals/heldout-600.jsonl` | `fd8294d8a4bb9556022ca0e365b7ac88684fc048162432462b5f7a75200a08c1` |
| `rivals/heldout.jsonl` | `7786bd26fb17e86bdb0aeefed6ff62fad54635caf0c3bf2f3492a5b5c3f79b06` |
| `rivals/more-heldout.jsonl` | `ba029c7da9d5b51e5b8c129639bd2a89a5ebd045f0e39063f3ae17cc14487a69` |
| `rivals/more.jsonl` | `195f60ddf2c555eb1a654abd7e61e815d2613306251d3fe9317a117dcac86f8b` |
| `rivals/public.jsonl` | `ad70357f557ec6a7694406017e6514108fb7547a95fcf47ec821a7db10d41f28` |
| `rows/release-balanced-s0-heldout.jsonl` | `ad3ac26ab66c383b9fc02ab29df0f423efb6d518d38b40f455f85a52ae8c4a18` |
| `rows/release-balanced-s0.jsonl` | `0b0b35b69184421a48c31ccefde22dfb0c5708545430f3b543831d125ab7510e` |
| `rows/release-balanced-s1-heldout.jsonl` | `60675d50f97fd80663d996269adfe0fe590a7c3f9b076e67eec17ff057a6139f` |
| `rows/release-balanced-s1.jsonl` | `ec7daa91b07190f5dcc367f11e2f6469a152700e481ae4d5bfd38ef5f9592765` |
| `rows/release-balanced-s2-heldout.jsonl` | `96cde46a3aac787534a09b7c3756000ec134ef4e04c51affd2286b0a6382acc7` |
| `rows/release-balanced-s2.jsonl` | `37d7e69aafea5b91ae8cd12c6d9abeab922159a4370f10f0d344ffcac7c9ef63` |
| `rows/release-balanced-s3-heldout.jsonl` | `24fe0a1ece036f6d3b84c90905988e625e894ff15c197fcdef065f002855f36c` |
| `rows/release-balanced-s3.jsonl` | `f94b254d8aba5c8e61ac1ac6b9af8cc4122a1a033bd84fd5b0092c28eb410afd` |
| `rows/release-balanced-s4-heldout.jsonl` | `694b446246b96031a144d13e4e9955210f7ca74e7d8c60a0a905182c7f5c2d87` |
| `rows/release-balanced-s4.jsonl` | `0ae95e95f950aa944af4a95b8c5daa2e0b892af9e6e129ae1057ac11809dc776` |
| `rows/release-fast-s0-heldout.jsonl` | `67264b7fea49d0a345e1f3bc12708ba2ca278ed88c237db293d95f3593fd238e` |
| `rows/release-fast-s0.jsonl` | `79d7db49b44811e666e56ec153cc455618176598c0471ef69e0b618ee744ec8f` |
| `rows/release-fast-s1-heldout.jsonl` | `df72bd374255e8489eae1e503f5d7d2f4f19f547c1d4c26fa7f2d4045a8870f5` |
| `rows/release-fast-s1.jsonl` | `b26fa810fda96d7c96d197d7d3365f51473379b772c4362891c7811f95ddad86` |
| `rows/release-fast-s2-heldout.jsonl` | `b53bf13e908a11e2f4db23bf0e82f94af2b3aa74d3f500b3f25a7fc00798d024` |
| `rows/release-fast-s2.jsonl` | `8aef2d0d6cc3b1c3f27fab6710094bc977a339e88b418d6c3116abab171d06a1` |
| `rows/release-fast-s3-heldout.jsonl` | `e47d7013a35354b232538daf03bf6ff02dcf111611d3c1ae0a5245828c9ee8db` |
| `rows/release-fast-s3.jsonl` | `1583b39cf599e101a207f43a0e6b2f70b7fc296a7d99275a359acfaaeaa978b1` |
| `rows/release-fast-s4-heldout.jsonl` | `d1823973a07ad6e2f6c2387de0bf090e47ed3e9a437d1f13d5ecbc07bb686b97` |
| `rows/release-fast-s4.jsonl` | `62a64054876ef1124c24fa1d3d37c5eb5a7daaaa68ec7a0877f0e4754e8b7cab` |
| `rows/release-thorough-s0-heldout.jsonl` | `745bc3676ba1366413c00834e47270b89de50d7f88ca50a421d2d8aa13c821fb` |
| `rows/release-thorough-s0.jsonl` | `2b44f0c59a1c316fa6e18ee51eb7194efa0d7c95d7751970694110709e4bcec2` |
| `rows/release-thorough-s1-heldout.jsonl` | `60415e55d585e69f146db7e15cb6aee7bab6c04a9c254985f9e19b1c55c59725` |
| `rows/release-thorough-s1.jsonl` | `48ea2bc208b91e7e91e38fcb36faef8fd8ab2b8789f2f8a5d023e08868299956` |
| `rows/release-thorough-s2-heldout.jsonl` | `9a980091e7c22d6eea0d51d31078340af70c7efe5318ab7f8c12f4ebdfa998b6` |
| `rows/release-thorough-s2.jsonl` | `0baa5eeed733dfdc3091adb8ed95ab8024d40b5030eedcc4bfdd12a51f07c3c6` |
| `rows/release-thorough-s3-heldout.jsonl` | `26e6dd419c7258df006212dcbcad65d23c50a1d1d63dbf81e0aa5aaeab4ea832` |
| `rows/release-thorough-s3.jsonl` | `e9dba9c39fd7025d82b820b9f0e0151ae01428f91c100b886b03083cd37b86db` |
| `rows/release-thorough-s4-heldout.jsonl` | `99c062f356c99da0c759a6df5417ef985d3f07319e22aad5a0721673f2a9aff4` |
| `rows/release-thorough-s4.jsonl` | `838ecc9c372ae0ef417fca1b9d8a3f82a1548d4fff81f054e811bc0f091411cf` |
