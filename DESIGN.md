# Design

PiForge main instrument window. Established by the build of 2026-12-13 from the
direction contract recorded in `.impeccable/surfaces/ui-index-html.md`.

## Physical scene

A desk in a dim room, the window often the brightest object on it, frequently
recorded for an audience that never touches it. Dark is forced by that scene:
the instrument must not light the room, and its own light must carry data.

## Thesis

Restrained legibility. Authority comes from measured numbers, not from glow.
The category default refused is the near-black neon console with scanlines and
glowing edges.

## Colour

Ground `#0E1013` graphite. Plates `rgba(232,228,220,0.022)` over it, divided by
hairlines at `rgba(232,228,220,0.10)`; softer interior rules at `0.06`.

Ink ramp on graphite, all meeting WCAG AA at the sizes they ship at:

- `#E8E4DC` body and data, roughly 15:1
- `#B9B5AC` secondary, roughly 9:1
- `#8E8A82` labels and tertiary, roughly 5.7:1

One accent, sodium amber `#E9C46A`, reserved for the active reading (the newest
digits in the stream), the progress trace, focus rings, and the primary action.
It is never used decoratively.

State colours carry meaning only: pass `#9FD8B4`, fail and destructive
`#E0776A`. Unavailable carries no colour at all; the value is removed or a note
states the absence.

The aurora substrate is three radial washes at 0.08–0.13 alpha (cyan, violet,
teal) drifting over 72 seconds, seen through a single frosted substrate
(`backdrop-filter: blur(22px)`). That is the only glass effect and the only
ambient motion on the surface.

## Type

- UI and prose: Archivo, self-hosted variable woff2, weights 400–600.
- Data, measurement, log and digits: Spline Sans Mono, self-hosted variable
  woff2, tabular figures everywhere numerals appear.
- Mathematics: the KaTeX faces, used only inside the formula plate.

Scale: 12 / 13 / 14 / 16 / 17 / 22, with the digit stream at clamp(26–40px).
Labels 12px at 0.06–0.07em tracking, uppercase. Nothing ships below 12px. The
stream sits at +0.015em for digit separation; the tracking floor of -0.04em is
respected elsewhere.

## Structure

Header (window drag region) / scrollable main grid (lead column, side column,
lower three-up) / status bar. Plates are flat, 2px radius, hairline border, no
shadow.

The lead is the artifact: the live digit stream at display size, masked at its
lower edge, newest chunk in amber. Measurements sit beneath it as a two-column
readout table, label left and value right, never as a hero-metric card.

## State vocabulary

`boot · idle · computing · verifying · done · failed · cancelled`, plus a
per-sensor `unavailable`. The status bar always names the current one. An
unavailable sensor is never rendered as a number.

## Motion

One authored moment: the boot self-check collapses upward on
`cubic-bezier(0.16,1,0.3,1)` while the app resolves from `blur(7px)` to sharp.
Everything else is data movement — the stream appending, the trace drawing,
core cells easing over 240ms linear. `prefers-reduced-motion` collapses all of
it to 1ms.

## Refused here

Glow and zero-offset halos; drop shadows as separation; gradient text;
one-sided border bars; hero-metric cards; nested cards; kickers above headings;
emoji or unicode glyphs standing in for icons (icons are authored 1.5px-stroke
SVG); monospace as costume (it appears only on data, measurement and log);
glass as decoration (the single frosted substrate is functional).
