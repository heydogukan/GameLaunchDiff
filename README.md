# GameLaunchDiff

A lightweight, portable Windows CLI for comparing system state before and after a game launch.

[![Windows build](https://github.com/heydogukan/GameLaunchDiff/actions/workflows/windows-build.yml/badge.svg)](https://github.com/heydogukan/GameLaunchDiff/actions/workflows/windows-build.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

GameLaunchDiff helps game developers, support teams and security researchers troubleshoot game startup, anti-cheat compatibility and unexpected background software. No installation, kernel driver or external runtime dependency is required for the MSVC release build.

## Quick start

Download the Windows x64 ZIP from [Releases](https://github.com/heydogukan/GameLaunchDiff/releases) when a build is available, extract it, and open PowerShell in the extracted directory.

```powershell
# Before opening a game
.\GameLaunchDiff.exe capture before.json

# Open the game and wait for it to finish loading
.\GameLaunchDiff.exe capture after.json

# Compare the two captures
.\GameLaunchDiff.exe diff before.json after.json

# Machine-readable output
.\GameLaunchDiff.exe diff before.json after.json --json
```

Example output (illustrative):

```text
GameLaunchDiff - snapshot comparison

Processes: 2 added, 0 removed, 0 changed
  + game.exe (PID 8132)
  + game-launcher.exe (PID 9256)

Services: 0 added, 0 removed, 1 changed
  ~ ExampleService: stopped -> running (type 16 -> 16)

Loaded drivers: 1 added, 0 removed, 0 changed
  + \SystemRoot\System32\drivers\Example.sys

Changes alone are not evidence of cheating.
```

## What is recorded?

| Inventory | Information and comparison |
| --- | --- |
| Processes | PID, parent PID, executable name and creation time when queryable; added and removed process identities |
| Services | Service name, state and type; registrations, removals and state/type changes |
| Loaded kernel drivers | Image paths; added and removed paths |
| Capture metadata | UTC timestamp, schema version, completeness flags and warnings |

Snapshots use JSON schema version 2; creation times are decimal strings containing Windows FILETIME values, or null if unavailable. The preliminary schema v1 prototype is not compatible; recapture snapshots with this version.

## Build from source

Prerequisites: Windows 10/11 x64, Visual Studio 2022 C++ desktop tools and CMake 3.20+.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Executable: `build/Release/GameLaunchDiff.exe`.

The JSON and diff engine is platform-independent and can be tested on Linux with a C++20 compiler:

```bash
g++ -std=c++20 -Isrc src/snapshot.cpp tests/snapshot_tests.cpp -o gld_tests
./gld_tests
```

## Permissions and limitations

- Normal user-mode, read-only Windows API calls; no injection, memory scanning, service/driver modification or anti-cheat bypass.
- More information may be visible in an elevated session. On newer Windows versions, loaded-driver enumeration can be restricted even when the process is elevated. The tool does not enable debug privileges.
- If a category is incomplete in either snapshot, comparisons for that category are suppressed, rather than interpreting unavailable entries as removals. Warnings are saved in each snapshot and printed to stderr.
- Process creation time can be unavailable. For those identities, matching PID, name and parent is a best-effort fallback, and the report counts such matches as uncertain. Captures are not atomic; system state can change during enumeration.
- Point-in-time snapshots cannot observe short-lived activity between captures. Compare snapshots from the same Windows machine and boot session.
- Driver paths and service names are compared case-insensitively for ASCII characters. Driver inventories are path-based, not binary hashes.
- Snapshot files may reveal private software and system paths. Inspect them before sharing.
- Exit codes: 0 for successful capture or comparison (including explicitly warned partial captures), 1 for invalid CLI usage, 2 for I/O or snapshot-format errors.

## License

MIT. See [LICENSE](LICENSE).
