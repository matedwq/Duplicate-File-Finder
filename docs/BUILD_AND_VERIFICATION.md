# Development build and verification guide

## Build on Windows

Install **Desktop development with C++**, the Windows SDK, and CMake 3.20 or later. For ARM64, also install the Visual Studio C++ ARM64 build tools. Use a CMake version that supports your Visual Studio release.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

For Windows ARM64, use a separate build directory:

```powershell
cmake -S . -B build-arm64 -A ARM64
cmake --build build-arm64 --config Release --parallel
ctest --test-dir build-arm64 -C Release --output-on-failure
```

Run ARM64 tests on Windows on ARM. Each build outputs `Dublicate File Finder.exe` in the corresponding `Release` folder. GitHub Actions builds and tests each architecture on a matching Windows runner.

To test the engine on Linux:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Verification and limits

- Release tests cover worker limits, identical results at 1, 2, and 128 workers, overlapping roots, filters, Unicode paths, hard links, symlink cycles, cancellation, worker exceptions, changing files, equal samples with different full content, and date comparisons.
- The Linux engine passed Release, AddressSanitizer, and UndefinedBehaviorSanitizer tests. The Windows executable and tests were also built with Zig/Clang, and Windows engine tests passed under Wine 10. The workflow runs native GUI tests on Windows.
- A full side-by-side check against version 5.3.0.5 remains incomplete. The reference executable could not start in the cloud environment because its 32-bit Windows runtime was unavailable. Some selection commands and settings pages differ. Appearance also depends on DPI, theme, and fonts. Date handling and matching behavior still need a comparison on the same file set.
- File records stay in memory during a scan. Performance on large collections, NAS, HDDs, and SSDs depends on available memory and storage throughput. The live scan can encounter changes to files after they are checked.

See the [interface reference and asset provenance](reference-layout.md) for layout details and sources.

