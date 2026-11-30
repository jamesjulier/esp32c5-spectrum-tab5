English | [中文](README.zh-CN.md)

# MooncakeUI

An Agent-native C++20 graphics engine and UI development toolkit for embedded devices.

<p align="center">
  <a href="examples/apps">
    <picture>
      <source media="(prefers-color-scheme: dark)" srcset="https://github.com/user-attachments/assets/0b21a162-04c9-4341-afae-90e6f3a401d2">
      <source media="(prefers-color-scheme: light)" srcset="https://github.com/user-attachments/assets/d8c527cc-55df-4899-93a7-b3ad5a5a7cbf">
      <img alt="MooncakeUI demos — L3 Settings, L3 Meters, and L1 Thinking Orb" src="https://github.com/user-attachments/assets/d8c527cc-55df-4899-93a7-b3ad5a5a7cbf" width="960">
    </picture>
  </a>
</p>

## Agent-native Development Experience

From architecture comprehension and technical evaluation to UI implementation and simulation, MooncakeUI ships agent-oriented documentation and engineering skills so AI agents understand the library accurately and participate in the full embedded UI workflow.

### Quick Overview

Paste the prompt below into any AI agent that can read URLs to evaluate the library's design trade-offs, practical value, and boundaries.

```text
Read these three MooncakeUI documents (no need to crawl the rest of the repo):

- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/api/index.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/skills/mooncake-ui/SKILL.md

Explain MooncakeUI in plain language in 3 short paragraphs (under 220 words):

1. What it actually is and how its three layers fit together — focus on how a real product mixes them instead of reciting L1/L2/L3 like a spec sheet.
2. What you gain in rendering efficiency, memory control, and the Agent-native workflow, and what trade-offs or integration work stay on your side.
3. When it is worth adopting and when you should skip it.

Stick strictly to what these docs support — no API lists, no marketing fluff, and no invented benchmarks.
```

### Evaluate on Your Existing Project

Paste the prompt below into a coding agent with access to your repository to assess MooncakeUI's integration value and adoption path under real engineering constraints.

```text
Read these three MooncakeUI documents, then inspect the relevant parts of my project (hardware, display driver, memory limits, and current UI):

- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/api/index.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/skills/mooncake-ui/SKILL.md

Tell me in plain language whether MooncakeUI is worth using here, in 3 short paragraphs (under 220 words):

1. Start with your recommendation (adopt, try selectively, or pass) and the main reason.
2. If it is worth trying, name 1–2 concrete parts to start with, which layer fits, and the smallest on-device test to verify the gain. If not, explain why and what to check in the current stack first.
3. Call out the biggest hardware, memory, driver, or migration risk (or missing fact) that could change this decision.

Skip any library recap, do not output migration code, and do not modify project files. Only look up specific API docs if needed, and do not guess APIs or performance numbers.
```

### Install the Agent Skill for Production Workflows

Install the bundled [`mooncake-ui`](skills/mooncake-ui/SKILL.md) skill to equip coding agents with MooncakeUI's end-to-end engineering workflow — hardware and memory budgeting, layer selection, visual and motion implementation, exact API usage, simulator verification, and performance tuning.

```sh
npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui
```

This lets agents move beyond code generation to design, implement, verify, and iterate under explicit engineering constraints.

## Highlights

Built on fast 2D compositing with flexible visual and motion customization, pairing an Agent-native workflow with a closed-loop simulator for bespoke embedded UI design and development.

* **Fast 2D compositing engine (`mcui::render`)**: Supports O(N) automatic dirty-rect diffing, O(1) Ping-Pong display-list swapping, and full-frame, narrow-rect DMA staging, and async dual-strip scheduling. Includes SDF anti-aliasing, multiline text layout, nine-slice scaling, and `Alpha8` masking with zero implicit heap allocation on hot paths.
* **Opt-in rendering extensions**: Provides vector paths, blur and shadow filters, runtime TTF rendering (with lazy validation and per-glyph overflow skip), and QOI / PNG / JPEG / GIF decoding. All extensions default to `OFF` and compile in only when enabled to keep resource usage controlled.
* **Style-agnostic interaction core (`mcui::core`)**: Unifies touch, physical key, and rotary encoder focus navigation, with a modal layer stack, zero-copy snapshot transitions, zero-heap reactive bindings, and spring and inertial physics. Imposes no visual styles and no layout tree, leaving visual design unconstrained.
* **Lightweight widget kit (`mcui::kit`)**: Provides a single-pass `PageBuilder` and common widgets to simplify settings pages, lists, and dialogs on fixed-size small screens. Avoids a heavy multi-pass layout engine while exposing lower L1/L2 layers through `CustomCanvas` and `CustomInteractive`.
* **Pluggable display backends and open hooks**: Supports LovyanGFX, M5GFX, SDL, and custom display backends, exposing `IRasterizer::FinishSurface` and `IBlitFillAccelerator` for 2D hardware synchronization and acceleration, plus `StyleHooks` for custom draw overrides.
* **Cross-platform simulation and observability**: Ships a zero-dependency `HeadlessBackend` and a browser-based `WasmBackend` workbench exporting rendered PNGs, dirty-rect overlays, and JSON stats. Explicit diagnostic counters (`TruncatedTextCount`, `IgnoredTransformCount`, `LastTtfDroppedGlyphs`, `FrameStats`) support a tight build-verify-iterate loop.
* **Multi-ecosystem integration and permissive licensing**: Works with CMake, ESP-IDF, and PlatformIO under MIT and compatible permissive open-source licenses across the library and bundled dependencies.

## Documentation

* [API Reference Index](docs/api/index.md) — Public C++20 API reference for L1, L2, L3, and backends
* [Architecture Overview](docs/ARCHITECTURE.md) — Layer responsibilities, boundaries, and repository structure
* [L1 Render Engine Reference](docs/L1_ARCHITECTURE.md) — Rendering pipeline, memory model, and hardware acceleration hook
* [L3 Default Theme Guide](docs/L3_DEFAULT_THEME.md) — Design tokens and widget geometry for the `mcui::kit` default skin
* [Development & Simulation Guide](docs/DEVELOPMENT.md) — Headless CLI, WASM workbench, Docker builds, and device flashing

## License

[MIT License](LICENSE)
