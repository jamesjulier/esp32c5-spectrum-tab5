# AGENTS.md — mooncake-ui 编码与协作规范

本文件是面向编码 Agent（Codex / 6.2sol 等）的强制执行准则。所有实现必须以**代码库（Codebase）与规格文档（Spec）**作为唯一事实来源。

## 1. 项目定位与工作流（Spec-Driven）

* **项目定位**：`mooncake-ui` 是 MIT 协议的嵌入式 C++20 图形库，以 2D 合成渲染引擎（`mcui::render`）为核心，附带无样式交互骨架（`mcui::core`）与面向固定小屏常规页面的轻量控件层（`mcui::kit`），不绑架宿主应用架构，不替代底层 GFX 库的板级生态位。
* **角色与流程**：
  1. 编码前必须先完整阅读 `docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、以及当前任务对应的 `docs/specs/<spec>.md`（涉及 L3 默认主题样式或示例时须同时阅读 `docs/L3_DEFAULT_THEME.md`）。
  2. 严格按 `docs/SPEC_PROTOCOL.md` 的角色边界、熔断上报（`[SPEC_BLOCKER]`）与交付报告（`[HANDOFF]`）契约执行；严格按 Spec 实现公开 API、数据结构、约束边界与验收项，**禁止擅自新增 Spec 之外的公开接口、跨层依赖或第三方库**。
  3. 若发现 Spec 存在歧义或与现有代码冲突，停止猜测并直接上报，等待架构侧澄清。
  4. 任务完成前必须自行跑通对应单元测试与无头仿真校验，不得在编译失败或测试未通过状态下交付。

## 2. 严格三层架构与依赖红线

依赖方向必须**严格单向**：`mcui::kit` → `mcui::core` → `mcui::render` → `HAL / Backend`。

| 层级 | Target | 职责边界 | 禁止事项 |
| :--- | :--- | :--- | :--- |
| **L1 渲染层** | `mcui::render` | `DisplayList`、帧间脏区 Diff/合并/对齐、双缓冲渲染模式、圆屏裁剪、资源缓存、`IDisplayBackend` | 严禁出现 `Widget`、事件、手势、`Observable` 等任何 UI 概念 |
| **L2 骨架层** | `mcui::core` | `WidgetId`、输入与手势路由、零堆分配 `Observable<T>`、动画/滚动状态槽、图层栈与快照转场（不含布局树） | 严禁硬编码具体视觉皮肤、内置布局树或绑定特定应用架构（如强制 MVVM） |
| **L3 控件层** | `mcui::kit` | 面向固定小屏常规页面的单遍 `PageBuilder`、基础控件、`StyleHooks`、`CustomCanvas`/`CustomInteractive` 逃生舱及 `KitStateStore` | 严禁绕过 L1/L2 公共接口访问下层私有实现；严禁为单一 L3 组件向 L2 渗透；严禁向 L3 引入多遍 Flexbox/Grid 布局引擎 |
| **后端层** | `backends/` | 仅保留通用生态后端（`m5gfx/`）与双轨仿真后端（`headless/`、`wasm/`） | 严禁在仓库内写入具体板卡/总线的 MCU 硬件驱动（如 `esp_lcd_qspi`） |

### 选层决策规则

* 高频表盘、机器人表情与动效、音频可视化、自定义视觉 → 使用 **L1（`mcui::render`）**。
* 需要手势、旋钮/按键焦点环、惯性滚动、模态栈或响应式绑定且视觉定制 → 使用 **L2 + L1**（若需要复杂多遍自适应布局，在应用层计算矩形后交由 L1/L2 渲染）。
* 固定小屏下的常规设置页、列表与确认弹窗 → 使用 **L3（`mcui::kit`）**，局部高频自定义区域用 `CustomCanvas` / `CustomInteractive` 降回 L1/L2。

## 3. 代码风格与克制注释规范（CRITICAL）

### 3.1 极简不变量注释规则（强制）

* **`include/`、`src/`、`backends/`、`tests/`、`tools/` 默认不写注释**：严禁复述代码逻辑的废话注释、Doxygen 模板、失效 TODO/FIXME 与注释掉的废弃代码。
* **允许的唯一特例（不变量说明）**：在**非显而易见的数学约定、资源借用/生命周期边界、或硬件同步点**（例如预乘公式约定、DMA 等待点原因、防溢出/防悬垂边界）旁，允许写 1–2 句简短、可验证的不变量说明。
* **`examples/` 目录**：允许编写简洁、准确的引导注释，用于向人类用户或 Agent 展示各层的正确用法；`third_party/` 保留上游原版许可与必要适配标注。
* **可读性来源**：跨模块契约与整体设计归 `docs/specs/`，局部意图优先通过清晰拆分与准确命名表达。

### 3.2 Google C++ Style Guide（C++20）

* **标准与嵌入式约束**：使用 C++20；禁用 C++ 异常（`-fno-exceptions`）与 RTTI（`-fno-rtti`）。
* **文件命名**：`snake_case.h` 与 `snake_case.cc`，头文件统一使用 `#pragma once`。
* **符号命名**：
  * 类型（`class` / `struct` / `enum` / `using`）：`PascalCase`（如 `DirtyTracker`、`DisplayCaps`）。
  * 函数与方法：`PascalCase`（如 `ComputeDirtyRects`、`PushCommand`）；轻量内联 getter/setter 可用 `snake_case`（如 `width()`、`set_bounds()`）。
  * 局部变量与结构体公开字段：`snake_case`（如 `dirty_area`、`align_x`）。
  * 类私有成员变量：末尾下划线 `snake_case_`（如 `frame_buffer_`、`caps_`）。
  * 常量与枚举值：`kPascalCase`（如 `kMaxDirtyRects`、`RenderMode::kStripDualBuffer`）。
  * 命名空间：`snake_case`（`mcui::render`、`mcui::core`、`mcui::kit`）。
* **排版格式**：2 空格缩进、左花括号不换行、每行不超过 100 列、指针与引用贴近类型或变量保持单文件一致（优先 Google 风格 `const Rect& area`、`uint16_t* pixels`）。
* **头文件自包含**：每个 `.cc` 首行先包含其配对 `.h`，再依次包含 C/C++ 标准库、第三方库、项目内头文件，严禁循环依赖。

## 4. 嵌入式内存与合规红线

* **务实分层内存原则（与 `docs/L1_ARCHITECTURE.md` §1 对齐）**：本库目标是**好用且架构清晰**，而非以破坏分层与可维护性为代价盲目追求全库绝对零堆：
  * **L1 / L2 热路径零隐式堆分配**：每帧渲染循环（`DisplayList`、`DirtyTracker`、`Compositor`、`PrepareFrame`、光栅与解码播放热路径）、手势识别与 `Observable<T>` 通知链路严禁隐式 `new` / `malloc` / `std::function` 或动态扩容容器；`libmcui_render.a` 与 `libmcui_core.a` 不直接链接默认堆分配符号。初始化、资产加载与托管便利层通过调用方显式注入的 `IAllocator`（或默认 `StdHeapAllocator`）按需分域分配。
  * **L3 复杂组件效果优先、状态自包含**：`mcui::kit` 中的高阶/动效组件（如 `Roller`、`NumberFlow` 等）以交互与视觉效果和易用性为优先，允许在 L3 内部（如 `KitStateStore` 或独立组件模块）按需使用堆或可选 `IAllocator` 管理组件状态，严禁为规避堆分配而向 L2（`mcui::core`）塞入 L3 专属字段或破坏三层边界；资源受限平台按需不调用对应组件即可（独立 `.cc` 单元由链接器自动裁剪）。
* **禁止全局隐式单例状态（库本体）**：库本体（`include/`、`src/`、`backends/`）所有运行时上下文必须通过显式对象实例传入，确保多实例与单元测试隔离；`examples/` 下的独立示例应用允许通过 `GetExampleApp()` 暴露单个静态（BSS）应用实例以匹配既有宿主入口。
* **开源协议红线**：本项目为 **MIT License**。库本体（`include/`、`src/`、`backends/`）及随库分发的依赖仅允许 MIT / Zlib / BSD / Apache-2.0 等宽松协议，**严禁在库本体引入或静态捆绑任何 GPL / LGPL / AGPL 代码**。作为外部独立进程调用的宿主机开发/烧录工具（如 `esptool`、`idf.py`、`pio`、`docker`）以及可选外部示例框架（如 `examples/pio_m5unified/` 引用的 Arduino-ESP32）不属于库本体分发范围。

## 5. 构建、仿真与验收清单

* **构建预设**：通过 `CMakePresets.json` 执行 `headless`（零依赖原生测试与无头仿真）与 `wasm`（指向项目内 `.tools/emsdk/`，严禁全局安装 Emscripten）。
* **每次交付前必须完成以下自检**：
  1. **注释合规检查**：确认非 `examples/` 的改动文件无废话注释、TODO 或注释掉的废弃代码（仅允许极少量可验证的数学/生命周期/硬件不变量说明）。
  2. **依赖边界检查**：确认未破坏 `L3 → L2 → L1 → HAL` 单向依赖。
  3. **编译与单元测试**：`headless` 预设及库本体/示例自有源码零警告编译通过，`tests/unit/` 全部绿灯（外部第三方板级依赖如 PlatformIO 引用的 `M5GFX` 产生的上游编译警告不计入库本体告警，须在交付报告中如实注明来源）。
  4. **仿真与视觉验收**：涉及渲染、脏区或布局改动时，运行 `backends/headless` 输出 PNG、脏区标注图与 JSON 诊断报告并核对结果；涉及 L3 默认主题样式或示例界面时，须对照 `docs/L3_DEFAULT_THEME.md` 使用 `$impeccable` 审查截图并打磨细节。
  5. **Git 整洁**：严禁提交 `build/`、`.tools/` 或临时产物；单次提交聚焦单个 Spec 任务。
