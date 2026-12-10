# Dublicate File Finder

**Latest stable version: 0.4.13** · Portable duplicate file finder for Windows · Native AMD64 and ARM64 · Author: matedwq

Dublicate File Finder identifies files with identical content and helps you review and remove unnecessary copies to recover storage space. It is designed for organizing photo and video collections, documents, downloads, archives, backups and other file collections across selected folders and drives. It works locally on the computer; no account, cloud service or internet connection is required for scanning.

## Download

| Platform | Architecture | Executable |
| --- | --- | --- |
| Windows 10 / Windows 11 | AMD64 (x64, Intel and AMD) | [Download AMD64](https://github.com/matedwq/Duplicate-File-Finder/releases/download/v0.4.13/Dublicate-File-Finder-0.4.13-AMD64.exe) |
| Windows on ARM | ARM64 (native AArch64) | [Download ARM64](https://github.com/matedwq/Duplicate-File-Finder/releases/download/v0.4.13/Dublicate-File-Finder-0.4.13-ARM64.exe) |

[Latest release](https://github.com/matedwq/Duplicate-File-Finder/releases/latest) · [Common C++ source archive](https://github.com/matedwq/Duplicate-File-Finder/releases/download/v0.4.13/Dublicate-File-Finder-0.4.13-source.zip) · [SHA-256 checksums](https://github.com/matedwq/Duplicate-File-Finder/releases/download/v0.4.13/SHA256SUMS.txt)

Both executables are native 64-bit Windows applications. Use AMD64 on Intel/AMD PCs and ARM64 on Windows on ARM devices. No installer, separate Visual C++ redistributable, Python or .NET runtime is required. The program uses standard Windows system libraries and a statically linked C++ runtime. Windows 10 and Windows 11 are the target operating systems; native release qualification used Windows x64 and Windows 11 ARM64 runners. The graphical application is not distributed for 32-bit Windows, Linux or macOS.

## What you can do

- Reclaim disk space occupied by exact duplicate files.
- Find identical photos, videos, music, documents, installers and archives, even if their names or dates differ.
- Compare multiple folders or drives in one operation, including accessible external storage and mapped network drives.
- Clean duplicate files left by repeated downloads, backup copies or folder migrations while reviewing which copies to retain.

## Search and filtering

| Feature | Description |
| --- | --- |
| Multiple locations | Select drives and folders in a hierarchical tree; search selected folders recursively. |
| Folder exclusions | Include a parent folder while excluding selected subfolders; explicitly reinclude nested branches. Partial checkboxes show mixed selection. |
| Tree navigation | Expand folders, select all, clear or invert selection, refresh with F5, and optionally show hidden folders. |
| File types | Search all file types, or restrict by extension to images, audio, video, archives and applications. |
| File size | Set optional minimum and maximum file sizes to narrow the search. |
| File names and dates | Ignore file names and creation/modification dates by default, or require matching metadata in addition to identical content. |
| Parallel scanning | Configure 1–128 worker threads (default: 8) for directory traversal, reading, hashing and comparison. |
| Live progress | View scan stages, file counts, progress and active elapsed time. Pause, resume or cancel a scan. |

## Exact duplicate detection

The C++ engine first narrows candidates by size and any enabled metadata filters. It compares sampled content, calculates full-file fingerprints for remaining candidates, and confirms matches with a byte-for-byte comparison. Hash equality alone is not considered proof of identical content. File identity, size and timestamps are rechecked across stages to detect changes.

Overlapping search roots are deduplicated. Hard-link aliases are recognized and shown where applicable; physical storage estimates do not count multiple names of the same file as separate copies. A file with only hard-link aliases needs an independent matching copy to form a duplicate group. Symbolic links, junctions and other reparse points are skipped to avoid cycles and unintended traversal.

The program detects **exact binary duplicates**, not visually similar photographs, re-encoded videos, near-duplicate documents or files with changed metadata embedded in their content.

## Review and remove duplicates

- Results are organized into groups of identical files with alternating group backgrounds.
- View names, full folder paths, sizes, modification dates and storage estimates.
- Sort groups by name, path, size or date; resize columns and retain selections when sorting.
- Open a file in its associated application, locate it in Windows Explorer or inspect its properties.
- Check individual files manually, select or clear all, invert selection, or select all but the top displayed copy in each group.
- Move selected files to the Windows Recycle Bin where supported, or choose permanent deletion.
- Confirm the operation before removal. At least one copy must remain in every duplicate group; file state is revalidated before removal.
- Follow deletion progress, stop further processing and review the number of deleted, failed and unprocessed files. Run a new scan after a deletion attempt to refresh the results.

Permanent deletion bypasses the Recycle Bin and cannot be undone by this application. The default deletion method is permanent; select the Recycle Bin option if you want recoverable removal where available. Review selections carefully, particularly in backup and system directories.

## Interface and settings

The application provides a classic native Windows interface with a drive tree, a step-by-step search wizard, grouped results, progress dialogs and an About window displaying version, architecture, author and license.

Interface languages: English, Russian and German. English is the first-launch default. Language, worker count and hidden-folder visibility are configurable in **Settings → Program Settings** and saved to `%LOCALAPPDATA%\Dublicate File Finder\settings.ini`. The executable can be launched directly from a folder of your choice.

## Quick start

1. Download and run the executable for your processor architecture.
2. Select the drives or folders to scan, and exclude any locations you want to protect.
3. Choose file types, size limits and optional name/date matching.
4. Select the deletion method and start the search.
5. Review the duplicate groups and select only unwanted copies.
6. Confirm removal and review the completion summary. Scan again if needed.

## Practical limits

Scanning requires read access to selected locations; deletion requires appropriate write/delete permissions. Locked or changing files may be skipped or rejected. File records are held in memory during the scan, and performance depends on file count, file sizes, storage speed, network latency and available memory. More threads do not always improve performance. The program does not create a filesystem snapshot or replace a backup, recovery tool or media-similarity search.

## Build from source

The application is written in C++20 using native Win32 APIs. Install Visual Studio with **Desktop development with C++**, Windows SDK and CMake 3.20 or newer. Install the ARM64 C++ build tools for ARM64 builds.

```powershell
cmake -S . -B build-x64 -A x64
cmake --build build-x64 --config Release --parallel

cmake -S . -B build-arm64 -A ARM64
cmake --build build-arm64 --config Release --parallel
```

The executable is generated in the corresponding `build-*/Release` directory. The image resources are included in the C++ source and materialized at configure time using Windows PowerShell (Python 3 on cross-build hosts). These are build-time tools only.

## License

Project code: [MIT License](LICENSE). Copyright (c) 2026 matedwq. The owner has confirmed distribution rights for the included resources; asset provenance and license scope are documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

For development history and qualification reports, see the [development documentation](https://github.com/matedwq/Duplicate-File-Finder/tree/v0.4.13_MIT_About_Embedded_Resources/docs).
