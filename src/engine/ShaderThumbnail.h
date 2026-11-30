#pragma once
#include "ISFScanner.h"
#include <QImage>
#include <QJsonObject>
#include <QString>

// Stills of shaders for file browsers: Quick Look (macOS), Explorer (Windows), freedesktop thumbnailers (Linux).
// Needs a QGuiApplication; use from the GUI thread.
namespace ShaderThumbnail {
// Renders one frame, 16:9, at least 640 pixels wide (scaled down to maxSize afterwards): FX shaders filter the test
// card, transitions show the BEFORE and AFTER cards halfway, generators are taken a moment after they start.
// Returns a null image and the reason when OpenGL is unavailable or the shader does not render.
QImage render(const QByteArray &source, const QJsonObject &header, const QString &path, int maxSize,
              QString *error = nullptr);
// A card drawn without OpenGL: the shader's name and type, for when render() fails.
QImage card(const QString &name, ISFType type, int maxSize);
enum class Outcome { Rendered, Card, Unreadable, NotShader };
// The thumbnail of a shader file: render(), or card() when it does not render (problem then says why). Returns a null
// image when the file cannot be read or is not an ISF shader (the file browser then keeps its own icon).
QImage fromFile(const QString &path, int maxSize, Outcome *outcome = nullptr, QString *problem = nullptr);
}
