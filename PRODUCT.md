# Product

<!-- impeccable:product-schema 1 -->

## Platform

web

## Stack

Implemented as a dependency-free vanilla HTML/CSS/JS bundle in `ui/`, loaded by
a .NET 10 WinForms host through WebView2 in a frameless window, with the native
C++/GMP engine as a separate process over stdout. Fonts and KaTeX are
self-hosted so the runtime needs no network.

Deviation, disclosed: the owner's recorded preference was React + Tailwind CSS +
Magic UI. The first build shipped vanilla instead, to keep the runtime fully
offline and the build free of a Node toolchain on a machine where the interface
had to be delivered in one pass. This is an open decision, not a settled one:
porting the same design system to React + Magic UI remains available and would
not change the visual world recorded in DESIGN.md.

## Users

Primary: the owner of the machine. A technically fluent developer who works in English daily and drives the computation deliberately — selecting digit targets, algorithms and thread counts, and exporting results. This is an active console, not an ambient screensaver.

Secondary: an audience that never touches the software. They encounter it through screen recordings and screenshots the owner publishes. They are not expected to follow the mathematics; they are expected to conclude that the machine is doing serious scientific work.

## Product Purpose

PiForge drives a real arbitrary-precision pi computation to the limits of the host machine and renders that process as a live scientific instrument.

Success has two halves and both are required:

- The computation must be genuine and correct. No simulated numbers, no decorative placeholders standing in for real telemetry.
- The recording of it must read as a research workstation. The owner's stated test is that a viewer assumes real scientific computing is underway.

## Positioning

Most pi visualizers fake the spectacle: animated digits drifting over a gradient with no engine behind them. PiForge's telemetry is emitted by a verified native GMP engine, so every figure on screen — throughput, peak heap, per-stage progress, checksum, verification state — is a real measurement of work actually performed. A neighbouring product could imitate the visuals. It could not truthfully imitate the claim that the instrument is reading a live computation.

## Operating Context

- Windows 11, AMD Ryzen 9 8945HX (16 cores / 32 threads), 32 GB RAM, RTX 5070 Laptop.
- Launched with administrator elevation, which the owner has accepted, so hardware sensors (per-core temperature, fan speed, GPU load and memory) are readable in full rather than partially.
- Two distinct usage situations: driven interactively at the desk, and left running while recorded or screenshotted for publication.
- Everything lives on the D: volume. The C: volume must not be consumed by the project, its toolchain, or its package caches.
- The published repository is public and English-only. The running application is bilingual.

## Capabilities and Constraints

Implemented and verified:

- Chudnovsky binary splitting, parallelised by segment: 1e6 digits in 957.7 ms across 32 threads, 9.29 MB peak heap.
- Machin arctangent, as an independent cross-check and as a race baseline.
- BBP hexadecimal digit extraction at an arbitrary position.
- NDJSON telemetry events: init, plan, log, progress, verify, race_lane, bbp, digits, done, cancelled, error, plus endless-mode rung, rung_done, audit_sweep, hostinfo, selftest_result and sensors events.
- Endless mode: a precision ladder doubling from the requested start to the 1e9 cap, emitting only each rung's new tail, then a perpetual BBP audit sweep. It stops only on Abort or window close, which is the owner's stated requirement.
- Host bridge is push-based: page to host over postMessage, host to page over ExecuteScriptAsync. COM host objects were tried first and abandoned after member dispatch failed with 0x80070490 on this runtime.
- Single-instance host that retires stale instances and orphaned engines on launch.
- `--selftest` gates every build. `--verify` cross-checks a real run against the known constant and against Machin.
- Peak heap measured by hooking GMP's allocator, not by sampling the host process.

Constraints:

- No network access at runtime. Every font, library and asset is bundled locally.
- The visuals must not starve the compute threads. Rendering lives in the WebView2 process; the engine is a separate native process by design, and that separation is load-bearing.
- Digit target capped at 1e9, because the scaling step passes an exponent through a 32-bit `unsigned long` on LLP64 Windows.
- BBP capped at position 1e6; its modular exponentiation runs in double precision.
- Repository text is English only. Application UI text may be Chinese.

Undecided:

- Whether recordings are captured from inside the application or with external tools. Nothing in the design should assume either yet.
- The exact sensor set to display, pending what this specific laptop exposes through LibreHardwareMonitor.

## Brand Commitments

- Name: **PiForge**. Chosen by the owner over AURORA-PI and CHUDNOVSKY LAB.
- Pinned aesthetic direction, stated by the owner before any visual work existed: *"aurora glass, modern high-end"* — deep background with flowing coloured aurora, frosted glass cards, soft shadows, refined motion, Apple/Vercel tier. Recorded as a binding constraint and deliberately not expanded here; the visual world is established separately.
- Startup must be a genuine boot-log style self-check sequence — the owner's words were "like a Linux boot log" — probing CPU topology, loading GMP, validating multiply thresholds, running a 1000-digit self-test against known digits, mounting sensors, and ending with the aurora coalescing into the dashboard. It must reflect real events, not a decorative splash screen.
- Bilingual zh/en with a full-English toggle.

## Evidence on Hand

- Working native engine at `engine/pi_engine.cpp`, built by `engine/build.sh`.
- Measured and reproducible: 1e6 digits in 957.7 ms, 1.04M digits/sec, 9.29 MB peak heap, verification pass.
- Race measurement at 2e5 digits: Chudnovsky 249.9 ms against Machin 300.0 ms at its 20k cap, cross-agreement true.
- A real correctness incident and its fix, documented in the README: an LLP64 truncation of `640320^3/24` yielded a pi accurate to roughly five decimal places and subtly wrong thereafter. It was caught by cross-verification, not by inspection.
- Public repository: github.com/CurvesCat/PiForge

Absent, and not to be fabricated:

- No screenshots or recordings of the interface exist, because no interface exists yet.
- No testimonials, no third-party benchmarks, no published comparisons, no user count.

## Product Principles

1. Nothing on screen may be decorative fiction. A displayed number was measured; a value that could not be measured is shown as unavailable rather than invented.
2. The spectacle is earned by the computation, not painted over it. Visual intensity should track real load.
3. It must survive video compression. Composition, contrast and motion rhythm outweigh fine detail, because the primary audience sees a recording.
4. It must read as credible to a specialist. Real terminology, real units, real stage names. The owner works in English daily and will notice fudging.
5. Compute comes first. Any visual decision that costs the engine throughput is a wrong decision.

## Accessibility & Inclusion

No specific requirement established by the owner. Baseline expectation for a dark, data-dense instrument: legible contrast for text that will be re-encoded in video, and no reliance on colour alone to convey verification state or alarm.
