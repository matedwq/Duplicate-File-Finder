# Dublicate File Finder 0.4.13

Portable native duplicate file finder for Windows AMD64 and ARM64, written in C++20 and Win32.

- Finds identical files using sampling, hashing and byte-for-byte verification.
- Supports 1–128 worker threads, search filters, pause/resume/cancel, hard-link awareness, Unicode paths, and safe deletion with at least one copy retained.
- English, Russian and German UI. Settings are saved in %LOCALAPPDATA%\Dublicate File Finder\settings.ini.
- One standalone EXE with statically linked C++ runtime and Windows system APIs.

## Build

Install Visual Studio with Desktop development with C++, Windows SDK, CMake 3.20+, and the ARM64 build tools for the ARM64 target.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
```

For ARM64 use `-A ARM64` and a separate build directory. Output: `build/Release/Dublicate File Finder.exe`. Images are stored in the C++ source header and materialized as native PE resources during CMake configuration. Windows PowerShell is used only during configure; no runtime dependency is added. Cross-build hosts require Python 3 for resource materialization. IPO/LTCG is not enabled by the release configuration.

## Changes in 0.4.13

- About shows the exact version, native architecture, author matedwq and full MIT license; no text is selected on opening.
- All 11 image resources reside in C++ source. PNG data is losslessly recompressed, with unchanged filtered scanlines and metadata; ICO is unchanged. Graphics payload: 62,958 -> 57,898 bytes.
- Release compilation retains speed optimization and eliminates redundant/unreferenced sections. Engine source is unchanged.
- Native qualification: [16/16 tests and 11/11 asset checks](https://github.com/matedwq/Duplicate-File-Finder/actions/runs/48489529217). Test harness and development documentation remain on the [qualification branch](https://github.com/matedwq/Duplicate-File-Finder/tree/v0.4.13_MIT_About_Embedded_Resources).

## License

Independently authored project code is MIT-licensed (copyright 2026 matedwq); see [LICENSE](LICENSE). Third-party reference graphics and UI text are excluded from MIT; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Redistribution permissions for those materials have not been verified.
