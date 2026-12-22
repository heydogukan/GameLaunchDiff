# Changelog

## 1.0.0

First stable Windows x64 release of the snapshot/diff CLI.

- Validated, staged snapshot replacement protects previous snapshots on failure.
- Strict JSON validation, Unicode path handling, bounded parser depth and input size.
- Capture elevation metadata and comparison suppression when access levels differ.
- Structured JSON process/service records, timestamps, warnings, reason fields and report schema version.
- Optional `--strict` exit code for partial inventory/comparison.
- Safer PID creation-time matching and duplicate driver/service handling.
- Terminal control-character escaping for untrusted snapshot text.
- Expanded core tests, Windows process lifecycle tests, and gated CI release automation.
- Retains compatibility with 0.1.0 schema-v2 snapshots.

## 0.1.0

Initial preview: process, service and loaded-driver snapshots and comparison, JSON output, and Windows CI.
