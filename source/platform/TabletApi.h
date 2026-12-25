#pragma once

// ============================================================================
// TabletApi - which Windows tablet interface Qt reads the pen from
// ============================================================================
// Qt 6 on Windows reads pens through Windows Ink (WM_POINTER) by default. Most
// tablet drivers (Wacom, Huion, GAOMON, XP-Pen...) also offer WinTab, which
// still gives pressure when Windows Ink is switched off in the driver, and
// which some drivers report more faithfully. Qt switches between the two
// through a private native interface; builds without Qt's private headers, Qt 5
// and other platforms only offer the default.
// ============================================================================

namespace TabletApi {

/// The WinTab switch is built in and the platform is Windows.
bool canChooseWinTab();

/// Qt reads the pen through WinTab now.
bool isWinTabEnabled();

/// Switch Qt to WinTab (true) or Windows Ink (false). Returns whether Qt
/// accepted it (false when WinTab is unavailable, e.g. no wintab32.dll).
bool setWinTabEnabled(bool enabled);

/// The saved choice (QSettings tools/tablet/useWinTab, default false).
bool savedUseWinTab();
void saveUseWinTab(bool useWinTab);

/// Turn off Windows Ink's pen visual feedback (the ripple on a tap, the ring
/// while pressing and holding, the barrel-button marks) for every window the
/// application shows from now on. Those effects are drawn by Windows over the
/// ink and get in the way of writing. No-op off Windows.
void disablePenVisualFeedback();

}  // namespace TabletApi
