# 0.4.13 qualification

## Initial qualification — completed

Run [48486794634](https://github.com/matedwq/Duplicate-File-Finder/actions/runs/48486794634): 8/8 tests passed on native AMD64 and 8/8 on native ARM64. The 11 original image bytes were checked against the original Git blobs. No standalone source images remain.

| Metric | AMD64 | ARM64 |
| --- | ---: | ---: |
| 0.4.12 EXE bytes | 659968 | 674816 |
| 0.4.13 initial EXE bytes | 663040 | 677888 |
| Median deletion progress overhead | -2.47111% | 9.37529% |
| CTest total seconds | 79.83 | 87.59 |

Deletion overhead measures the visible progress dialog against no dialog, not old-version vs new-version throughput.

## Second qualification — lossless image and code optimization

- Try zlib and Zopfli PNG IDAT compression, retain the smallest candidate, verify decompressed filtered scanlines and every non-IDAT chunk exactly. Keep ICO bytes unchanged because icon mask/legacy shell behavior must not change.
- Compare baseline 0.4.12, normal Release and IPO Release on the same native runner and the same fixture at 1, 8 and 128 workers, five rotated rounds after warmup. Validate exact expected groups in every run and report median paired ratios. Repeat noisy measurements as needed before choosing IPO.
- Run existing native regression tests with optimized graphics and with IPO.
- The optimized header is a qualification artifact; commit it only after inspecting results. Do not ship scripts, test harnesses or logs in the clean main source.
- Third-party redistribution rights remain unverified; no stable binary publication before that issue is resolved.

## Second qualification results — completed

Run [48488093519](https://github.com/matedwq/Duplicate-File-Finder/actions/runs/48488093519). All 10 PNGs losslessly recompressed: 62,958 -> 57,898 bytes overall (5,060 bytes saved, 8.04%); ICO unchanged. The optimizer verified all filtered scanlines, non-IDAT chunks and CRCs. Normal Release 8/8 on both architectures; IPO AMD64 8/8, ARM64 7/8 due to deletion progress overhead 67.4904% (normal ARM64 2.05829%, normal AMD64 0.99617%). The cause of the IPO outlier is not established.

| Architecture | 0.4.12 baseline bytes | normal bytes | IPO bytes | normal scan ratios (1/8/128) | IPO scan ratios (1/8/128) |
| --- | ---: | ---: | ---: | --- | --- |
| AMD64 | 660480 | 658432 | 646656 | 0.9972 / 0.9973 / 0.9878 | 0.9909 / 0.9811 / 0.9940 |
| ARM64 | 674816 | 673280 | 667136 | 1.0154 / 0.9968 / 0.9722 | 1.0069 / 1.0468 / 0.9948 |

Decision: ordinary Release on both architectures, without IPO/LTCG; no engine changes. Optimized header committed. Keep original graphics provenance and separate third-party notice. The test results do not establish third-party redistribution rights.

## Final qualification — completed

Rebuild directly from the committed optimized header without any generated input artifact or optimizer dependency. Verify all source image contents against 0.4.12: same non-IDAT chunks, same inflated data and CRCs, same ICO. Run all eight native CTest cases on each architecture; measure executable size and deletion overhead. The clean main tree must exclude qualification scripts, tests, logs, generated assets, and binaries, but retain necessary CMake/RC/manifest files, LICENSE and third-party notices. Stable release publication remains subject to redistribution rights.

Run [48489529217](https://github.com/matedwq/Duplicate-File-Finder/actions/runs/48489529217) succeeded on all jobs. Asset validation 11/11, native CTest AMD64 8/8, ARM64 8/8. Ordinary Release, IPO explicitly off.

| Metric | AMD64 | ARM64 |
| --- | ---: | ---: |
| Final qualified EXE bytes | 658432 | 673280 |
| Deletion progress overhead | 6.51248% | 0.677616% |
| Total CTest seconds | 74.41 | 80.57 |

## Clean main and packaging

Main clean source commit [108ee574544c08e0049b0715ef5f24e9e847d7c2](https://github.com/matedwq/Duplicate-File-Finder/commit/108ee574544c08e0049b0715ef5f24e9e847d7c2). All 13 src blobs are identical to the qualified tree. Tests, development docs, scripts and workflows are kept in the qualification branch; main has only source, build metadata, README and license notices. Build the exact main commit on the two native hosts, verify PE machine type, version and size, and package one common source archive. Prepare a draft release with binaries and SHA256. Publication as stable is not automatic because inherited third-party material redistribution permissions remain unverified. 

## Owner approval and stable publication

The owner matedwq explicitly confirmed full rights to the inherited resources and instructed publication as the latest stable release. The distribution hold is lifted. The already-qualified, packaged main commit 108ee574544c08e0049b0715ef5f24e9e847d7c2 is unchanged. The historical provenance and existing code-specific MIT scope in the qualified binary are retained; owner confirmation supersedes earlier unverified-rights statements. Packaging run [48490661593](https://github.com/matedwq/Duplicate-File-Finder/actions/runs/48490661593) succeeded. Publish the existing draft after verifying all four assets and its target.

## Product documentation update

The owner requested English-only user-facing documentation on all branches. Main README now describes stable capabilities and platforms, not development changes. Release descriptions link to the separate changelog. The original released source archive and EXE assets remain unchanged; the Main documentation update supersedes earlier wording about distribution rights.
