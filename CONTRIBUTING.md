# Contributing

Thank you for considering a contribution. PiForge is a small project with one
non-negotiable culture: **every number the interface shows was measured.** If
you add a figure, it must come from the engine, the OS, or a sensor. If it
cannot be measured, it is shown as unavailable. Decorative telemetry is a bug,
not a feature.

## Setting up

Everything lives off the system drive by convention; keep it that way.

1. Install MSYS2 with the UCRT64 toolchain and GMP:
   `pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gmp`
2. Fetch third-party assets (KaTeX and the two typefaces):
   `./tools/fetch-vendor.sh`
3. Build the engine; the build fails unless the correctness gate passes:
   `cd engine && ./build.sh`
4. Build the host:
   `dotnet build host/PiForge.csproj -c Release`

## The gates your change must pass

- `pi_engine.exe --selftest` exits zero: Chudnovsky and Machin agree with each
  other and with the known 100-digit constant.
- `pi_engine.exe --digits 1000000 --verify` reports `"verified":"pass"`.
- The host builds with zero errors. Warnings are read, not ignored.
- CI runs all of the above on every push; a red CI is a blocked merge.

## Where to touch what

- New algorithm or numeric optimisation: `engine/pi_engine.cpp`. Add it to the
  race mode so it is compared against the incumbents, and state measured
  timings in your pull request rather than expected ones.
- Interface: `ui/`. All user-facing strings go through `ui/i18n.js`; both
  locales must be updated together. Nothing renders untrusted text through
  `innerHTML`.
- Host: `host/Program.cs`. The host runs elevated; anything that widens its
  attack surface (network navigation, script consoles, new bridge verbs) needs
  an explicit justification in the pull request.

## Pull requests

- One change per pull request. Performance claims carry before/after
  measurements from the same machine and thread count, plus the checksum that
  proves the result did not change.
- Repository prose is English. The application is bilingual; keep it so.
- Describe why, not only what. The commit history is part of the documentation.

## Issues

Bug reports are most useful with the bridge log
(`%TEMP%\piforge\bridge.log`), the engine command line, and a screenshot of
the status bar. Feature requests are welcome; features that would invent a
number are not.
