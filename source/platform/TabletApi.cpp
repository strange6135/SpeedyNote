#include "TabletApi.h"

#include <QEvent>
#include <QGuiApplication>
#include <QObject>
#include <QSettings>
#include <QWindow>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#if defined(SN_HAS_WINTAB_SWITCH)
#include <QtGui/private/qguiapplication_p.h>  // QNativeInterface::Private::QWindowsApplication
#endif

namespace TabletApi {

#if defined(SN_HAS_WINTAB_SWITCH)
namespace {
QNativeInterface::Private::QWindowsApplication* windowsApp()
{
    return qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::Private::QWindowsApplication>()
                   : nullptr;
}
}  // namespace
#endif

bool canChooseWinTab()
{
#if defined(SN_HAS_WINTAB_SWITCH)
    return windowsApp() != nullptr;
#else
    return false;
#endif
}

bool isWinTabEnabled()
{
#if defined(SN_HAS_WINTAB_SWITCH)
    if (auto* app = windowsApp()) {
        return app->isWinTabEnabled();
    }
#endif
    return false;
}

bool setWinTabEnabled(bool enabled)
{
#if defined(SN_HAS_WINTAB_SWITCH)
    if (auto* app = windowsApp()) {
        return app->setWinTabEnabled(enabled);
    }
#else
    Q_UNUSED(enabled);
#endif
    return false;
}

bool savedUseWinTab()
{
    QSettings settings(QStringLiteral("SpeedyNote"), QStringLiteral("App"));
    return settings.value(QStringLiteral("tools/tablet/useWinTab"), false).toBool();
}

void saveUseWinTab(bool useWinTab)
{
    QSettings settings(QStringLiteral("SpeedyNote"), QStringLiteral("App"));
    settings.setValue(QStringLiteral("tools/tablet/useWinTab"), useWinTab);
}

#ifdef Q_OS_WIN
namespace {

// FEEDBACK_TYPE values (winuser.h, Windows 8+), spelled out so older SDK
// headers build too; the function is looked up at run time for the same reason.
enum : int {
    kFeedbackPenBarrelVisualization = 2,
    kFeedbackPenTap = 3,
    kFeedbackPenDoubleTap = 4,
    kFeedbackPenPressAndHold = 5,
    kFeedbackPenRightTap = 6,
};
using SetWindowFeedbackSettingFn = BOOL(WINAPI*)(HWND, int, DWORD, UINT32, const void*);

SetWindowFeedbackSettingFn setWindowFeedbackSetting()
{
    static const auto fn = reinterpret_cast<SetWindowFeedbackSettingFn>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowFeedbackSetting")));
    return fn;
}

void disableFeedbackFor(QWindow* window)
{
    const SetWindowFeedbackSettingFn fn = setWindowFeedbackSetting();
    if (!fn || !window || !window->handle()) {
        return;
    }
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    const BOOL off = FALSE;
    for (int feedback : {kFeedbackPenBarrelVisualization, kFeedbackPenTap, kFeedbackPenDoubleTap,
                         kFeedbackPenPressAndHold, kFeedbackPenRightTap}) {
        fn(hwnd, feedback, 0, sizeof(off), &off);
    }
}

/// Applies the setting to each window as it is shown (its native window
/// exists by then); showing again costs five cheap calls.
class PenFeedbackFilter : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Show && watched->isWindowType()) {
            disableFeedbackFor(static_cast<QWindow*>(watched));
        }
        return false;
    }
};

}  // namespace
#endif

void disablePenVisualFeedback()
{
#ifdef Q_OS_WIN
    static bool installed = false;
    if (installed || !qGuiApp) {
        return;
    }
    installed = true;
    qGuiApp->installEventFilter(new PenFeedbackFilter(qGuiApp));
    const auto windows = QGuiApplication::allWindows();
    for (QWindow* window : windows) {
        if (window->isVisible()) {
            disableFeedbackFor(window);
        }
    }
#endif
}

}  // namespace TabletApi
