# Classic interface reference (historical 0.4.4 branch)

The reference is `DuplicateFileFinder.exe` from the user-provided `DFF.zip`. Binary Delphi DFM forms were read from PE resources; machine code was not decompiled. The original page captions, checkbox labels, explanations and selection commands were read from the `duplic.exe` module tables in `enu.lng` and `rus.lng`.

| Resource | Reference values at 96 DPI | Application |
| --- | --- | --- |
| TFRMMAIN | Left pane 200 px; splitter 3 px; toolbar 30 px; status 21 px; Tahoma -11 | DFM basis; 0.3.0 adjusts initial pane to 520 px from screenshots (about 650 px at 125% DPI). |
| TFRMPAGEOPTIONS | Heading (35,25); description (35,70); subheading (35,117); line y=137 | Wizard spacing. |
| TFRMPAGEOPTIONS | Radio (20,25), (20,57); icons (35,88+24*n); checks (57,88+24*n) | File type layout; PNGs from Picture.Data. |
| TFRMPAGESIZEOPTIONS | Minimum enabled, value 1, MB | Original form values before runtime changes. |
| TFRMPAGEOTHEROPTIONS | Independent name and date checkboxes | Third wizard page. |
| TFRMPAGEDELETEOPTIONS | Recycle Bin, recovery center, permanent | Recovery center excluded by requirement. |
| TFRMPAGEDUPLICATES | List fills center pane | Separate prototype preview pane removed. |

The existing `src/win32/app.ico` matches MAINICON. Five PNGs in `src/win32/assets` came from TFRMPAGEOPTIONS. The original EXE, DLL, BPL and LNG files are not included. Version 0.3.0 also uses AXTREEVIEWBACKGROUND, AXWATERMARKIMAGE, AXHINTBARINFO and AXHINTBARCLOSE from AxComponents20.bpl, and the first ilToolbarIcons icon from the main form. Only the corresponding images are embedded. The owner subsequently confirmed distribution rights.

DFM extraction does not establish full visual parity: runtime geometry, DPI, theme, fonts, toolbar, menus, settings and localized text require a side-by-side Windows comparison.

## Layout and verification history

### 0.3.0

Wine verification used three groups of 2/3/2 files. Pixel checks on real ListView confirmed alternating #FFFFFF / #FFE8D6, consistent background within each group, group sorting by name and preserved file checks. Verified 300000 bytes displayed as 292.97 KB, the no-match page without stale list or wizard buttons, and scanning a separate test drive.

### 0.3.1

The first group is peach even if it is the only group. Results use LVS_OWNERDRAWFIXED with explicit row backgrounds rather than NMLVCUSTOMDRAW::clrTextBk. Removed tree FillRect after item painting; skip watermark if coordinates are not ready and repaint after TVN_ITEMEXPANDEDW. Native tests in tests/win32_gui_tests.cpp inspect actual ListView and TreeView pixels through Windows CTest.

### 0.3.2

Without checked roots, the highlighted folder uses the saved std::filesystem::path in TVITEMW::lParam, preserving UTF-16. The windows_gui_rendering test runs a complete begin_scan using Windows messages on a nested Unicode path containing spaces, checks selection precedence and verifies defaults.

### 0.3.3

Deletion uses the classic summary page with a completion heading and counters. Original search statistics remain; stale rows and checkboxes are destroyed. Canceling confirmation is not a deletion. Partial failure shows the undeleted count. Unicode tests use small files to cover the disabled default size threshold.

### 0.4.0

Native confirmation, progress and completion windows use a system information icon, white content, gray footer, and a blue progress header with current path, progress bar and Stop. RU/EN text and buttons, automatic expansion for long errors, tree context menu and split Select button retain the classic layout.

### 0.4.1

Tree rows use 22 logical pixels at 96 DPI. Progress 270x116 to 226x94 DLU, summary 300x116 to 251x94 DLU, and About 295x135 to 247x110 DLU reduce overall area to about 70% while retaining font size. Native GUI tests check actual window bounds, centered About, unchanged-name update suppression and deletion/stop scenarios; long errors still expand vertically.

### 0.4.2

Confirmation 300x110 to 251x89 DLU (about 30% smaller including frame); progress 226x94 to 238x99 DLU (about 10% larger). Native tests cover dimensions, cancel/confirm, and retaining the top displayed copy before and after sorting.

### 0.4.3

Visible text uses Segoe UI 9 pt and headings 12 pt based on a user Windows screenshot, rather than a claim about binary DFM font settings. The original forms use Tahoma/MS Sans Serif -11 and do not describe all runtime styling. Settings 335x170 to 281x138 DLU reduces framed area by about 30% and centers over the main window. Dialog templates retain their DLU base while controls use Segoe UI 9 pt.

### 0.4.4

Tree states: unchecked, checked, partially selected. A directory selection determines its own files and unloaded children; differing loaded descendants display a square. All subfolders can be excluded while keeping the parent's own files. Expansion does not traverse the entire tree in advance. F5 restores explicit includes/excludes. Windows TVS_EX_PARTIALCHECKBOXES provides the state icons. Native tests exercise hit targets, Space, inheritance, partial selection, F5 and scanning excluded/reincluded nested branches. Engine tests repeat boundary cases at 1/128 workers and ensure a sibling with a matching name prefix is not excluded.

See [development history](CHANGELOG.md) for version details.
