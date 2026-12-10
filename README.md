# Dublicate File Finder — historical development branch

This branch preserves the Windows x64 C++20 / Win32 implementation at version 0.4.4. For current stable downloads and the complete current feature description, see [main](https://github.com/matedwq/Duplicate-File-Finder/tree/main) and [latest release](https://github.com/matedwq/Duplicate-File-Finder/releases/latest).

The historical application provides exact duplicate detection with parallel traversal, sampled and full fingerprints, byte comparison, 1–128 workers (default 8), file filters, hierarchical folder selection, English and Russian UI, grouped results, and confirmed Recycle Bin or permanent deletion while retaining a copy. It skips symlinks and reparse points, recognizes hard links and checks file state before removal. It runs as a standalone x64 EXE using Windows system libraries.

## Build this historical branch

Visual Studio 2022 with Desktop development with C++, Windows SDK and CMake 3.20+:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Output: `build/Release/Dublicate File Finder.exe`. The branch does not represent the current ARM64 or German-language release.

## Development documentation

- [Development history through 0.4.4](docs/CHANGELOG.md)
- [Classic interface reference and verification](docs/reference-layout.md)

Historical source and tests are preserved. This branch is not the latest release.
