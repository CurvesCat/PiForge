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

Surfaces: Modrinth's ladder deepened toward the owner's OLED reference card:

- page `#08090B`
- card / chrome `#0E0F12`
- inset panel `#17181C`
- control / hover `#1F2126`, `#2A2C31`

Borders `rgba(255,255,255,0.08)`; strong dividers `#565B63`. Card shadow
`rgba(0,0,0,0.4) 0 2px 6px`.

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
"equal-width splits". Cards 14px radius with hairline border and soft shadow;
insets and controls 10px; bars and scrollbar thumbs pill. The window silhouette
is rounded by DWM and carries neither a painted frame border nor the invisible
resize margin: the sizing styles DWM needs for rounding are kept, the border
colour is set to none, and WM_NCCALCSIZE folds the ~7px transparent margin back
into the client area — window-region snips otherwise capture the desktop
showing through that margin as a stray coloured band above the title bar.

The lead is the artefact: the live digit stream at display size, masked at its
lower edge, newest chunk in brand blue settling to body ink. Measurements sit
beneath as a two-column readout table, label left and value right.

## State vocabulary

`boot · idle · computing · verifying · done · failed · cancelled`, plus a
per-sensor `unavailable`. The status bar always names the current one. An
unavailable sensor is never rendered as a number.

## Motion

Curves are Apple's documented ones: Core Animation easeIn
`cubic-bezier(0.42,0,1,1)` and easeOut `cubic-bezier(0,0,0.58,1)`, plus the
smooth spring approximation Apple ships in SwiftUI,
`cubic-bezier(0.32,0.72,0,1)`, for everything that enters or exits. Durations
follow the HIG's brevity rule: feedback 100-200ms, transitions 240-360ms, and
nothing a frequent interaction must sit through.

1. Boot self-check collapses upward while the app resolves from `blur(6px)`.
2. Cards rise once in sequence on reveal: lead, side at 50ms, lower at 100ms.
3. Each arriving digit chunk lands in brand blue over 240ms, then settles to
   body ink over 700ms.
4. Window lifecycle is animated and only then commanded: minimise shrinks and
   drops toward the taskbar over 200ms on easeIn, restore returns over 280ms
   on the smooth curve, close fades and scales over 180ms. Dismiss travels the
   reveal path in reverse, per HIG.
5. Controls transition colour over 120ms and press at scale(0.97) over 100ms;
   core cells and race bars ease over 200-240ms.

HIG rules honoured: motion is purposeful, brief, cancellable (no interaction
is ever blocked waiting for an animation), never the only carrier of
information (every animated state also has text), and fully collapsed under
`prefers-reduced-motion`.

## Refused here

Glow and zero-offset halos, drifting backgrounds, blur layers as decoration,
gradient text, one-sided border bars, hero-metric cards, nested cards, kickers
above headings, emoji or unicode glyphs as icons, monospace as costume, glass
as decoration, unequal column splits, green as brand.
