# Contributing to GameLaunchDiff

Thanks for helping improve GameLaunchDiff. The project is a read-only Windows
diagnostics CLI; changes should preserve existing snapshot compatibility and
avoid making claims that a change proves cheating or malware.

## Before you start

- Search existing issues and pull requests. For a bug, include the GameLaunchDiff
  version (`GameLaunchDiff.exe --version`), Windows version, expected and actual
  behavior, and steps to reproduce. A small **synthetic** snapshot is preferable
  to a full machine inventory.
- Review [SECURITY.md](SECURITY.md) before reporting a vulnerability. Do not
  disclose sensitive system inventories, private paths, credentials, or exploit
  details in a public issue.
- For a larger feature or a snapshot/report schema change, open an issue to
  discuss compatibility and scope before implementation.

## Build and test

Use CMake 3.20+ and a C++20 compiler. On Windows, install Visual Studio 2022+
with C++ desktop tools and run from PowerShell:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\tests\cli_smoke.ps1 -Exe .\build\Release\GameLaunchDiff.exe -Fixture .\build\Release\gld_test_process.exe
```

On Linux, the platform-independent snapshot/diff core can be tested without
the Windows capture executable:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Windows CI also runs a standard-user capture test on a disposable runner,
Windows Server 2022/2025 builds, and Linux address/undefined-behavior sanitizer
tests. These checks do not substitute for testing a Windows-specific change on
an appropriate Windows system.

## Prepare a pull request

1. Branch from the current `main`; keep the pull request focused on one change.
2. Add or update regression tests for behavior changes. Use synthetic snapshots
   or the benign process fixture in `tests/`, not data from a real user's system.
3. Preserve schema-v2 snapshot reading, report-schema-v1 fields, CLI exit codes,
   and the read-only behavior unless a deliberate compatibility change has been
   discussed.
4. Run the relevant tests above and describe what you ran, what you could not
   run, and any remaining limitations in the pull request.
5. Wait for the CI checks to pass before merging. Do not bump the stable version,
   recreate a release, or edit release artifacts as part of an unrelated change.

The release workflow runs on `main` after its tests pass. When the current
version's release already exists, it leaves that release and its assets alone.
