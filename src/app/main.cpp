#include "MainWindow.h"
#include "AppStyle.h"
#include "ShaderPreview.h"
#include "ShaderCheckWorker.h"
#include <cstring>
#include <QApplication>
#include <QLocale>
#include <QIcon>

#ifdef Q_OS_MACOS
void applyMacApplicationIcon();
#endif

#ifdef Q_OS_WIN
#include <QDir>
#include <qt_windows.h>
namespace {
// Explorer thumbnails of shaders: the provider installed next to ISFLab registers itself for the current user (no
// administrator rights), and points Explorer to this installation when another one registered it before.
void registerExplorerThumbnails() {
    const auto path = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/isflab-thumbnail-provider.dll");
    const HMODULE provider = LoadLibraryExW(reinterpret_cast<const wchar_t *>(path.utf16()), nullptr,
                                            LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!provider) return;
    using Register = HRESULT(STDAPICALLTYPE *)();
    if (const auto registerServer = reinterpret_cast<Register>(GetProcAddress(provider, "DllRegisterServer")))
        registerServer();
    FreeLibrary(provider);
}
}
#endif

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], ShaderCheckWorkerFlag) == 0) return runShaderCheckWorker(argc, argv);
    QLocale::setDefault(QLocale(QLocale::English));
#ifdef Q_OS_LINUX
    // Qt draws its own file dialogs unless a platform theme supplies native ones;
    // the desktop portal routes them to GNOME, KDE, etc. Keep any theme the user set.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME"))
        qputenv("QT_QPA_PLATFORMTHEME", "xdgdesktopportal");
#endif
    QApplication app(argc, argv);
    app.setApplicationName("ISFLab");
    app.setApplicationVersion(ISFLAB_VERSION);
    app.setOrganizationName("Pixel Stereo");
    app.setDesktopFileName("studio.pixelstereo.isflab");
#ifndef Q_OS_MACOS
    app.setWindowIcon(QIcon(":/assets/ISFLab-rounded.png"));
#endif

    if (!app.primaryScreen()) {
        qCritical("ISFLab requires a graphical desktop session.");
        return 1;
    }
#ifdef Q_OS_WIN
    registerExplorerThumbnails();
#endif
    AppStyle::apply(app);
    MainWindow window;
    window.show();
#ifdef Q_OS_MACOS
    applyMacApplicationIcon();
#endif
    return app.exec();
}
