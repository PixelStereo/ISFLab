// isflab-thumbnail: the still of an ISF shader that file browsers show.
//     isflab-thumbnail <shader> <output.png> [maxSize]
// writes a PNG no larger than maxSize (256 by default). The Explorer thumbnail provider (Windows) and the freedesktop
// thumbnailer (Linux) run it in a process of its own, because a shader can crash or hang the OpenGL driver. It needs
// Qt GUI and OpenGL only, not the widgets of the application. (Quick Look extensions may not start processes: they
// render with ShaderThumbnail themselves, see src/quicklook.)
// Exit status: 0 written, 1 unreadable shader or unwritable output, 2 not an ISF shader (the file browser keeps its
// own icon), 3 timed out. A shader that does not render, or a system without OpenGL, gets a card with its name.
#include "ShaderEngine.h"
#include "ShaderThumbnail.h"
#include <QGuiApplication>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

int main(int argc, char **argv) {
    // Every file browser gives up on a slow thumbnail; a shader that hangs the driver must not keep the process.
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(20));
        std::fputs("Timed out rendering the thumbnail.\n", stderr);
        std::_Exit(3);
    }).detach();
#ifdef Q_OS_LINUX
    // Sandboxed thumbnailers (GNOME runs them in bubblewrap) have no display.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && qEnvironmentVariableIsEmpty("DISPLAY") &&
        qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    ShaderEngine::configureDefaultFormat(); // same GLSL version as the preview
    QGuiApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.size() < 3) {
        std::fputs("Usage: isflab-thumbnail <shader> <output.png> [maxSize]\n", stderr);
        return 1;
    }
    bool sized = true;
    const int maxSize = arguments.size() > 3 ? arguments.at(3).toInt(&sized) : 256;
    if (!sized || maxSize < 16 || maxSize > 4096) {
        std::fputs("The size must be a number of pixels between 16 and 4096.\n", stderr);
        return 1;
    }
    auto outcome = ShaderThumbnail::Outcome::Rendered;
    QString problem;
    const auto image = ShaderThumbnail::fromFile(arguments.at(1), maxSize, &outcome, &problem);
    if (outcome != ShaderThumbnail::Outcome::Rendered) std::fprintf(stderr, "%s\n", qPrintable(problem));
    if (outcome == ShaderThumbnail::Outcome::NotShader) return 2;
    if (image.isNull()) return 1;
    if (!image.save(arguments.at(2), "PNG")) {
        std::fputs("Cannot write the thumbnail.\n", stderr);
        return 1;
    }
    return 0;
}
