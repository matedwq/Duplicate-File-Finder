# Dublicate File Finder — development history through 0.4.4

## 0.4.4

- Checking or clearing a folder applies to its loaded descendants. Newly expanded nodes inherit their parent's state. Partial selection uses a square, and clicking it selects the whole branch.
- Excluded subtrees are skipped during scanning. Explicitly checked descendants can be included again, and the chosen parent's own files stay in scope. F5 preserves these rules.
- Clearing the final checkbox does not immediately reselect its highlighted folder. Clicking a folder name still allows selection without checkboxes.

## 0.4.3

- Changed visible interface text to Segoe UI 9 pt and headings to 12 pt. Taller explanation controls accommodate the font. Dialog templates retain Tahoma 9 pt as the basis for dialog units.
- Made the Settings window about 30% smaller and centered it over the main window. Kept both languages and the 1–128 worker setting.

## 0.4.2

- Reduced the deletion confirmation area by about 30% and enlarged the progress dialog by about 10% from 0.4.1.
- **Select** leaves the top displayed file unchecked in each group. Selecting again uses the current order. Sorting preserves checks already assigned to files.

## 0.4.1

- Increased drive tree rows to 22 logical pixels at 96 DPI.
- Reduced the deletion progress, summary, and About windows by about 30% in total area. About is centered, and long error reports can expand the dialog.
- Removed locking and copying on every progress path. The worker publishes numeric snapshots every 64 files and exact final counts. The interface samples one file name every 500 ms and skips unchanged values. Completion is immediate and Stop is checked between file operations.
- Added a native Windows benchmark using seven alternating pairs of 4,096 deletions with and without progress. It excludes fixture creation and scanning, verifies retained copies, checks a median time ratio of at most 1.10, and exports wall time and CPU time to CSV. Results depend on the system and storage.

## 0.4.0

- Added Select All, Deselect All, Invert Selection, and Refresh (F5) to the drive context menu. Refresh preserves checks, selection, and expanded branches.
- The main part of the Select button checks all but one copy per group. Its arrow opens the menu.
- Added native confirmation, progress, and completion dialogs. Deletion runs separately from the GUI and Stop ends work after the current file operation.
- The report shows deleted, selected, failed, and unprocessed counts and the deletion method. The results list is cleared and the counters are retained.
- Defaulted to 8 worker threads and retained previously saved settings.
- Windows GUI tests cover tree refresh and selection, split button actions, all three deletion dialogs, cancellation, early stop, partial failures, and rejection when the retained copy changes.

## 0.3.3

- Disabled the minimum size filter at startup so small files are included.
- A confirmed deletion clears stale results and opens a summary with search totals, deletion and error counts, and Search Again. Canceling confirmation keeps the list.
- Native tests delete temporary fixtures, verify that retained files survive, check that resizing does not restore stale rows, and cover partial failure on a read-only file.

## 0.3.2

- A checked folder takes priority. With no checks, a highlighted folder provides its stored Unicode path. Highlighting the disk list heading does not select all drives.
- Search defaults to all file types and ignores names and dates. Permanent deletion is the default and still requires confirmation.
- Native tests check the defaults, Unicode folder expansion and selection, and scanning files with different names and dates. Windows test sources use UTF-8.

## 0.3.1

- The app paints alternating light peach and white group backgrounds while keeping native headers, scrolling, checkboxes, and selection.
- Expanding or collapsing a folder repaints the tree without obscuring drives below it.
- Fonts and images are released after destroying the child controls and before GDI+ shutdown.
- Added Windows CTest coverage for common control pixels, scrolling, a 96-file group, sorting, and checkbox assignments. GitHub Actions saves test screenshots.

## 0.3.0

- Refined the drive pane, toolbar, wizard spacing, and footer buttons. Embedded the reference tree and summary backgrounds and the hint and search icons.
- Results show grouped rows, file type icons, readable sizes, and timestamps with seconds. The View menu and column headers sort entire groups and preserve per-file checks. The footer supports selection and Recycle Bin or permanent deletion.
- A dedicated no-matches page shows counters and Search Again.

## 0.2.0

- Added parallel directory traversal, sampling, full hashing, and final byte comparison. Multiple workers can verify one large duplicate group. The configurable range is 1–128.
- Avoided repeated physical file counting across overlapping roots and hard links. Skipped symlinks and Windows reparse points, including junctions.
- Rechecked file identity, size, and dates at each stage and excluded changed files. Added worker exception handling.
- Refined geometry and labels using the 5.3.0.5 reference resources. Added file type icons and commands to open folders and properties.
- Linked the C++ runtime statically, linked thread support explicitly, and required Windows x64.

## 0.1.0

- First standalone Windows x64 prototype in C++20 and Win32, with a drive tree, search wizard, and result list.
- Added English and Russian, saved language preferences, and the 1–128 worker setting.
- Added file type and size filters and name and date options.
- Hashed candidates in parallel and verified matches byte for byte. Directory traversal was sequential in this version.
- Added manual and group selection, confirmed Recycle Bin or permanent deletion with one copy retained, progress, cancellation, and read-error reports.
- Added File → Exit, Help → About, language and thread settings, and a one-EXE Windows GitHub Actions build.
