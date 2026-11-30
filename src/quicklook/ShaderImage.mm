#import "ShaderImage.h"
#include "ISFScanner.h"
#include "Library.h"
#include "ShaderEngine.h"
#include "ShaderThumbnail.h"
#include <QBuffer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <algorithm>
#include <functional>

namespace {
NSError *quickLookError(const QString &message) {
    return [NSError errorWithDomain:@"studio.pixelstereo.isflab.quicklook" code:1
                           userInfo:@{NSLocalizedDescriptionKey: message.toNSString()}];
}

// Qt runs on the main thread of the extension, which Quick Look leaves to its run loop; requests arrive on other
// threads and wait for their turn.
void onMainThread(const std::function<void()> &work) {
    if (NSThread.isMainThread) work();
    else dispatch_sync(dispatch_get_main_queue(), ^{ work(); });
}

// Qt stops the process when it has no platform plugin: the Quick Look extension then reports an error instead.
bool ensureApplication() {
    if (QCoreApplication::instance()) return true;
    // The sandbox lets the extension list its own bundle only: it carries Qt's Cocoa platform plugin.
    const auto plugins = QString::fromNSString(NSBundle.mainBundle.builtInPlugInsPath);
    if (!QFileInfo::exists(plugins + "/platforms/libqcocoa.dylib")) return false;
    QCoreApplication::setLibraryPaths({plugins});
    // Qt is a guest here: it must not take over NSApplication (menu bar, Dock icon).
    QCoreApplication::setAttribute(Qt::AA_PluginApplication);
    ShaderEngine::configureDefaultFormat();
    static int argc = 1;
    static char name[] = "ISFLab Quick Look";
    static char *argv[] = {name, nullptr};
    new QGuiApplication(argc, argv); // for the life of the extension
    return true;
}

QImage shaderImage(NSURL *shader, NSInteger maxSize, NSError **error) {
    QImage image;
    QString problem;
    onMainThread([&] {
        if (!ensureApplication()) {
            problem = "Qt's platform plugin is missing from the Quick Look extension.";
            return;
        }
        image = ShaderThumbnail::fromFile(QString::fromNSString(shader.path), int(std::clamp<NSInteger>(maxSize, 16, 4096)),
                                          nullptr, &problem);
    });
    if (image.isNull() && error) *error = quickLookError(problem);
    return image;
}

QString escaped(const QJsonValue &value) { return value.toVariant().toString().toHtmlEscaped(); }

QString inputRange(const QJsonObject &input) {
    const auto min = input.value("MIN"), max = input.value("MAX");
    if (min.isDouble() && max.isDouble()) return QString("%1 – %2").arg(min.toDouble()).arg(max.toDouble());
    const auto labels = input.value("LABELS").toArray();
    QStringList names;
    for (const auto &label : labels) names << label.toString();
    return names.join(", ").toHtmlEscaped();
}
}

CGImageRef ISFLabCreateShaderImage(NSURL *shader, NSInteger maxSize, NSError **error) {
    const QImage image = shaderImage(shader, maxSize, error);
    return image.isNull() ? nullptr : image.toCGImage();
}

NSString *ISFLabShaderPage(NSURL *shader, NSInteger maxSize, NSData **frame, NSError **error) {
    const QImage image = shaderImage(shader, maxSize, error);
    if (image.isNull()) return nil;
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    *frame = png.toNSData();

    const auto path = QString::fromNSString(shader.path);
    const auto entry = ShaderEntry::read(path);
    const QJsonObject header = entry ? entry->previewHeader().value_or(QJsonObject()) : QJsonObject();
    QString html = R"(<!DOCTYPE html><html><head><meta charset="utf-8"><style>
:root { color-scheme: light dark; --muted: #6b7280; --line: #d1d5db; }
@media (prefers-color-scheme: dark) { :root { --muted: #9ca3af; --line: #374151; } }
body { font: 13px -apple-system, sans-serif; margin: 0; padding: 20px; }
img { display: block; width: 100%; max-width: )" + QString::number(image.width()) + R"(px; border-radius: 6px; }
h1 { font-size: 20px; margin: 16px 0 2px; }
.type { color: var(--muted); text-transform: uppercase; letter-spacing: .08em; font-size: 11px; font-weight: 600; }
p { margin: 8px 0; } .muted { color: var(--muted); }
table { border-collapse: collapse; margin-top: 12px; width: 100%; }
th, td { text-align: left; padding: 4px 12px 4px 0; border-bottom: 1px solid var(--line); vertical-align: top; }
th { color: var(--muted); font-weight: 500; }
</style></head><body><img src="cid:frame.png" alt="">)";
    html += "<h1>" + QFileInfo(path).completeBaseName().toHtmlEscaped() + "</h1>";
    html += "<div class=\"type\">" + (entry ? ISFScanner::typeToString(entry->type()) : QString()).toHtmlEscaped() +
            "</div>";
    if (const auto description = header.value("DESCRIPTION").toString(); !description.isEmpty())
        html += "<p>" + description.toHtmlEscaped() + "</p>";
    if (const auto credit = header.value("CREDIT").toString(); !credit.isEmpty())
        html += "<p class=\"muted\">" + credit.toHtmlEscaped() + "</p>";
    if (const auto categories = ISFScanner::categories(header); !categories.isEmpty())
        html += "<p class=\"muted\">" + categories.join(" · ").toHtmlEscaped() + "</p>";
    const auto inputs = header.value("INPUTS").toArray();
    if (!inputs.isEmpty()) {
        html += "<table><tr><th>Input</th><th>Type</th><th>Range</th></tr>";
        for (const auto &value : inputs) {
            const auto input = value.toObject();
            const auto label = input.value("LABEL").toString();
            html += "<tr><td>" + (label.isEmpty() ? escaped(input.value("NAME")) : label.toHtmlEscaped()) +
                    "</td><td>" + escaped(input.value("TYPE")) + "</td><td>" + inputRange(input) + "</td></tr>";
        }
        html += "</table>";
    }
    html += "</body></html>";
    return html.toNSString();
}
