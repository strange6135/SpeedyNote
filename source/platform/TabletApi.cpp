#include "TabletApi.h"

#include <QGuiApplication>
#include <QSettings>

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

}  // namespace TabletApi
