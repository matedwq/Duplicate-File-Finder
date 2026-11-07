# Dublicate File Finder

Independent Windows x64 duplicate-file finder in C++20, inspired by the interaction model of Auslogics Duplicate File Finder 5.3.0.5.

**Status: 0.1.0 development preview.** This is a new implementation and not a patch, decompilation, or repackaging of the original product. Its GUI is being matched to the supplied 2012 reference. Pixel-for-pixel compatibility has **not** been verified yet.

## Implemented in 0.1.0

- Windows native GUI with the classic left-side drive/folder tree and search wizard.
- English and Russian language selection, persisted across runs.
- `File` menu: Exit only. `Help` menu: About only.
- `Settings > Program Settings`: language and worker threads (1–128). No backup/archiving tab.
- File-type filters (images, audio, video, archives, applications), minimum/maximum sizes, ignore filenames/dates.
- Parallel partial/full content hashing followed by byte-for-byte comparison of candidate files.
- Duplicate groups displayed with a preview, manual selection, and select-all-but-one in each group.
- Deletion to Windows Recycle Bin or irreversible deletion, both only after explicit confirmation. Every group must retain at least one file.
- Progress reporting, cancellation, and read-error reporting.
- A single x64 Windows EXE linked to the static C++ runtime. Windows system libraries are used; no application DLLs need to be shipped.

## Build (Visual Studio 2022)

1. Open this repository folder in Visual Studio 2022 (Desktop development with C++ installed).
2. Select `x64` and `Release`.
3. Configure via CMake, or run:

   ```powershell
   cmake -S . -B build -A x64
   cmake --build build --config Release --parallel
   ctest --test-dir build -C Release --output-on-failure
   ```

4. The executable is `build\Release\Dublicate File Finder.exe`.

GitHub Actions also builds and tests every push to `main`; its artifact contains just the EXE.

## Accuracy and safety

The scanner first groups files by matching file sizes and (depending on the chosen options) names and timestamps. It then compares small samples, full hashes, and finally every byte. Hash collisions cannot by themselves cause false duplicates. Files with read errors are not declared duplicates. File contents are never modified by the scan.

Checking **Ignore File Names** and **Ignore File Dates** finds equal-content files regardless of metadata. Leaving those unchecked keeps strict matching criteria similar to the old Auslogics workflow.

The results are not a backup. Deletion is disabled until the user selects files and confirms. The program prevents selecting every member of a duplicate group for deletion. Network drives, junctions, and files that change while scanning need special care; review the result before deleting anything.

## Current limitations / next verification steps

- GUI placement, original menu details, preview behavior, and localization need visual regression against the 5.3.0.5 executable on Windows.
- Core was tested under Linux; the x64 EXE requires Windows CI compilation and then user-side visual/functional testing.
- The current engine enumerates directories sequentially, but processes candidate files in parallel. Parallel enumeration is planned.
- No index/cache yet. Duplicate results are kept in memory; processing extremely large trees needs benchmark testing.
- Timestamp behavior is approximate: differences in the original 5.3.0.5 rules must be checked using the same input dataset.
- Duplicate hard links, symlink/reparse handling, live-changing files, and unreadable files need further large-scale tests before production use.
- Group sorting, property dialogs, advanced preview formats, original settings sub-pages, and full keyboard accessibility are still incomplete.

## Reference software

The reference application's proprietary EXE, BPL/DLL components, and translations are not part of this source repository. `src/win32/app.ico` is extracted from the reference executable provided by the user and should not be redistributed without the necessary rights. No other original files are embedded.
