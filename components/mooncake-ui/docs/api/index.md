# MooncakeUI API Reference

Public C++20 API reference for `mooncake-ui` (`-fno-exceptions -fno-rtti`), organized by layer and module for direct use in documentation sites and AI coding skills.

## 1. Modules

| Document | Namespace | Coverage |
| :--- | :--- | :--- |
| [L1 Core Rendering & Compositing](render-core.md) | `mcui::render` | `types`, `matrix`, `surface`, `display_list`, `dirty_tracker`, `canvas`, `font`, `text_layout`, `display_backend`, `rasterizer`, `software_rasterizer`, `compositor` |
| [L1 Memory, Streams & Utilities](render-memory.md) | `mcui::render` | `allocator`, `std_allocator`, `frame_arena`, `owned_surface`, `draw_id`, `stream` |
| [L1 Optional Extensions](render-extensions.md) | `mcui::render` | `vector`, `effects`, `ttf`, `codecs` (QOI / PNG / JPEG / GIF) |
| [L2 Interaction & Reactive Core](core.md) | `mcui::core` | `id`, `observable`, `input`, `gesture`, `hit_test`, `focus`, `layer_stack`, `animator`, `transition`, `state_store`, `behaviors` |
| [L3 Declarative UI Kit](kit.md) | `mcui::kit` | `theme`, `style`, `builder`, `state_store`, `roller`, `number_flow` |
| [Display & Simulation Backends](backends.md) | `mcui::backend` | `M5GfxBackend`, `HeadlessBackend`, `WasmBackend`, `ChannelBus` |

## 2. Build & Feature Flags

### Layer Targets

| CMake / ESP-IDF Flag | Default | Description |
| :--- | :--- | :--- |
| `mcui::render` (L1) | Always enabled | Standalone 2D compositing renderer (zero UI concepts) |
| `MCUI_ENABLE_CORE` / `CONFIG_MCUI_ENABLE_CORE` | `ON` | Enables L2 `mcui::core` |
| `MCUI_ENABLE_KIT` / `CONFIG_MCUI_ENABLE_KIT` | `ON` | Enables L3 `mcui::kit` (depends on L2) |

### L1 Independent Optional Extensions (All `OFF` by Default)

Disabled modules are physically excluded from compilation with zero residual symbols.

| Macro / CMake Flag | ESP-IDF Kconfig | Header & Capabilities |
| :--- | :--- | :--- |
| `MCUI_RENDER_VECTOR` | `CONFIG_MCUI_RENDER_VECTOR` | `vector.h`: Bounded 8x sub-scanline vector rasterizer, SVG 1.1 paths, dash/`TrimPath`, gradients & patterns |
| `MCUI_RENDER_EFFECTS` | `CONFIG_MCUI_RENDER_EFFECTS` | `effects.h`: Extended blend modes, `StackBlur`/`DropShadow`/`ColorMatrix`, `CustomPixelPass` |
| `MCUI_RENDER_TTF` | `CONFIG_MCUI_RENDER_TTF` | `ttf.h`: Runtime TTF rendering with frame-pinned LRU glyph cache |
| `MCUI_RENDER_CODEC_QOI` | `CONFIG_MCUI_RENDER_CODEC_QOI` | `codecs.h`: QOI probe, direct surface decode, and row-streaming decode |
| `MCUI_RENDER_CODEC_PNG` | `CONFIG_MCUI_RENDER_CODEC_PNG` | `codecs.h`: Zero-scratch `ProbePngHeader`, strict `ProbePng`, and zero-`seek` streaming decode |
| `MCUI_RENDER_CODEC_JPEG` | `CONFIG_MCUI_RENDER_CODEC_JPEG` | `codecs.h`: Zero-scratch `ProbeJpegHeader`, strict `ProbeJpeg`, scaled decode, and zero-`seek` streaming decode |
| `MCUI_RENDER_CODEC_GIF` | `CONFIG_MCUI_RENDER_CODEC_GIF` | `codecs.h`: Zero-heap `GifDecoder` and allocator-backed `GifPlayer` |

## 3. Related Architecture Docs

* [Architecture Overview](../ARCHITECTURE.md) — Layered dependency rules, layer selection, and repository layout
* [L1 Render Engine Reference](../L1_ARCHITECTURE.md) — 6D orthogonal pipeline, HW 2D sync hook, and hardware benchmarks
* [L3 Default Theme Guide](../L3_DEFAULT_THEME.md) — Default visual tokens and widget geometry for `mcui::kit`
* [Development & Simulation Guide](../DEVELOPMENT.md) — Headless CLI, WASM workbench, Docker, and flashing workflows
