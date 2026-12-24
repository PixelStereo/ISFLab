#pragma once
#include "ISFScanner.h"
#include <QList>
#include <QMap>

// A shader file as read from disk. The parsed header and the type are derived once from the source:
// change the source through setSource() so that they stay consistent.
struct ShaderEntry {
    QString path;
    QByteArray source;
    std::optional<QJsonObject> header;
    bool madMapper = false;

    static ShaderEntry fromSource(const QString &path, const QByteArray &source);
    static std::optional<ShaderEntry> read(const QString &path);
    void setSource(const QByteArray &bytes);
    // The header the preview renders with: a MadMapper Material's header is derived from its source.
    std::optional<QJsonObject> previewHeader() const;
    ISFType type() const { return kind; }

private:
    ISFType kind = ISFType::Unknown;
};

struct ExportReport {
    int copied = 0, skipped = 0, moved = 0;
    QMap<QString, QString> copiedFiles;
    QStringList errors;
};

QStringList shaderFiles(const QString &folder, bool skipOrganized = false);
ExportReport exportShaders(const QList<ShaderEntry> &entries, const QString &destination);
QString copyShaderToFolder(const ShaderEntry &entry, const QString &destination, QString &created);
// Moves a shader with its vertex shader, under a name free for both in the folder. A vertex shader that another shader
// of the same name uses too is copied. Returns an error, or nothing
QString moveShaderToFolder(const QString &path, const QString &destination);
QByteArray shaderComparisonSource(const ShaderEntry &entry);
std::optional<QByteArray> shaderFingerprint(const ShaderEntry &entry);
