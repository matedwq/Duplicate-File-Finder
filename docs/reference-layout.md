# Interface reference and asset provenance

The layout reference was version 5.3.0.5 of `DuplicateFileFinder.exe` from the user-supplied `DFF.zip`. The project inspected binary Delphi form resources in the PE resource table. Labels for pages, checkboxes, explanations, and selection commands came from the `duplic.exe` sections of `enu.lng` and `rus.lng`. The application logic was written independently.

| Resource | Reference measurements at 96 DPI | Application |
| --- | --- | --- |
| `TFRMMAIN` | 200 px left pane, 3 px divider, 30 px toolbar, 21 px status bar, Tahoma at −11 px | In 0.3.0 the initial pane width was adjusted to 520 px using screenshots, equivalent to about 650 px at 125%. |
| `TFRMPAGEOPTIONS` | Title (35,25), description (35,70), caption (35,117), rule at y=137 | Search wizard spacing. |
| `TFRMPAGEOPTIONS` | Radio buttons (20,25) and (20,57), icons (35,88+24*n), checkboxes (57,88+24*n) in the center panel | File type controls and PNGs from `Picture.Data`. |
| `TFRMPAGESIZEOPTIONS` | Minimum size enabled at 1 MB | Form defaults before any runtime adjustments. The current app starts with the minimum filter disabled. |
| `TFRMPAGEOTHEROPTIONS` | Separate name and date checkboxes with explanations | Third wizard page. |
| `TFRMPAGEDELETEOPTIONS` | Recycle Bin, Rescue Center, and permanent removal | The current app offers Recycle Bin and permanent removal. |
| `TFRMPAGEDUPLICATES` | List occupies the center panel | The separate preview pane from the early prototype was removed. |

The repository's `src/win32/app.ico` matches the supplied executable's `MAINICON`. The app embeds five file type PNGs from `TFRMPAGEOPTIONS`, plus the `AXTREEVIEWBACKGROUND`, `AXWATERMARKIMAGE`, `AXHINTBARINFO`, and `AXHINTBARCLOSE` images from `AxComponents20.bpl` and the first icon from the main form's `ilToolbarIcons`. The original EXE, DLL, BPL, and LNG files are excluded from the source tree and release package.

Form resources describe design-time layout. Runtime styling, DPI, themes, and installed fonts also affect the result, so the measurements alone cannot establish a full visual match.

## Layout and native verification by version

### 0.3.0–0.3.3

- **0.3.0.** Wine checks used groups of 2, 3, and 2 files on a separate test drive. Pixel checks covered white and light peach (`#FFE8D6`) group backgrounds, stable per-file checks after sorting, the 300,000 byte → 292.97 KB display, and the separate no-matches page.
- **0.3.1.** `LVS_OWNERDRAWFIXED` paints each result row so even a single group starts peach. The tree skips its watermark while item coordinates are unavailable, then repaints after `TVN_ITEMEXPANDEDW`. The Windows CTest suite uses real ListView and TreeView controls and checks their pixels.
- **0.3.2.** With no checked roots, the scan uses the highlighted item's saved UTF-16 `std::filesystem::path` from `TVITEMW::lParam`. The native test expands a nested Cyrillic folder with spaces and invokes `begin_scan` through the normal UI flow. It checks both selection methods and checkbox precedence.
- **0.3.3.** The no-matches summary layout is reused after deletion. It preserves search counters and shows removal failures while discarding stale results. Canceling confirmation preserves the list. The Unicode search fixture uses small files to exercise the disabled minimum filter.

### 0.4.0–0.4.3

- **0.4.0.** Added native deletion confirmation, progress, and completion dialogs. Confirmation and completion use a system information icon, white text area, and gray footer. Progress shows a blue header, current path, bar, and Stop. Long reports grow to fit. The dialogs support English and Russian.
- **0.4.1.** Tree rows use a 22 px pitch at 96 DPI. Dialog templates changed from 270×116 to 226×94 DLU for progress, 300×116 to 251×94 for completion, and 295×135 to 247×110 for About. Including the frame and title bar, this targets about 70% of the old area. Tests cover actual outer dimensions, About centering, progress updates, and stopping.
- **0.4.2.** Confirmation changed from 300×110 to 251×89 DLU (about 30% smaller overall), and progress changed from 226×94 to 238×99 DLU (about 10% larger overall). Native tests cover both sizes, cancellation, confirmation, and retaining the top displayed copy under different sort orders.
- **0.4.3.** Visible text uses Segoe UI 9 pt and headings use 12 pt. The reference DFM contains Tahoma or MS Sans Serif at −11 px. The centered Settings template changed from 335×170 to 281×138 DLU, about 30% smaller including the frame. The template font still defines dialog units.

### 0.4.4–0.4.7

- **0.4.4.** The native tree uses `TVS_EX_PARTIALCHECKBOXES`. A directory selection applies to its files and to unloaded children, and differences among loaded descendants produce the partial square. F5 restores explicit inclusions and exclusions. Tests cover clicks, Space, inheritance, refresh, and nested scan boundaries at 1 and 128 workers, including a sibling with the same path prefix.
- **0.4.5.** The four ListView widths are captured before recreation and restored afterwards. A separate process verifies the defaults on restart.
- **0.4.6.** Sorting updates virtual rows, `HDF_SORTUP` and `HDF_SORTDOWN`, and menu marks while preserving handles, focus, and selection. Redraw is suspended while swapping rows. Native tests track `HWND`, `HMENU`, `WM_SIZE`, and `WM_DESTROY` and verify scroll position, column widths, and checks.
- **0.4.7.** Search Again changes the right pane with the main window temporarily held from repainting. It changes the menu in place and re-enables the tree. Native tests track layout and paint messages from three result states and verify that new folders appear after F5.

### 0.4.9–0.4.12

- **0.4.9.** The hint uses the 50×36 `AXHINTBARINFO` icon at an 8 px inset and starts its text at 72 px. Tahoma −11 is used for the hint and scan labels. The progress layout follows `TFRMPAGEPROGRESS` at 96 DPI with a 14 px bar, 20 px line spacing, and 20×20 controls separated by 5 px. Five engine stages appear as three user-facing steps. A paused bar uses `PBST_PAUSED` with a yellow fill. Workers wait on a condition variable between records and 64 KiB reads, leaving the UI and directory queue available.
- **0.4.10.** `PageUpdate` batches result and deletion panes. `SetMenu` is used during initial setup, and later menu changes happen in place. Canceling preparation with zero deletion attempts preserves the original ListView. Settings remain 281×138 DLU. The hidden folder filter uses `FILE_ATTRIBUTE_HIDDEN` for display and preserves invisible scan selection rules.
- **0.4.11.** Raised the caption 6 logical px, leaving a 3 px gap. The thin rule and both band edges used `COLOR_3DSHADOW`, avoiding dependence on the first `SS_ETCHEDHORZ` paint. German is embedded and English is the first-launch default.
- **0.4.12.** Removed the top band outline. At 96 DPI the 1 px rule is 5 px below the caption, the gray band starts 9 px below the rule, and its height including the bottom edge is 13 px (about 16 px at 125%). The band's top row shares the `COLOR_3DFACE` fill. The test verifies first paint and repaint.

### 0.4.13

The eleven referenced image files were relocated to `src/win32/embedded_images.h`. Native Win32 resources are reconstructed at configure time. PNGs were recompressed losslessly (all inflated scanlines and non-IDAT chunks unchanged); the ICO is byte-identical. The project code is licensed under MIT. The owner matedwq confirmed full rights to distribute the included resources on December 10, 2026. The original source provenance above is preserved as a development record; the build does not require the reference executable or its libraries.
