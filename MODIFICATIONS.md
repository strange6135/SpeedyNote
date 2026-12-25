# Modifications / 修改说明

This is an **unofficial modified version** of [SpeedyNote](https://github.com/alpha-liu-01/SpeedyNote)
by alpha-liu-01, based on upstream `main` at commit `e3f01e2` (tag `v2.0.0-alpha1` plus
four macOS build fixes). It is not affiliated with or endorsed
by the SpeedyNote project. Like the original, it is distributed under the
**GNU General Public License v3.0** (see [LICENSE](./LICENSE)).

本仓库是 [SpeedyNote](https://github.com/alpha-liu-01/SpeedyNote)（作者 alpha-liu-01）的**非官方修改版**，
基于上游 `main` 分支的 `e3f01e2` 提交（即 `v2.0.0-alpha1` 加上 4 个 macOS 构建修复），与 SpeedyNote 官方项目无关，也未经其认可。与原版一样，
本修改版以 **GNU 通用公共许可证 第 3 版（GPLv3）** 发布，见 [LICENSE](./LICENSE)。

## 2026-12-25 — Pen smoothing for touchpad and mouse / 触控板与鼠标笔刷平滑

Drawing with a touchpad or mouse used to produce stiff, jittery lines: the input had a fixed
pressure of 1.0 and no smoothing. This version adds:

以前用触控板或鼠标画线时，输入压力固定为 1.0，且没有任何防抖，线条生硬、发抖。本版本新增：

- **Stroke stabilizer** (dead zone / inertia preprocessing, arithmetic / velocity-based Gaussian
  averaging, cusp detection, closing spline at pen-up). Default for mouse and touchpad:
  velocity-based Gaussian + dead zone. Off for the stylus by default.
  **笔画防抖器**（死区 / 惯性预处理，算术平均 / 基于速度的高斯平均，尖角保留，抬笔补线）。
  鼠标和触控板默认使用"基于速度的高斯平均 + 死区"；手写笔默认关闭。
- **Simulated pressure** for mouse and touchpad from the drawing speed (Pen only).
  **模拟压感**：根据鼠标/触控板的书写速度推算压力（仅钢笔）。
- A **Pen Smoothing** settings tab, with Chinese translations.
  设置中新增 **"笔刷平滑"** 页，含中文翻译。

### Third-party code / 第三方代码

The stabilizer and the pressure inference are ported from
[Xournal++](https://github.com/xournalpp/xournalpp) (GPL-2.0-or-later, used here under GPL-3.0):
`src/core/control/tools/StrokeStabilizer.{h,cpp}` and
`PenInputHandler::inferPressureValue` in `src/core/gui/inputdevices/PenInputHandler.cpp`.

防抖器与压力推测移植自 [Xournal++](https://github.com/xournalpp/xournalpp)
（GPL-2.0 或更高版本，此处按 GPL-3.0 使用）。

### Files / 文件

Added / 新增:
- `source/strokes/StrokeStabilizer.h`, `source/strokes/StrokeStabilizer.cpp`
- `tests/strokes/StrokeStabilizerTest.cpp` (standalone test, no Qt needed)
- `MODIFICATIONS.md` (this file)

Modified / 修改:
- `source/viewport/tools/PenController.h`, `source/viewport/tools/PenController.cpp`
- `source/viewport/PointerEvent.h`, `source/viewport/InputRouter.cpp`
- `source/ControlPanelDialog.h`, `source/ControlPanelDialog.cpp`
- `source/Main.cpp`, `CMakeLists.txt`
- `resources/translations/app_zh.ts`, `resources/translations/app_zh.qm`
- `README.md` (notice at the top)

## 2026-12-25 — Stylus pressure response and tablet interface / 手写笔压感响应与数位板接口

- **Pressure curve** for the stylus: linear, firm and soft presets or a custom curve with draggable
  points, applied before the Pen preset's minimum width.
  手写笔**压感曲线**：线性 / 偏硬 / 偏软预设，或拖动控制点自定义，作用于钢笔最小线宽之前。
- **Full-width calibration** from strokes written on a test pad, and **pressure smoothing** that
  behaves the same at any tablet report rate.
  在测试区试写后**校准满粗压力**；**压感平滑**在任何数位板报告率下手感一致。
- **Tablet interface** choice on Windows: Windows Ink (default) or WinTab, for drivers (such as
  GAOMON's) that send pen input only through WinTab when Windows Ink is off.
  Windows 下可选**数位板接口**：Windows Ink（默认）或 WinTab，适用于关闭 Windows Ink 后只通过
  WinTab 发送笔输入的驱动（如高漫）。
- A **Pen Pressure** settings tab with a live test pad, with Chinese translations.
  设置中新增 **"压感"** 页，带实时测试区，含中文翻译。

### Third-party code / 第三方代码

The pressure curve (natural cubic spline sampled into a table, and the firm and soft stock curves)
and the pressure smoothing are ported from [ProCraft](https://github.com/bearcraft-studios/procraft)
(`crates/engine/src/curve.rs`, `crates/engine/src/stroke.rs`), Copyright (c) 2026 ArtCraft Team
and the ProCraft contributors, licensed MIT OR Apache-2.0 and used here under the MIT licence:
see [thirdparty/procraft/LICENSE-MIT](./thirdparty/procraft/LICENSE-MIT).

压感曲线（自然三次样条采样成查找表，以及偏硬、偏软两条预设曲线）和压感平滑移植自
[ProCraft](https://github.com/bearcraft-studios/procraft)，以 MIT 许可证使用，
许可证全文见 [thirdparty/procraft/LICENSE-MIT](./thirdparty/procraft/LICENSE-MIT)。

### Files / 文件

Added / 新增:
- `source/strokes/PressureCurve.h`, `source/strokes/PressureCurve.cpp`
- `source/ui/widgets/PressureCurveWidget.h`, `source/ui/widgets/PressureCurveWidget.cpp`
- `source/platform/TabletApi.h`, `source/platform/TabletApi.cpp`
- `tests/strokes/PressureCurveTest.cpp` (standalone test, no Qt needed)
- `thirdparty/procraft/LICENSE-MIT`, `thirdparty/procraft/README.md`

Modified / 修改:
- `source/viewport/tools/PenController.h`, `source/viewport/tools/PenController.cpp`
- `source/ControlPanelDialog.h`, `source/ControlPanelDialog.cpp`
- `source/Main.cpp`, `CMakeLists.txt`
- `resources/translations/app_zh.ts`, `resources/translations/app_zh.qm`

## 2026-12-25 — Brush cursor / 笔刷光标

- With the Pen or the Marker, a **ring as wide as the line** follows the stylus while it hovers, a
  thin dark line with a light edge so it shows on paper and ink alike; the mouse and the touchpad
  keep the ordinary arrow. It can be turned off on the **Pen Pressure** tab.
  使用钢笔或记号笔时，手写笔悬停处会显示**与线宽一样大的圆圈**（细黑线加白色外缘，在白纸和深色笔迹上都清晰）；
  鼠标和触控板仍显示普通箭头。可在 **"压感"** 页关闭。

The ring's look (dark line with a light edge outside it, a 2 px least radius) follows ProCraft's
brush cursor (`android/.../ui/Chrome.kt`, `BrushCursor` and `cursorRingRadius`; MIT, see
[thirdparty/procraft/LICENSE-MIT](./thirdparty/procraft/LICENSE-MIT)).
圆圈的画法参考 ProCraft 的笔刷光标（MIT 许可）。

Modified / 修改: `source/viewport/tools/PenController.{h,cpp}`, `source/core/DocumentViewport.cpp`,
`source/ControlPanelDialog.{h,cpp}`, `resources/translations/app_zh.{ts,qm}`.

The full change history is in the git log of this branch.
完整的改动记录见本分支的 git 提交历史。

## 2026-12-25 — Pen hover fixes / 笔悬停修复

- In split view, a stylus hovering across the divider no longer leaves the divider's resize cursor
  stuck over the page until the mouse moves. The system cursor is now hidden for the hovering
  stylus with one application-wide override, so it does not depend on which widget Qt last saw
  the mouse over.
  分屏时，笔悬停经过两栏之间的分割线后，页面上不再一直显示分割线的调整光标（以前要动一下鼠标才恢复）。
- Windows Ink's pen visual feedback (the ripple on a tap, the ring while pressing and holding, the
  barrel-button marks) is turned off for SpeedyNote's windows, so it no longer flashes under the
  pen while writing.
  关闭了 Windows Ink 的笔视觉反馈（点按时的波纹、长按时的圆环、笔侧键标记），写字时不再闪出波纹。

Modified / 修改: `source/viewport/tools/PenController.{h,cpp}`, `source/platform/TabletApi.{h,cpp}`,
`source/Main.cpp`.
