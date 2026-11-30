#include "ShaderThumbnail.h"
#include "Library.h"
#include "ShaderEngine.h"
#include <QFileInfo>
#include <QFont>
#include <QLinearGradient>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QPainter>

namespace {
QSize renderSize(int maxSize) {
    const int width = qBound(640, maxSize, 1920);
    return {width, width * 9 / 16};
}

QImage fitted(const QImage &image, int maxSize) {
    if (image.width() <= maxSize && image.height() <= maxSize) return image;
    return image.scaled(maxSize, maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
}

namespace ShaderThumbnail {
QImage render(const QByteArray &source, const QJsonObject &header, const QString &path, int maxSize,
              QString *error) {
    const auto fail = [&](const QString &message) {
        if (error) *error = message;
        return QImage();
    };
    QOpenGLContext context;
    context.setFormat(QSurfaceFormat::defaultFormat());
    if (!context.create()) return fail("Cannot create an OpenGL context.");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    if (!surface.isValid() || !context.makeCurrent(&surface)) return fail("Cannot use an offscreen OpenGL surface.");

    const QSize size = renderSize(maxSize);
    QImage image;
    QString status;
    bool compiled = false;
    {
        ShaderEngine engine;
        QObject::connect(&engine, &ShaderEngine::status, [&](const QString &message, bool ok) {
            status = message;
            compiled = ok;
        });
        engine.initialize();
        QOpenGLFramebufferObject target(size);
        if (target.isValid()) {
            engine.load(source, header, path);
            if (ISFScanner::classify(header) == ISFType::Transition) engine.setValue("progress", 0.5);
            // Many generators start black or empty: show them a moment later. Time stands still while paused,
            // and the frames before the last one fill persistent buffers (feedback, trails).
            engine.seek(1.5);
            engine.setPlaying(false);
            engine.render(target.handle(), size); // compiles, and reports through status()
            for (int frame = 1; frame < 8 && compiled; ++frame) engine.render(target.handle(), size);
            if (compiled) image = target.toImage().convertToFormat(QImage::Format_RGB32);
        } else {
            status = "Cannot allocate an offscreen buffer.";
        }
        engine.release();
    }
    context.doneCurrent();
    if (image.isNull()) return fail(status.isEmpty() ? QString("The shader did not render.") : status);
    return fitted(image, maxSize);
}

QImage card(const QString &name, ISFType type, int maxSize) {
    const QSize size = renderSize(maxSize);
    QImage image(size, QImage::Format_RGB32);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    QLinearGradient background(0, 0, size.width(), size.height());
    background.setColorAt(0, QColor("#1b1f2a"));
    background.setColorAt(1, QColor("#0f1116"));
    p.fillRect(image.rect(), background);
    const QColor accent = type == ISFType::Generator ? QColor("#69d9d7")
        : type == ISFType::FX ? QColor("#f8cc63")
        : type == ISFType::Transition ? QColor("#db8be6") : QColor("#839bff");
    const int margin = size.width() / 16;
    p.fillRect(QRect(0, size.height() - size.height() / 24, size.width(), size.height() / 24), accent);
    QFont label("Sans Serif");
    label.setPixelSize(size.height() / 12);
    label.setWeight(QFont::DemiBold);
    label.setLetterSpacing(QFont::PercentageSpacing, 112);
    p.setFont(label);
    p.setPen(accent);
    p.drawText(QRect(margin, margin, size.width() - 2 * margin, size.height() / 6), Qt::AlignLeft | Qt::AlignTop,
               "ISF " + ISFScanner::typeToString(type).toUpper());
    QFont title("Sans Serif");
    title.setPixelSize(size.height() / 7);
    title.setWeight(QFont::Bold);
    p.setFont(title);
    p.setPen(QColor("#f4f1e9"));
    p.drawText(QRect(margin, size.height() / 3, size.width() - 2 * margin, size.height() / 2),
               Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
               p.fontMetrics().elidedText(name, Qt::ElideRight, 2 * (size.width() - 2 * margin)));
    p.end();
    return fitted(image, maxSize);
}

QImage fromFile(const QString &path, int maxSize, Outcome *outcome, QString *problem) {
    const auto report = [&](Outcome result, const QString &message) {
        if (outcome) *outcome = result;
        if (problem && !message.isEmpty()) *problem = message;
    };
    const auto entry = ShaderEntry::read(path);
    if (!entry) {
        report(Outcome::Unreadable, "Cannot read the shader.");
        return {};
    }
    const auto header = entry->previewHeader();
    if (!header || entry->type() == ISFType::NonISF || entry->type() == ISFType::Unknown) {
        report(Outcome::NotShader, "Not an ISF shader.");
        return {};
    }
    QString error;
    const auto image = render(entry->source, *header, entry->path, maxSize, &error);
    if (!image.isNull()) {
        report(Outcome::Rendered, {});
        return image;
    }
    report(Outcome::Card, error);
    return card(QFileInfo(entry->path).completeBaseName(), entry->type(), maxSize);
}
}
