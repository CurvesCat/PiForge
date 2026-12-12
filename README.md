# PiForge

[![ci](https://github.com/CurvesCat/PiForge/actions/workflows/ci.yml/badge.svg)](https://github.com/CurvesCat/PiForge/actions/workflows/ci.yml)
[![license](https://img.shields.io/github/license/CurvesCat/PiForge)](LICENSE)
[![engine](https://img.shields.io/badge/engine-GMP%206.3%20%2B%20GCC-amber)](NOTICE)

**A pi computation you can watch, and that never has to stop.**

PiForge pairs a multi-threaded arbitrary-precision pi engine on GMP with a
desktop instrument that renders it live. Two independent algorithms audit each
other in public: an unbounded spigot streams exact decimal digits forever,
while a parallel Chudnovsky ladder climbs toward a billion digits and
cross-checks every prefix the stream has already shown. Nothing on screen is
decorative; a figure that cannot be measured is displayed as unavailable.

Progress is recorded in [CHANGELOG.md](CHANGELOG.md).

## Download

Grab the latest Windows x64 bundle from [Releases](https://github.com/CurvesCat/PiForge/releases).
Unzip anywhere and run `host\PiForge.exe`; it asks for elevation once (hardware
sensors) and retires stale PiForge or engine processes on launch. No .NET
runtime, compiler or network access is required at runtime.

<!-- Recording slot: the instrument is designed to be filmed. Drop a 30-60 s
     capture of an endless run here as docs/demo.gif once recorded. -->

The engine streams newline-delimited JSON telemetry while it computes, so any
host — a dashboard, a terminal, a recording harness — can observe progress,
memory and throughput in real time without polling.

## Status

| Component | State |
|---|---|
| Native engine (Chudnovsky, Machin, BBP) | **Implemented, verified, benchmarked** |
| Parallel segmented binary splitting | **Implemented** |
| Integer-sqrt scaling constant, computed concurrently | **Implemented** |
| NDJSON telemetry protocol | **Implemented** |
| Correctness gate (`--selftest`) | **Implemented** |
| Independent cross-verification (`--verify`) | **Implemented** |
| Desktop host (.NET 10 WinForms + WebView2, frameless) | **Implemented, compiles clean** |
| Instrument UI: boot self-check, live digit stream, stage trace, core load, engine log, race, formula | **Implemented, rendered and reviewed** |
| Hardware sensor integration (LibreHardwareMonitorLib) | **Implemented, degrades honestly without elevation** |
| Bilingual zh/en with full-English toggle | **Implemented** |
| Endless mode: precision ladder then perpetual audit | **Implemented** |
| End-to-end run inside the host window | **Implemented and observed on hardware** |

This repository is being built in the open, component by component. Everything
marked implemented above is real, compiled and tested; everything else is still
ahead of it.

## Measured results

Host: AMD Ryzen 9 8945HX (16C/32T), 32 GB RAM, Windows 11, GCC 16.2.0,
GMP 6.3.0, built `-O3 -march=native -flto`.

| Workload | Result |
|---|---|
| 1,000,000 digits, 32 threads | **355.2 ms** — 2.82 M digits/sec |
| 10,000,000 digits, 32 threads | **2,843.1 ms** — 3.52 M digits/sec |
| 10,000,000 digits peak heap (GMP-internal accounting) | 96.75 MB |
| 200,000 digits, race mode | Chudnovsky 249.9 ms vs Machin 300.0 ms (at its 20 k cap) |
| Verification at 1 M digits | known-constant match **and** Machin cross-check over 5,000 digits: **pass** |

The 10 M-digit figure replaced a 12,986.5 ms measurement of the same workload
under the previous left-to-right merge; the balanced tree merge below is a
measured 4.57x on that workload at an identical checksum.

Peak heap is measured by hooking GMP's allocator rather than by sampling the
process, so the number reflects the arithmetic itself and not the host.

## Algorithms

**Chudnovsky** — binary splitting over

```
1/pi = 12 * sum_{k>=0} (-1)^k (6k)! (13591409 + 545140134k)
                          / ((3k)! (k!)^3 640320^(3k+3/2))
```

Each term contributes about 14.1816 decimal digits. The term range is split into
segments evaluated concurrently, then combined with a balanced binary tree
merge executed level by level in parallel: `T = T1*Q2 + P1*T2`,
`P = P1*P2`, `Q = Q1*Q2`. Each level halves the operand count while doubling
operand width, giving O(M(N) log S) merge work instead of the O(S·N) of a
sequential fold whose accumulator sits at full width for most of the merge.

The final scaling constant `426880*sqrt(10005)` is evaluated as an exact integer
square root of `10005 * 10^(2m)`, so the pipeline never leaves `mpz` land. That
square root costs roughly as much as the series at high precision, so it runs
concurrently on a dedicated worker instead of serialising after it.

**Machin** — `pi = 16*arctan(1/5) - 4*arctan(1/239)` in fixed-point integer
arithmetic. Single threaded and far slower per digit. It exists to provide an
implementation-independent cross-check and as a race-chart baseline.

**BBP** — Bailey-Borwein-Plouffe hexadecimal digit extraction at an arbitrary
position, without computing the preceding digits.

## Build

Requires MSYS2 with the UCRT64 toolchain and GMP:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gmp
cd engine && ./build.sh
```

`build.sh` compiles into `build/`, copies the runtime DLLs the binary actually
needs, and then runs the correctness gate. It fails the build if the gate fails.

Set `PORTABLE=1` to build with a baseline x86-64 target instead of
`-march=native`, producing a binary that is redistributable to other machines at
some throughput cost.

## Usage

```bash
./build/pi_engine.exe --algo chudnovsky --digits 1000000 --threads 32 --verify
./build/pi_engine.exe --algo machin     --digits 100000
./build/pi_engine.exe --algo bbp        --position 1000000
./build/pi_engine.exe --race 200000 --threads 32
./build/pi_engine.exe --selftest
```

Add `--emit-digits` to receive the expansion as chunked 64 KiB records rather
than one enormous string.

The desktop host accepts `--run <digits>` to begin a computation as soon as the
surface is ready, which is what unattended verification and recordings use. It
enforces a single instance and retires orphaned engine processes on launch.

### Endless mode

With Endless enabled (the default in the interface), the engine never stops
until it is told to. It climbs a precision ladder, doubling the digit target
from the requested start up to the engine's 1e9 cap, emitting only the newly
resolved tail after each rung so the on-screen stream grows monotonically and
the expansion is simultaneously streamed to disk. Once the cap is reached it
enters a perpetual BBP audit sweep, so the instrument keeps computing and
emitting indefinitely. Stopping is always explicit: the Abort control, or
closing the window.

## Telemetry protocol

Every line on stdout is one self-contained JSON record:

| `t` | Meaning |
|---|---|
| `init` | Engine, GMP version, thread count, selected algorithm |
| `plan` | Digit target, term count, guard digits, scaling width |
| `log` | Leveled diagnostic message |
| `progress` | Stage, percent, counters, elapsed, live and peak memory |
| `verify` | Known-constant match and Machin agreement |
| `race_lane` / `race_done` | Per-algorithm timings and cross-agreement |
| `bbp` | Extracted hexadecimal digits at the requested position |
| `digits` | Chunked digit payload, when `--emit-digits` is set |
| `done` | Final timing, throughput, peak memory, checksum, verify state |
| `cancelled` / `error` | Termination reasons |

Progress records are emitted by a reporter thread on a 150 ms cadence, so the
stream stays smooth even when the workers are inside a single long multiply.

`SIGINT` and `SIGTERM` set a cancellation flag that is checked at every recursion
boundary, and the process exits `130` after emitting `cancelled`.

### On the `verified` field

`done` reports `verified` as an explicit tri-state: `"pass"`, `"fail"` or
`"skipped"`. A run without `--verify` reports `"skipped"`, never `"pass"`. An
unverified result must not be distinguishable from a checked one.

## Correctness

`--selftest` computes 1,000 digits with both Chudnovsky and Machin, asserts that
they agree with each other and that the leading 100 digits match the known
constant, and exits non-zero otherwise. `build.sh` runs it on every build.

`--verify` performs the same checks against a real run, cross-checking up to the
first 5,000 digits against Machin.

A checksum is reported as FNV-1a over the digit string, so two independent runs
can be compared without transferring the expansion.

## Known limitations

- `--digits` is capped at 1e9. The scaling step passes `2*(digits+guard)` as an
  `unsigned long` exponent to `mpz_ui_pow_ui`, which is 32 bits wide on LLP64
  targets. Beyond the cap that would wrap, so the engine refuses instead.
- BBP is capped at position 1e6. Its modular exponentiation runs in double
  precision and loses mantissa bits past that point. The engine clamps and warns
  rather than returning digits it cannot stand behind.
- Memory grows roughly linearly with the digit target. Very large runs need a
  disk-backed multiply, which is not implemented.
- `-march=native` is the default, so the resulting binary is tuned to the build
  host. Use `PORTABLE=1` for a redistributable build.

### A note on LLP64

Windows defines `unsigned long` as 32 bits. Every GMP `_ui` entry point takes an
`unsigned long`, so passing the series constant `640320^3/24 == 10939058860032000`
through `mpz_mul_ui` truncates it silently and yields a pi that is correct to
about five decimal places and subtly wrong thereafter. That constant is now
applied as a precomputed `mpz` via `mpz_set_u64`. Any future 64-bit constant
needs the same treatment.

## Security posture

The host runs elevated because the owner asked for full sensor access, which
makes its attack surface worth stating plainly:

- The WebView2 surface renders only the local bundle. `NavigationStarting`
  cancels every non-`file://` navigation, so the elevated webview never
  reaches the network.
- DevTools and default context menus are disabled in the shipped host; the
  bridge is reachable only from the bundled page.
- Page to host traffic is a single `postMessage` command channel with an
  allow-listed verb switch; host to page is pushed JSON events. There are no
  COM host objects.
- The engine is a child process with no window and no network; it is killed
  with its tree on abort and on host exit, and stale engines are retired at
  launch.
- All boot, log and sensor text reaches the DOM through `textContent` or
  escaped interpolation; sensor names originate in hardware firmware and are
  treated as untrusted.
- Unavailable measurements are reported as unavailable. The instrument has no
  invented numbers anywhere in its data path.

## License

MIT. See [LICENSE](LICENSE). Third-party components and their licenses are listed
in [NOTICE](NOTICE). GMP is dynamically linked and is not redistributed here.
