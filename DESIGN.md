# Design

PiForge main instrument window. Established 2026-12-13 from the direction
contract in `.impeccable/surfaces/ui-index-html.md`. The visual world was then
pinned twice by the owner: first an OLED-monochrome reference, finally and
currently **Modrinth's dark theme** (modrinth/code, `packages/assets/styles/variables.scss`)
with its green brand replaced by a dark-suitable blue from Modrinth's own
blue scale. Tokens below are Modrinth's real values, not approximations.

## Physical scene

A desk in a dim room, frequently recorded for an audience that never touches
it. Dark is forced by that scene; the surface must read as a product UI, not
as a glowing instrument panel.

## Thesis

A working product in Modrinth's visual language: layered dark surfaces, cool
grey ink, one blue accent doing real jobs, soft card shadows, generous radii.
The category default refused is the near-black neon console; the second is the
tinted-glass dashboard.

## Colour

Surfaces, from Modrinth's dark scale:

- page `#16181C`
- card / chrome `#1D1F23`
- inset panel `#27292E`
- control / hover `#34363C`, `#42444A`

Borders `rgba(193,190,209,0.12)`; strong dividers `#646C75`. Card shadow
`rgba(0,0,0,0.25) 0 2px 4px`.

Ink ramp, all meeting WCAG AA at the sizes they ship at:

- `#FFFFFF` primary ink, headings, live values
- `#B0BAC5` body and data, roughly 9:1 on card
- `#96A2B0` labels and tertiary, roughly 6:1 on card

Brand accent `#5196DF` (Modrinth blue-400) with highlight
`rgba(81,150,223,0.25)`. It marks exactly: the live digit chunk, the progress
trace, core-load intensity, the primary action, focus rings, selection, caret,
and the winning race bar. Nothing else.

Semantic colour only where it carries meaning: pass `#33F598`, fail and
destructive `#FF6984`. Unavailable carries no colour and no number.

## Type

- UI and prose: Archivo, self-hosted variable woff2, weights 400-600.
- Data, measurement, log and digits: Spline Sans Mono, self-hosted variable
  woff2, tabular figures everywhere numerals appear.
- Mathematics: the KaTeX faces, only inside the formula plate.

Scale: 12 / 13 / 14 / 16 / 17 / 22, digit stream clamp(26-40px). Nothing ships
below 12px. Labels 12px at 0.06-0.07em tracking, uppercase.

## Structure

Header (drag region) / scrollable main grid / status bar. Main grid is two
equal columns; the lower band three equal columns, per the owner's
"equal-width splits". Cards 12px radius with hairline border and soft shadow;
insets and controls 8px; bars and scrollbar thumbs pill.

The lead is the artifact: the live digit stream at display size, masked at its
lower edge, newest chunk in brand blue settling to body ink. Measurements sit
beneath as a two-column readout table, label left and value right.

## State vocabulary

`boot · idle · computing · verifying · done · failed · cancelled`, plus a
per-sensor `unavailable`. The status bar always names the current one. An
unavailable sensor is never rendered as a number.

## Motion

Modrinth's easing `cubic-bezier(0.16,1,0.3,1)` and its 125-150ms colour
transition convention:

1. Boot self-check collapses upward while the app resolves from `blur(6px)`.
2. Cards rise once in sequence on reveal: lead, then side at 70ms, then the
   lower band at 140ms, 480ms each.
3. Each newly arrived digit chunk lands with a 320ms opacity/rise, holds brand
   blue, then settles to body ink over 900ms.
4. Interactive feedback: 150ms background and border transitions on hover,
   120ms `scale(0.97)` on press, 240ms ease on core cells and race bars.

Nothing else moves. `prefers-reduced-motion` collapses all of it.

## Refused here

Glow and zero-offset halos, drifting backgrounds, blur layers as decoration,
gradient text, one-sided border bars, hero-metric cards, nested cards, kickers
above headings, emoji or unicode glyphs as icons, monospace as costume, glass
as decoration, unequal column splits, green as brand.
