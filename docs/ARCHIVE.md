# Archive and continuation guide

The archive consolidates the full Git ancestry of the following previously separate branch heads and the stable root. The archive commit uses the qualified development tree as its content base, not a blind merge of obsolete files.

| Previous branch | Preserved commit |
| --- | --- |
| v0.4.13_MIT_About_Embedded_Resources | [2cc21956440aba13bf86ab762ce55159dbb8bdc1](https://github.com/matedwq/Duplicate-File-Finder/commit/2cc21956440aba13bf86ab762ce55159dbb8bdc1) |
| codex/classic-ui-parallel-engine | [c2284f5720e8184ad291e1ee1077a2c42f6bd56c](https://github.com/matedwq/Duplicate-File-Finder/commit/c2284f5720e8184ad291e1ee1077a2c42f6bd56c) |
| main (stable root before archive link update) | [45a4269e1d5cb89c88ddc1ecd532178a376392ae](https://github.com/matedwq/Duplicate-File-Finder/commit/45a4269e1d5cb89c88ddc1ecd532178a376392ae) |

The original branch snapshots are available at their commit IDs. The earlier classic interface documentation is available at [the historical tree](https://github.com/matedwq/Duplicate-File-Finder/tree/c2284f5720e8184ad291e1ee1077a2c42f6bd56c/docs). Git history also retains previous release workflows, source versions, and historical documentation. Retired release workflows were removed from the active archive tree to prevent accidental republishing.

## How to continue

1. Check out archive or branch from it.
2. Implement changes and run the native AMD64/ARM64 test suite. Keep the asset check and performance gates intact unless an explicitly justified change requires updating them.
3. Record changes in CHANGELOG.md and qualification results in docs.
4. Assemble a clean production tree from the qualified sources without tests, development docs or workflow files.
5. Publish main as a parentless root if required by the owner; verify the stable tag and source archive match the production tree. Keep the released EXE bytes and checksums aligned.
6. Preserve all new development commits on archive.

The archive must never be merged into main as a development tree. Historical external CI logs and artifacts may expire under GitHub retention settings; the repository retains its written qualification records and source-level test procedures.
