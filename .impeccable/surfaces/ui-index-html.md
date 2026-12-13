---
version: 1
slug: "ui-index-html"
primary_target: "ui/index.html"
related_targets: []
---

# Surface: main instrument window

Scope: the single frameless WebView2 window hosting the whole product — boot self-check, then the live instrument.
Mode: operate, with a recorded showcase dimension (the primary audience sees screen recordings).
Audience: the owner drives it at the desk; a remote audience sees recordings and screenshots.
Job: launch and steer a real arbitrary-precision pi computation; read live throughput, memory, per-core load, stage progress and verification; export results.
Proof: real NDJSON telemetry from the native GMP engine; measured 1e6 digits in 957.7 ms at 9.29 MB peak heap; verification pass.
Constraints: fully offline bundle; visuals must not starve the 32 compute threads; bilingual zh/en with a full-English toggle; repository text English-only; C: volume untouched; must read as a scientific instrument and never as a gaming peripheral; minimalism and legibility are pinned by the owner.
Open decisions: exact sensor set pending the LibreHardwareMonitor probe; recording capture path undecided.

## Direction contract

THESIS: A quiet instrument whose authority comes from measured numbers, not from glow. It owns restrained legibility and refuses the category default of the near-black neon console with scanlines and glowing edges.

OWN-WORLD: graphite ground (#0E1013) carrying a very low-amplitude aurora wash beneath everything; flat ash plates divided by 1px hairlines at roughly 10% white; no shadows, no glow, no gradients on surfaces; one grotesque (Archivo) on a real type scale; tabular monospaced numerals never below 14px for data and 12px for labels; a single sodium-amber accent reserved for the active reading; state colour only where it carries meaning.

STORY: within seconds the viewer knows a real computation is running and how far along it is; believes it because every figure carries units, a checksum and an explicit verification verdict; and can steer it through standard controls for digits, algorithm, threads and abort.

FIRST VIEWPORT: a thin header carrying the product name and engine line; a left column with one giant tabular numeral for digits resolved above three supporting stats; a right column with one large stage-trace chart above a 32-core load strip; a bottom status line carrying the verification verdict plus an Abort button isolated by clear space. Nothing else on screen.

FORM: assigned direction, position 6 of the grounded list, seed:3d7f073e3aab955f; its material and density dimensions overridden by the owner's post-roll pin, quoted: "I want a minimal feel" and "they all look quite ugly; I want something minimal, and this one is not very readable" (translated from the owner's Chinese).

FINISH: "unreviewed and undocumented is unfinished; this build ends with the finish review, the verdict, DESIGN.md, and every shipping raster carrying its provenance"
