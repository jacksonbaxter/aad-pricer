# Failing commits

For anyone bisecting this history: the commits that fail the per-commit check, by full hash, with what fails. The hashes at positions 1 to 171 are of this repository's history before I rewrote it (the rewritten history was published on 2026-12-05), which a clone of this history does not hold: of what a commit records, only the address of its author and committer changed; each commit was signed again, and every commit id changed with it; no tree did. The hashes from position 247 on are of this history. In a clone of this history, run from the top of the tree, `git log -1 "$(python3 -I scripts/check_commit_ids.py resolve <hash>)"` gives each one's message: for a hash written before the rewrite the inner command prints the full id of the commit of this history with the same tree, from `scripts/commit_ids.csv`, and for a hash of this history it prints that hash; `git log -1` shows that commit.

The per-commit check (`scripts/verify_commits.sh`) configures, builds and tests each commit on its own, from an export, with nothing checked out. On the Linux host, `linux-zen1` (an AMD Zen 1 machine running Debian 13), with the `release` preset, it ran every commit of a1d9325..2444dc8 (the range's base itself not included): 225 commits, through 2444dc8. 144 pass and 81 fail; every one of the 81 configured and built, and failed in its tests. After a commit's run, each test that failed was run again by itself on that commit's build. Then the check ran on, through 6791f36: the 102 commits of a48c6ef..6791f36 (the same base, a1d9325, by its id of this history) that are not in the range above. 91 of them pass and 11 fail; every one of the 11 configured and built, and failed in its tests. In all, the record holds the 327 commits of a48c6ef..6791f36: 235 pass and 92 fail. The record and the logs of each commit's run are kept on `linux-zen1` and are not committed. The record names each commit by its id of the earlier history; the last is 8425f76, which `scripts/commit_ids.csv` resolves to 6791f36. The commits after 6791f36 are not in this record: the next 157, through bda12df, were checked on a hosted runner, which has its own paragraphs below. The record names each failing test and its result alone; it does not record the compiler or how busy the host was.

The 92 failures on `linux-zen1` are of four kinds, and 3 commits have two:
- The timing test `PerfCounters.EachRegionReportsItsOwnTimes`, in 46 commits, all before ee75be5 (position 175). Run again alone it passes in 33 of the 46 and fails again in 13. What was measured (`docs/NOTES.md`, "Stage 11"): the old test, which spun 30 ms of wall time, passed 9 of 20 runs on the Linux host beside the per-commit job and 0 of 20 beside a pinned busy loop, and the fixed test, which spins 30 ms of the thread's CPU time and came with ee75be5, passed 20 of 20 in both. Whether load on the host caused each of these 46 failures is not established: the record does not show the load, and 13 fail again alone.
- The run 2 fingerprint, `aadp_run2_fingerprint` (`Run2Fingerprint.CommittedBitsOnThisHost`), in 34 commits, every one from bf484f3 (position 138) to 92cc148 (position 171); f131c23 (position 172) is the first that passes. It fails again alone in all 34. `docs/NOTES.md`, "Stage 11: one statement order on every compiler", gives the cause found at bf484f3 and 92cc148: the order in which the tape recorded statements depended on the compiler, and the clang `release` build on the Linux host failed the committed file there.
- The RSS probes, in 4 commits from c1c1a62 (position 42) on. Only at c1c1a62 do they fail again alone, with `aadp_bench_aad_smoke_reduced_size_not_a_result`; in the other 3 the probe passes alone.
- The tape memory test `TapeMemory.HeldBytesAreTheChunksAndTheAdjointsAlone`, in 11 commits, the first dabb427 (position 247) and the last e13e72f (position 287). It fails again alone in all 11. Of the 327 commits, these 11 are exactly those that have dabb427 among their ancestors or are it and do not have 917bea2. dabb427 put the test in its first form, which bounds `held - allocated` by 4,096 B, where `held` is the heap bytes the tape holds, counted in the allocator's own block sizes, and `allocated` is the bytes the tape reports it allocated; since 917bea2 (2d4fd24 in [`docs/NOTES.md`](NOTES.md), "MEM-2 measured: the bytes the tape asks for") it bounds `requested - allocated`, where `requested` is the bytes the tape asks the allocator for. Each of the 36 commits of the range that have both passes, and so does every commit after position 287; the commits that lie between the 11 in the range pass too, and none of them has dabb427 among its ancestors. The log of each run alone has the same failing line, `Expected: (held - allocated) <= (kPointerBytes), actual: 5888 vs 4096`. Why `held - allocated` came to 5,888 B on `linux-zen1` was not measured in a published run.

So 59 of the 92 have a test that fails again when run alone, and in 33 every failing test passes alone.

The 157 commits of 6791f36..bda12df were checked on 2026-12-24 on GitHub's hosted x86-64 Linux runners (ubuntu-24.04, 4 CPUs, clang 23.1.4 with its libc++, Python 3.12.3, the `release` preset; GitHub Actions run 51641129640, whose page may go; its workflow and logs are kept outside the repository), not on `linux-zen1`; [`docs/TASKS.md`](TASKS.md), "Per-commit verification", says why and which tests a runner cannot run. The table goes on from 327 for them: position 327 + n is the n-th commit of `git rev-list --reverse 6791f36..bda12df`. 143 of the 157 pass and 14 fail; every one of the 14 configured and built, and failed in its tests. After a commit's run, its failing tests were run again by themselves on that commit's build. The failures are of four kinds, and 1 commit has two:
- A call the runner's Python refuses, in 5 commits, from da70c76 (position 398) to 4c5dda7 (position 405): `data_verify_commits_script` and `aadp_git_environment_script`, both failing again alone. `scripts/verify_commits.sh` gave `check_commit_ids.py resolve` its `--root` before the id, and the argument parser of Python 3.12.3 refused it (`error: unrecognized arguments`). 2423fd2 (position 406) mends it. The failure depends on the Python version: 3.15.2 takes that order, and the suite had run at 8c90ecf on `linux-zen1` under 3.13.5 without this failure being seen ([`docs/KNOWN-DEFECTS.md`](KNOWN-DEFECTS.md#the-verifier-gave-the-commit-id-resolver-an-option-before-the-id)).
- A test that depends on the machine's load, in 1 commit, 3e5b746 (position 416): `aadp_run_bench_implied_vol_script`, which passes alone. The likely cause is the one 58a2b5d (position 425) gives and mends: since d3eaefe (position 410) the table tool adds a mark to the name of a row whose cv is 5% or more, and the test, whose two runs are very short, looked for the bare name. The run's log does not hold which of the test's checks failed. The 9 commits that have d3eaefe and not 58a2b5d could each fail so; the other 8 passed.
- Planted faults left aimed at text that had changed, in 5 commits: `data_fault_injection_script`, whose check that every fault still applies to the tree fails, and fails again alone. At c3898d1 and ddcecc6 (positions 465 and 466) 2 faults do not apply, mended in bf81e2d; at df51e45 1 and at 502aacc 7 (positions 469 and 470), mended in a07acfd; at 10808fe (position 479) 1, mended in 09be06a.
- Results files added before what reads them was changed, in the 4 commits from be7b4ff to 09be06a (positions 477 to 480): be7b4ff adds registered run 5's files and moves the ones they replace, and the scripts and summaries that read them follow in the commits after it. All the tests that fail there fail again alone: 5 at each of the first two commits, 3 at 10808fe (one of them the planted-fault test above) and 2 at 09be06a. `aadp_commit_ids`, at the first two, fails because a new record gives in full an id that `scripts/commit_ids.csv` held in short form. 4c93a0d (position 481) is the first that passes.

So 13 of these 14 have a test that fails again when run alone, and in 1 the failing test passes alone. bda12df, the last of the 157, passes. In all, of the 484 commits of a48c6ef..bda12df, 378 pass and 106 fail, 327 of them checked on `linux-zen1` and 157 on a runner.

36 of the 143 are counted here as passing although the run's own line for each says `fail`: positions 335 to 342, 346, 349, 371 to 392, 399, 401, 404 and 410. At each, no test fails. One check inside `data_run_tests_script` skips itself, because it is for macOS only: that fuzz runs and sanitizer runs of ctest see to their debug info (the dSYM bundles). Linux can never run it. The runs were judged by the `scripts/run_tests.py` of bda12df, which counts a passing test that reports such a skip inside it as skipped, and the skip was not among those allowed. The log of each of the 36 names only the test, `data_run_tests_script`, as the one skip not allowed; which check inside it skips is read from the test's source, which at each of the 36 has that one skip.

The failing commits are left as they are. No commit's tree was changed to make it pass: when I rewrote the history (published 2026-12-05) each commit kept its tree, so each commit listed here has the tree it had when the check ran. Every results file, report and page cites the commit it came from by hash; the rewrite changed every one of those hashes, and a hash written before the rewrite resolves through [`scripts/commit_ids.csv`](../scripts/commit_ids.csv) to the commit of this history with the same tree. For every hash at a position known to hold a commit id, this page's list among them, `python3 -I scripts/check_commit_ids.py history` holds that it resolves: a hash written before the rewrite through one row to a commit of this history with the tree that row gives, and a hash of this history in the history itself; [`docs/NOTES.md`](NOTES.md), "Commit ids written before the rewritten history", says what a clone cannot check (that the earlier commit had that tree), what was counted once, and what the check cannot tell of hashes in running text.

The rows at positions 1 to 171, the 81, give the hashes the record gives, of the history before the rewrite; the rows at positions 247 to 287, the 11, give hashes of this history, each the commit of this history with the tree of the commit the record names; the rows from position 398 on, the 14, give hashes of this history, which is the history the runner checked.

| Position | Commit | Failing tests, each run again alone | Kind |
|---:|---|---|---|
| 1 | `6073f09b615babaac20b1b292d39f22fa719ea81` | `PerfCounters` passes alone | timing test |
| 6 | `5fa6df6312a84e86964dcd6ed1a102eef3be9602` | `PerfCounters` passes alone | timing test |
| 9 | `f863647d7e7c37a905775d8d06058cf763edd7bd` | `PerfCounters` passes alone | timing test |
| 12 | `19d77897491592853a9efe3ae73da4d9cc22345f` | `PerfCounters` passes alone | timing test |
| 14 | `a7a2591ceb4053dba3fbfa93968849bd7ee0a361` | `PerfCounters` passes alone | timing test |
| 16 | `6f83702eb21520821567fa1b3c5b3749e13de7c9` | `PerfCounters` fails alone | timing test |
| 17 | `797ad17bc17b1789ee3031626689d4123331c59a` | `PerfCounters` passes alone | timing test |
| 19 | `040a32f07a5e031f2271b7ef99adf7b62380c367` | `PerfCounters` passes alone | timing test |
| 23 | `6932c4e041b5844a39637a7bb3e605f4f1c8fd7d` | `PerfCounters` passes alone | timing test |
| 24 | `653ea0745c228a4b2337bb526abab86f2c2e3ae0` | `PerfCounters` passes alone | timing test |
| 25 | `16a5211f90606653257111cf932e2b49c9a769c9` | `PerfCounters` passes alone | timing test |
| 26 | `6bfdc62140a7faec6fc5a08a45345f8baec08240` | `PerfCounters` passes alone | timing test |
| 27 | `c90e7cabdb0ea1620e38dfa05682d887a5b70d04` | `PerfCounters` fails alone | timing test |
| 28 | `9042fe36be8ab81d37a1e270d7fcb89ddadd8b27` | `PerfCounters` passes alone | timing test |
| 30 | `1172aaa4527b0a8b3de8d7ea4f933a75f484a5ee` | `PerfCounters` fails alone | timing test |
| 31 | `c3831fae3b01e09b0eec4b4f7ff0ff259ec8aab3` | `PerfCounters` passes alone | timing test |
| 32 | `f0971dc5a2a275dd43845b64091cd870bfdf3679` | `PerfCounters` passes alone | timing test |
| 36 | `93f232168da37ce6261f38a4298b3ca6a3e1ff91` | `PerfCounters` fails alone | timing test |
| 37 | `efca5cf1fdeb938ee11bbb6309cfeb2f46d7f83e` | `PerfCounters` passes alone | timing test |
| 39 | `619186056f43f89be5ef98214f38590ae3ea626a` | `PerfCounters` fails alone | timing test |
| 40 | `bc3e6d3abf0c91dcacc9b1db211d50a5fa8d775e` | `PerfCounters` passes alone | timing test |
| 42 | `c1c1a62c67f143e29f98271cbd2416f9964f838d` | `RssProbe (idle child)` fails alone, `RssProbe (tape variant)` fails alone, `aadp_bench_aad_smoke` fails alone | RSS probe |
| 43 | `d1596e0e06689b84324e2135fb10686b9ac7739b` | `RssProbe (tape variant)` passes alone | RSS probe |
| 46 | `74f0aac77b8e9270e6c4983fc1c85348ddb46705` | `PerfCounters` passes alone | timing test |
| 48 | `d8e39d88bfd361afa6b61096feb563bab3838387` | `PerfCounters` fails alone | timing test |
| 49 | `8d00d85b0dc963fab2c4c8dd89dc54577bbf76ff` | `PerfCounters` fails alone | timing test |
| 50 | `bb7b26fa959683d44e4e4c31e62bd868c5ca8cb7` | `PerfCounters` fails alone | timing test |
| 51 | `54933edce701238aaadfb3cef742f3df39649963` | `PerfCounters` fails alone, `RssProbe (tape variant)` passes alone | timing test; RSS probe |
| 52 | `7a72f73d9d5d65ba799d0ff4655aa4a9d997cbd0` | `PerfCounters` passes alone | timing test |
| 54 | `c17c90a8fa9de674a6c0eeca54bc5863ea5a4091` | `PerfCounters` passes alone | timing test |
| 55 | `0d682fca48c345971665ac42c0f865ede55237a5` | `PerfCounters` fails alone | timing test |
| 56 | `09ad30ac0095a8eb6160bfcd66539ccf98a15c5e` | `PerfCounters` passes alone | timing test |
| 62 | `22e98845f2750fc1a562dfa1f932e11caae0f650` | `PerfCounters` passes alone | timing test |
| 63 | `d0cbc09b920b8a7440fe8f4ee938b1907f21e92e` | `RssProbe (tape variant)` passes alone | RSS probe |
| 64 | `065e5b62c11c8edff2f225431cce27483dd47127` | `PerfCounters` passes alone | timing test |
| 68 | `f8aa71f2a198ece1167a84558f9cb06c5e1776c5` | `PerfCounters` passes alone | timing test |
| 77 | `a60129dc19580b8126af698e7b8e06915b9c3b29` | `PerfCounters` passes alone | timing test |
| 82 | `7b971554caef6b53392a2d598a8b40d04face5d7` | `PerfCounters` passes alone | timing test |
| 90 | `6fec621b3fde168342b0acb00158a4bef50356ec` | `PerfCounters` passes alone | timing test |
| 95 | `83d93b15c5855b685bac1631f80491061e5db4c3` | `PerfCounters` fails alone | timing test |
| 96 | `fd60de0a0bc405ddc57e10a0d1be2025e04700f7` | `PerfCounters` passes alone | timing test |
| 102 | `8eef2cb8b1267ebf76e1b629f5b21b1f375c7ae4` | `PerfCounters` passes alone | timing test |
| 107 | `8ae3239a67fb527b2b0a4d3508f29487db38e864` | `PerfCounters` fails alone | timing test |
| 108 | `23936a9e1f61e6c89a712ef555f95c4e3f1678e7` | `PerfCounters` passes alone | timing test |
| 116 | `534750995cd893ff07811c60df4866ce5b1c11a8` | `PerfCounters` passes alone | timing test |
| 125 | `00028e341b12b341ca98a66d77f7700eb501db64` | `PerfCounters` fails alone | timing test |
| 126 | `255cb494540e3c385f3d48a787e210784558388d` | `PerfCounters` passes alone | timing test |
| 138 | `bf484f3af19276f684dadf922e21cfe207280a14` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 139 | `a418764eb42bd814be685d30cb425bddf027a035` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 140 | `fa766db13ff9648b53b98f6a2649f1c950ac35f1` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 141 | `c53a117e83342859f9a2d45b8956ec10ceed645a` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 142 | `4398aeec1e4fea99e0e39656cf668a6874a41f2a` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 143 | `d70a1d4902b213c0b04a80f6291ceabd5f69e533` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 144 | `22e9d3d712c0b332e664841541d42f1474769a65` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 145 | `e76492398d6225978b2d17a5c9285feae8f60842` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 146 | `1ad0e8e731c5a4f2aa087e3535be2929c8410e83` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 147 | `830eed65f2f301ad715718b021d25558429dc2ab` | `PerfCounters` passes alone, `Run2Fingerprint` fails alone | timing test; run 2 fingerprint |
| 148 | `4069c8f88cd45e1ecd35c96f7921bbaf600b76c4` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 149 | `4aa79251f5e88dc684117f4ff68a1b424acde6bb` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 150 | `25db19ff22390cd404480d445237d1caca0f0355` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 151 | `d65b8e52441ca3301098009867bf38c5c1c4c01f` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 152 | `d605c783ac94206159424e4c14f081df759235c9` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 153 | `959315b4823b383e9beddcf31c290d2fd4140d67` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 154 | `9180dc34cfca9a1d92a9a5ae5160adc3c22678ed` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 155 | `e62141c2bcfc4465c1b500040b7bdf34363d62f3` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 156 | `01f467d8c1bf9c9f3009e9efa8c81359aad3da31` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 157 | `244a4535f6a76031a1bfd5bd208a8112130bdb32` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 158 | `e67aa02d3b3d167a74f3bef2f825eab41542d8b9` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 159 | `22223a58374b1afb28f2e483d49776f9c0e7a083` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 160 | `822acaa5ec063ccac4c662983b91f230411cd82e` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 161 | `b0ee6248f0596c76b1fd34811d9e26840db68d66` | `PerfCounters` passes alone, `Run2Fingerprint` fails alone | timing test; run 2 fingerprint |
| 162 | `eddbaa4b6cdfd9e875d41f86076b4b2e080d96c1` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 163 | `009605caa10d2a2ee1da75ce30ba93a8f30aae44` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 164 | `ac6b2d6afee2f7fb0179391ef35716cc8dc9876a` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 165 | `67e340efa5df5faf9387baa1619dc8ac8ad20e16` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 166 | `ae08e8745e1b238f953ccc1c17e96dea1511e8d6` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 167 | `a33a0229d3e1b7bf1da6eb95657d89ad49ca5f82` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 168 | `55217b3b21a1b9b5f8d05eca5a83a301e0f13730` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 169 | `e6313148bbf6852f55b5171642cc780a4e20fabe` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 170 | `ee2c98f8e60ec541d1456bd77577d751b479dd9a` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 171 | `92cc148810c0886c6bba8ccd0813c7c81b7cdd70` | `Run2Fingerprint` fails alone | run 2 fingerprint |
| 247 | `dabb427643458a97551cc056ebd2fadae1a2e958` | `TapeMemory` fails alone | tape memory test |
| 249 | `7ff42823cd17e446ca937d14a852046955be5148` | `TapeMemory` fails alone | tape memory test |
| 255 | `c31e28e11a4616fa6a658431e578770573cad5af` | `TapeMemory` fails alone | tape memory test |
| 256 | `ab4a865047dc1883969b53334071de6b6bdc667e` | `TapeMemory` fails alone | tape memory test |
| 257 | `dd4cc9262ae3bb12e5ecd89d638f6aa30a0b1014` | `TapeMemory` fails alone | tape memory test |
| 258 | `80656b061a9bbdfbbe7d046f6fc0aaeee85c2db1` | `TapeMemory` fails alone | tape memory test |
| 259 | `8368535e7f42dc97a17fbc1135def4fb68859cf5` | `TapeMemory` fails alone | tape memory test |
| 260 | `0f1a0839fe230d4ff3eff31665a8c1b104637efb` | `TapeMemory` fails alone | tape memory test |
| 261 | `8893a2966548bad7e5dbc5d04526a10c93fd3c73` | `TapeMemory` fails alone | tape memory test |
| 262 | `0688781de78edc62fcda35d4d82ab6da4bf5b068` | `TapeMemory` fails alone | tape memory test |
| 287 | `e13e72f4e4c3d9db6370f68ce17b04774d880e7d` | `TapeMemory` fails alone | tape memory test |
| 398 | `da70c762e93d3cc53be2524c340ad76095be531f` | `data_verify_commits_script` fails alone; `aadp_git_environment_script` fails alone | call the runner's Python refuses |
| 400 | `9d066d81f1ea68f64cb5846d2cfb4c76b5ee371c` | `data_verify_commits_script` fails alone; `aadp_git_environment_script` fails alone | call the runner's Python refuses |
| 402 | `d83fa4d0c9fa906fadef0983d13417246d838854` | `data_verify_commits_script` fails alone; `aadp_git_environment_script` fails alone | call the runner's Python refuses |
| 403 | `8c90ecfb78c10c2499f9fda9cc50343961fd07f9` | `data_verify_commits_script` fails alone; `aadp_git_environment_script` fails alone | call the runner's Python refuses |
| 405 | `4c5dda71b25882584dd609f78e51416653f65972` | `data_verify_commits_script` fails alone; `aadp_git_environment_script` fails alone | call the runner's Python refuses |
| 416 | `3e5b746e4b7abb697f8224a4bc23f62c0bb90b3e` | `aadp_run_bench_implied_vol_script` passes alone | load-dependent test |
| 465 | `c3898d14c0ea4b305b0d1ab1aa3ccbb2370f8559` | `data_fault_injection_script` fails alone | planted fault aimed at changed text |
| 466 | `ddcecc60665c05f64dcbdd0a331205453bc19f3f` | `data_fault_injection_script` fails alone | planted fault aimed at changed text |
| 469 | `df51e45f4d80126712fe6a3ae2c452483a1da5aa` | `data_fault_injection_script` fails alone | planted fault aimed at changed text |
| 470 | `502aaccb8edbc9a4978ae7d5bbfe85b3c07eaca3` | `data_fault_injection_script` fails alone | planted fault aimed at changed text |
| 477 | `be7b4ffccb239063d8a7d0e88106bdfad8c57eb2` | `aadp_branch_counts_summary_current` fails alone; `aadp_simd_call_summary_current` fails alone; `aadp_simd_rerun_summary_current_linux-zen1` fails alone; `aadp_simd_rerun_summary_current_mac-m4max` fails alone; `aadp_commit_ids` fails alone | results files before what reads them |
| 478 | `80fc9f3afeb990fb31736657397d84bcba634680` | `aadp_branch_counts_summary_current` fails alone; `aadp_simd_call_summary_current` fails alone; `aadp_simd_rerun_summary_current_linux-zen1` fails alone; `aadp_simd_rerun_summary_current_mac-m4max` fails alone; `aadp_commit_ids` fails alone | results files before what reads them |
| 479 | `10808fe1593f637a02aaf53ec98a9a64a6ef1b66` | `aadp_branch_counts_summary_current` fails alone; `aadp_simd_call_summary_current` fails alone; `data_fault_injection_script` fails alone | results files before what reads them; planted fault aimed at changed text |
| 480 | `09be06ab9e192a1e1da1675749bb1497980e2171` | `aadp_branch_counts_summary_current` fails alone; `aadp_simd_call_summary_current` fails alone | results files before what reads them |
