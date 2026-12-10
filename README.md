# Dublicate File Finder

A standalone duplicate file finder for **Windows x64 and Windows ARM64**, built with C++20 and Win32.

**Current version: 0.4.13.** Download the portable executable from the [latest release](https://github.com/matedwq/Duplicate-File-Finder/releases/latest). Choose the x64 EXE for Intel or AMD PCs, or the ARM64 EXE for Windows on ARM. Both builds are native 64-bit applications and run directly. The C++ runtime is linked statically, and the program uses Windows system libraries. Settings are stored in `%LOCALAPPDATA%\Dublicate File Finder\settings.ini`.

## Features

- Configurable **1–128 worker threads**, with 8 by default. Workers share the directory queue, read file samples, compute full hashes, and verify matches byte for byte. Multiple workers can check one large group. The interface runs separately, and sorting and merging results are sequential.
- Filters for size, file type, name, and date. A match requires byte-for-byte verification.
- Overlapping search roots are enumerated once. Results show each eligible hard-link path, while reading and hashing are shared and size estimates count physical copies. A file with multiple hard links needs an independent copy to form a duplicate group. The scan skips symbolic links and Windows reparse points, including junctions.
- File identity, size, and timestamps are checked between stages. Files that change are excluded.
- English, Russian, and German interfaces. English is used on first launch. Language, worker count, and hidden-folder visibility are saved in **Settings → Program Settings**.
- A drive tree and search wizard. The window starts maximized and hidden folders are hidden in the tree by default.
- Select duplicates by group and open files, folders, or properties. Send selected copies to the Recycle Bin or delete them permanently after confirmation. The program requires at least one copy to remain in each group and rechecks file state before removal. Run a new scan after a deletion attempt to refresh results.
- Three search stages with counts and active elapsed time. Pause, resume, and cancel are supported. Read failures and worker errors are reported.

## Version history

| Version | Highlights |
| --- | --- |
| [0.4.13](CHANGELOG.md#0413) | MIT project-code license, localized About with native architecture, and embedded image sources. |
| [0.4.12](CHANGELOG.md#0412) | Removed the extra divider outline and adjusted its spacing. |
| [0.4.11](CHANGELOG.md#0411) | Added German, made English the first-launch default, refined the divider, and credited the authors in About. |
| [0.4.10](CHANGELOG.md#0410) | Cancellation during deletion setup preserves results. Reduced redraws, started maximized, and added a hidden-folder setting. |
| [0.4.9](CHANGELOG.md#049) | Bold totals, three scan stages, progress counters, active time, and pause, resume, and stop controls. |
| [0.4.8](CHANGELOG.md#048) | Fixed missed matches when the reference file changes or is locked, and repeat results caused by hidden hard-link paths. |
| [0.4.7](CHANGELOG.md#047) | Removed flicker when starting another search. F5 refreshes the drive tree. |
| [0.4.6](CHANGELOG.md#046) | Sorting preserves columns, scroll position, focus, and checked files without rebuilding the list or menu. |
| [0.4.5](CHANGELOG.md#045) | Column widths survive sorting, resizing, and another search. Restarting restores the defaults. |
| [0.4.4](CHANGELOG.md#044) | Added inherited folder selections, partial checkboxes, subtree exclusion, and selection persistence after F5. |
| [0.4.3](CHANGELOG.md#043) | Switched to Segoe UI and made Settings about 30% smaller and centered. |
| [0.4.2](CHANGELOG.md#042) | Keep the top displayed file in each group. Adjusted deletion dialog sizes. |
| [0.4.1](CHANGELOG.md#041) | Increased tree row spacing, reduced dialog sizes, and optimized deletion progress updates. |
| [0.4.0](CHANGELOG.md#040) | Added the drive context menu, split Select button, deletion dialogs, and an 8-worker default. |
| [0.3.3](CHANGELOG.md#033) | Disabled the minimum size filter by default and replaced stale results with a deletion summary. |
| [0.3.2](CHANGELOG.md#032) | Fixed Unicode folder selection and updated scan and deletion defaults. |
| [0.3.1](CHANGELOG.md#031) | Fixed group colors, tree repainting, and resource cleanup. Added native Windows GUI tests. |
| [0.3.0](CHANGELOG.md#030) | Refined the layout and icons, added group sorting and a dedicated no-matches page. |
| [0.2.0](CHANGELOG.md#020) | Parallel traversal and large-group verification, handling for hard links and changed files, and layout refinements. |
| [0.1.0](CHANGELOG.md#010) | First Windows x64 prototype with a search wizard, English and Russian, filters, byte verification, and deletion. |

[Full changelog](CHANGELOG.md)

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

See the [interface reference and asset provenance](docs/reference-layout.md) for layout details and sources.

## License and embedded assets

Original project code is licensed under [MIT](LICENSE), copyright 2026 matedwq. Third-party reference images and UI text are excluded; see [third-party notices](THIRD_PARTY_NOTICES.md). The C++ asset header stores losslessly recompressed PNGs and the unchanged ICO (57,898 bytes total); the Windows build recreates native resources at configure time (Windows PowerShell; Python 3 for cross-build hosts). No additional runtime component is required. Redistribution permissions for the inherited assets are not verified.
