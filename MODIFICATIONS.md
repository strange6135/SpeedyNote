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

The full change history is in the git log of this branch.
完整的改动记录见本分支的 git 提交历史。
