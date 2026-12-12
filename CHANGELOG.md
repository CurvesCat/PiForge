# Changelog

All notable changes to PiForge. Dates are YYYY-MM-DD.

## v0.3.1 — 2026-12-13

The Apple-restyle pass and the honest window silhouette.

### UI

- Native number spinners removed; the algorithm picker is now a custom
  listbox drawn as a translucent vibrancy sheet (the native popup cannot be
  themed). Keyboard-operable: Enter/Space open, arrows move, Escape closes.
- Surfaces deepened toward the owner's OLED reference; motion retuned to
  Apple's documented curves (Core Animation easeIn/easeOut, the SwiftUI
  smooth spring) with HIG-band durations.
- Window lifecycle is animated before it is commanded: minimize, restore and
  close each play a short transition, and everything collapses under
  `prefers-reduced-motion`.

### Host

- The window silhouette now rounds with no painted frame border and no
  invisible resize margin. `WM_NCCALCSIZE` folds the sizing-frame margin
  back into the client area, so window-region captures no longer pick up the
  desktop behind it as a stray coloured band.
- Fixed a dead P/Invoke: the previous `DwmSetWindowCornerPreference` import
  named a function dwmapi.dll does not export; every call threw
  `EntryPointNotFoundException` and was swallowed. The real
  `DwmSetWindowAttribute` is used now (corner preference, immersive dark
  mode, border colour none).

### Packaging

- `tools/package-release.sh` publishes the self-contained single-file host
  itself, so a bundle can never lag the code, and stages the engine at
  `build/pi_engine.exe` — the path the host actually resolves; the previous
  `engine/` layout made extracted bundles fail to find the engine.
- Release directory selection switched from lexicographic to version sort
  (`Release9` no longer outranks `Release17`).

### Audit fixes (pre-release review)

- Engine: `run_machin` freed `mpz_get_str`'s buffer through the CRT instead
  of GMP's allocator hook, inflating every later heap reading. Run durations
  are now measured per run instead of since process start, so throughput
  figures are honest. The self-check no longer prints an affinity-mask
  "pass" that was never probed.
- Engine: `race_lane` telemetry carries each lane's digit count; the race
  chart shows it, so the capped Machin lane can no longer read as a fair
  contest at full width.
- Host: endless-mode digit accumulation accepts only bulk `digits` records;
  spigot `sdigits` fragments previously interleaved into `pi-endless.txt`
  and would have corrupted the exported expansion.
- Host: engine stdout handling is generation-guarded and exception-safe; a
  dead pipe or an OOM line can no longer take the host down. An engine that
  exits with an unexpected code now reports an `error` event instead of
  leaving the instrument stuck on "computing".
- Host: export in endless mode returns the on-disk expansion instead of
  writing a "3." stub file; the race command clamps its digit input; BBP
  runs now send `--position` so the target field means what it says; boot
  telemetry emitted before the page exists is buffered and replayed instead
  of dropped; the maximizable style was dropped (a maximized borderless
  window with a folded frame clips at the screen edges).
- UI: the self-check verdict starts false and only `boot_done` may set it;
  the duplicate `rung` case (which froze the header in English) is merged;
  starting a run clears the rolling stream window and all readouts, so a
  second run cannot inherit the first run's numbers.

## v0.3.0 — 2026-12-12

Endless verified pi instrument.

- Endless mode: precision ladder doubling toward the 1e9 cap, emitting only
  newly resolved tails, then a perpetual BBP audit sweep.
- Gibbons unbounded spigot streams exact decimal digits continuously;
  `stream_verify` cross-audits the stream against the verified bulk
  expansion (32,060-digit agreement observed).
- Parallel segmented binary splitting with a balanced tree merge: measured
  4.57x at 10M digits (12,986.5 ms -> 2,843.1 ms) at an identical checksum.
- Integer-sqrt scaling constant computed concurrently with the series.
- Boot self-check: unskippable, 30 s floor, dense with real measurements.
- .NET 10 WinForms + WebView2 frameless host, NDJSON bridge, LibreHardware
  Monitor sensors with honest `unavailable` degradation, single-instance
  guard that retires stale engines.
- Bilingual zh/en interface; Modrinth-derived dark design language with a
  blue brand accent.
- Fixed an LLP64 truncation (`640320^3/24` passed through a 32-bit
  `unsigned long`) that made pi correct to only ~5 digits; caught by the
  dual-engine cross-verification.

## v0.2.x — 2026-12-12

- Native engine: Chudnovsky, Machin arctan cross-check, BBP hex extraction.
- NDJSON telemetry protocol, tri-state `verified` field, FNV-1a checksums.
- First UI generations and the design-direction contract.
