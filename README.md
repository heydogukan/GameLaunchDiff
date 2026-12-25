# GameLaunchDiff

A lightweight, portable Windows CLI that compares system snapshots before and after a game launch. Designed for game startup diagnostics, Windows process and service monitoring, driver inventory, and anti-cheat compatibility troubleshooting.

[![Build and test](https://github.com/heydogukan/GameLaunchDiff/actions/workflows/windows-build.yml/badge.svg)](https://github.com/heydogukan/GameLaunchDiff/actions/workflows/windows-build.yml)
[![Release](https://img.shields.io/github/v/release/heydogukan/GameLaunchDiff)](https://github.com/heydogukan/GameLaunchDiff/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

GameLaunchDiff helps game developers, support teams and security researchers understand what changed when a game or launcher started. It captures point-in-time inventories using read-only Windows APIs and compares them offline. No installer, injected code, kernel driver, network connection, or external runtime is required for the MSVC release build.

## Quick start

Download **GameLaunchDiff-windows-x64.zip** from [the latest release](https://github.com/heydogukan/GameLaunchDiff/releases/latest), extract it, and open PowerShell in the extracted directory.

```powershell
# Before opening a game
.\GameLaunchDiff.exe capture before.json

# Open the game and wait for it to finish loading
.\GameLaunchDiff.exe capture after.json

# Compare the two captures
.\GameLaunchDiff.exe diff before.json after.json

# Machine-readable JSON report (UTF-8)
.\GameLaunchDiff.exe diff before.json after.json --json

# Require every inventory category to be comparable
.\GameLaunchDiff.exe diff before.json after.json --json --strict
```

Example output (illustrative, not a real game report):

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

Use `Get-FileHash .\GameLaunchDiff-windows-x64.zip -Algorithm SHA256` to compare the downloaded archive against the SHA256SUMS.txt attached to the release. The software is not Authenticode-signed; an unsigned executable may prompt Windows reputation warnings.

## Features

| Inventory | Information and comparison |
| --- | --- |
| Processes | PID, parent PID, executable name and creation time when queryable; added and removed process identities, with PID-reuse handling |
| Services | Service name, state and type; newly visible, missing and state/type changes |
| Loaded kernel drivers | Image paths; added and removed paths |
| Capture metadata | UTC timestamp, capture elevation when known, completeness flags and warnings |
| Reports | Human-readable text or structured JSON; timestamps, per-category comparison status, warning messages and typed process/service records |

The capture command stages and validates its JSON in the destination directory before replacing an existing snapshot. Invalid or incomplete inventory categories are never treated as wholesale deletions during a comparison.

### JSON integration

Snapshots use schema version 2 (compatible with v0.1.0 snapshots). Process creation times are decimal strings containing Windows FILETIME values, or null if unavailable. The new optional `elevated` metadata records the capture token's elevation. The comparison report includes `report_schema_version: 1`, each category's `comparable` flag and `reason`, text `added`, `removed`, and `changed` arrays, and typed `added_records` / `removed_records` for processes and services. Services also include `changed_records` with before/after objects. Driver changes contain paths. Warnings and timestamps are included in JSON.

Example of an added process record (illustrative):

```json
{"pid":8132,"parent_pid":4120,"name":"game.exe","created":"134109216000000000"}
```

### Exit codes

| Code | Meaning |
| --- | --- |
| 0 | Successful capture or comparison, which may contain explicitly warned partial categories |
| 1 | Invalid CLI usage |
| 2 | I/O or snapshot-format error |
| 3 | A category is incomplete or non-comparable when `--strict` is requested |

`--strict` is available for both capture and diff, and does not delete the partial JSON output. For JSON output, diagnostics go to stderr, leaving stdout machine-readable.

## Build from source

Target: Windows 10/11 x64. Prerequisites: Visual Studio 2022 or newer C++ desktop tools and CMake 3.20+.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\tests\cli_smoke.ps1 -Exe .\build\Release\GameLaunchDiff.exe -Fixture .\build\Release\gld_test_process.exe
```

Executable: `build/Release/GameLaunchDiff.exe`.

The JSON and diff engine is platform-independent and can be tested on Linux with a C++20 compiler:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

The release workflow builds and runs automated tests on Windows Server 2022 and 2025 GitHub-hosted runners, including a real benign process launch/exit fixture, and validates the portable core on Linux. This is not a claim of verification against every Windows desktop build or commercial game.

See [CONTRIBUTING.md](CONTRIBUTING.md) for development, testing, issue-reporting and pull-request guidelines.

## Diagnosing partial captures

If `capture --strict` or `diff --strict` exits with code 3, the JSON file or report
was still produced. Check the capture's `warnings` and `*_complete` flags or the
comparison report's category `comparable` and `reason` fields before interpreting
any missing changes:

```powershell
$snapshot = Get-Content .\before.json -Raw | ConvertFrom-Json
$snapshot.warnings
$snapshot | Select-Object processes_complete, services_complete, drivers_complete, elevated

.\GameLaunchDiff.exe diff before.json after.json --json |
    ConvertFrom-Json |
    Select-Object -ExpandProperty drivers |
    Select-Object comparable, reason
```

If a driver inventory is unavailable, rerun captures under the **same** account
and elevation and consult the driver-API limitation below. The tool deliberately
does not enable debug privileges. If a problem persists, share only a minimal,
synthetic reproduction as described in [CONTRIBUTING.md](CONTRIBUTING.md).

## Permissions, accuracy and limitations

- Read-only Windows APIs: no injection, memory scanning, service/driver modification, driver installation, or anti-cheat bypass.
- On Windows 11 24H2 and later, the loaded-driver API may return null addresses if SeDebugPrivilege is not enabled. GameLaunchDiff reports the category as unavailable and does not enable debug privileges. See [Microsoft's API documentation](https://learn.microsoft.com/windows/win32/api/psapi/nf-psapi-enumdevicedrivers).
- Windows service enumeration can silently omit services that the caller lacks permission to query. Use the same account, machine, boot session and elevation for both captures. Differing known elevations suppress service and driver comparisons. Same elevation does not guarantee identical access. See [service enumeration documentation](https://learn.microsoft.com/windows/win32/api/winsvc/nf-winsvc-enumservicesstatusexw).
- If an inventory category is incomplete in either snapshot, comparison of that category is suppressed. Process creation times can still be unavailable; matching PID, name and parent is then best effort and such matches are counted as uncertain.
- Captures are sequential, non-atomic observations. They cannot record short-lived activity that occurs between captures or reliably establish causal relationships with a game.
- Driver paths and service names are compared case-insensitively for ASCII characters. Driver inventories are path-based, not hashes. Differences alone do not prove cheating or malware.
- Snapshot files contain local software names, service names and system paths. Review them before sharing. GameLaunchDiff does not upload or transmit snapshot data.
- Expect normal environmental noise from unrelated background applications.

See [CHANGELOG.md](CHANGELOG.md) for release history and [SECURITY.md](SECURITY.md) for reporting.

## License

MIT. See [LICENSE](LICENSE).
