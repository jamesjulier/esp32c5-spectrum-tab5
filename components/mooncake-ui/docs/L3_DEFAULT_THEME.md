# L3 default theme and widget style specification (`mcui::kit`)

> **Scope**: This specification applies only to the built-in default themes of `mcui::kit` (L3): `DefaultDarkTheme` and `DefaultLightTheme`. L1 (`mcui::render`) and L2 (`mcui::core`) carry no visual styling, and L3 applications can replace the look completely through a custom `Theme` or `StyleHooks`.

## 1. Visual direction: neutral and adaptable

The default `mcui::kit` themes (**Studio Graphite** for dark mode and **Studio Paper** for light mode) use neutral grayscale surfaces so a host application can adopt its own brand accent by changing `Theme::accent` alone:

1. Large containers and tracks (`Card`, `ListItem`, `SegmentedControl`) use subtle tonal elevation across neutral grays rather than high-contrast inverted blocks.
2. Primary actions (`ButtonVariant::kPrimary`) and compact active indicators (`Switch` on state, filled `Slider` track, `ProgressBar`, `ProgressArc`) use `accent` with `on_accent` foregrounds so state stays clear in both dark and light modes.
3. Visual hierarchy relies on a **4px grid**, clear type scale contrast, and whitespace instead of heavy borders or extra dividers.

## 2. Color tokens (RGB565 tint-free calibration)

RGB565 panels commonly used on embedded displays allocate 6 bits to green and 5 bits each to red and blue. Default neutral grays use `R5 == G6/2 == B5` (8-bit multiples of 8) so surfaces stay free of green or magenta cast on physical IPS and OLED panels:

| Token | `DefaultDarkTheme` (Studio Graphite) | `DefaultLightTheme` (Studio Paper) | Semantic role |
| :--- | :--- | :--- | :--- |
| `bg` | `#101010` | `#F0F0F0` | Root canvas background |
| `surface` | `#181818` | `#F8F8F8` | Card, list item, button, and input surface |
| `surface_pressed` | `#282828` | `#E8E8E8` | Pressed state and light segmented track |
| `border` | `#282828` | `#E0E0E0` | 1px hairline border and divider |
| `accent_muted` | `#303030` | `#E0E0E0` | Unfilled track and dark segmented active pill |
| `disabled` | `#505050` | `#B0B0B0` | Disabled text, icons, and borders |
| `text_secondary` | `#888888` | `#686868` | Subtitles, secondary values, units, and chevrons |
| `text_primary` | `#E8E8E8` | `#181818` | Primary titles, body copy, and standard icons |
| `accent` | `#E8E8E8` | `#202020` | Primary button, active switch, slider/progress fill |
| `on_accent` | `#101010` | `#F8F8F8` | Foreground over `accent` and switch thumb |
| `focus_ring` | `#787878` | `#888888` | Key and rotary encoder focus ring |

* Apply semantic status colors (green, amber, red) only through local overrides on widgets that convey explicit status, keeping the base palette neutral.
* Contrast floors: `text_primary` against `surface` and `bg` maintains `>= 7:1` (AAA); `text_secondary` against `surface` maintains `>= 4.5:1` (AA).

## 3. Typography and icon references

### Fonts (Google Fonts, SIL OFL 1.1)

Bake fonts into 4-bit anti-aliased `mcui::render::BitmapFont` assets with `tools/asset_baker/bake_font.py`, or enable `MCUI_RENDER_TTF` and assign `title_ttf`, `body_ttf`, and `caption_ttf`.

* Recommended families: **`Inter Tight`** (default primary font for compact displays), `Geist` (instruments and settings), `Instrument Sans` (consumer hardware), and `DM Sans` (friendly interactive UI).
* Three-step type scale: `kTitle` (18px Medium), `kBody` (13-14px Regular), and `kCaption` (11px Regular). The built-in 5x7 bitmap font serves only as a zero-dependency fallback when `font == nullptr`.
* Layout floors: keep at least `3px` between primary and secondary text lines in a two-line `ListItem`, and clip text strictly inside widget padding to prevent overflow or overlap.

### Icons ([Tabler Icons](https://github.com/tabler/tabler-icons), MIT License)

Bake icons into `16x16` or `20x20` 4-bit `mcui::render::AlphaMaskAsset` assets with `tools/asset_baker/bake_icon.py`. Keep visual weight consistent within a screen (`outline` with 2px stroke or `filled`) and inherit color from the matching text token.

## 4. Default widget geometry and proportions

* Grid and touch targets: default `padding = 10` and `gap = 8` on a 4px grid; default height is `>= 34px` for interactive controls and `>= 48px` for two-line `ListItem` rows.
* Corner radius scale (full pills for interactive controls, softer radii for containers):
  * Full pill (`height / 2`): `Button` (primary, secondary, and focus ring), `SegmentedControl` (outer track and active thumb), `Switch`, `ProgressBar`, and scrollbars.
  * Container radius: `ListItem` (`radius = 8`) and `Card` (`radius = theme.radius + 2`, default `10`).

### Widget specifications

* `Button`: full-pill shape with `kSecondary` (`surface` + 1px `border` + `text_primary`) and `kPrimary` (`accent` fill + `on_accent` label). Long-press progress bars inset horizontally to stay clear of the semicircular ends.
* `SegmentedControl`: recessed track with a raised pill thumb. Dark mode pairs a `surface` track with an `accent_muted` pill; light mode pairs a `surface_pressed` track with a `surface` pill and a 1px `border`.
* `Switch`: `42x24` pill with a thumb diameter of `height - 6`. The on state uses an `accent` track with an `on_accent` thumb; the off state uses an `accent_muted` track (with a 1px `border` around the thumb in light mode).
* `Slider`: `4px` track (`accent_muted` background + `accent` filled portion) with a `14px` circular knob whose stroke shifts to `accent` while dragging.
* `ListItem`: rounded row container with a left icon, stacked primary and secondary labels (gap `>= 3px`), right secondary text, and a `1px` anti-aliased chevron (`>`).
* `Roller` and `NumberFlow`: follow theme text and selection tokens along with `MotionMode` animation settings, and support custom rendering through `StyleHooks`.
