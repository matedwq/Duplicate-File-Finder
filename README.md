# Dublicate File Finder — development archive

This is the consolidated development branch for Dublicate File Finder. It retains the full development history, source code, tests, build scripts and documentation needed to continue development. The production branch [main](https://github.com/matedwq/Duplicate-File-Finder/tree/main) remains a clean, self-contained stable source tree.

## Project status

- Stable release: [0.4.13](https://github.com/matedwq/Duplicate-File-Finder/releases/latest).
- Native Windows AMD64 and ARM64, C++20 / Win32.
- Qualification: 16/16 native tests and 11/11 asset checks.
- Release builds: 657,920 bytes (AMD64), 672,256 bytes (ARM64).

## Development resources

- [Changelog](CHANGELOG.md)
- [Development build and verification guide](docs/BUILD_AND_VERIFICATION.md)
- [Release qualification](docs/RELEASE_0.4.13_QUALIFICATION.md)
- [Interface development record](docs/reference-layout.md)
- [Archive and continuation guide](docs/ARCHIVE.md)
- [Test suite](tests/)
- [Native Windows CI](.github/workflows/windows.yml)

Start future development from this branch or a new branch based on it. Keep tests, qualification records and development tooling outside main. Publish only qualified production sources to main and keep release assets aligned with the stable tag. Historical release automation remains accessible in Git history; it must not be rerun as a current publishing workflow.

All project documentation is in English. Project code is licensed under [MIT](LICENSE), copyright 2026 matedwq.
