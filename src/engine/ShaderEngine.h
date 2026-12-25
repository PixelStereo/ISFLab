#pragma once
#include "LiveInput.h"
#include "MaterialGenerators.h"
#include "OutputManager.h"
#include "RhiSupport.h"
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <QObject>
#include <QVariant>
#include <memory>
#include <map>
#include <vector>
#include <utility>

// Stage names carried by ShaderEngine::glslDiagnostic. The UI compares against these, never literals.
namespace DiagnosticStage {
inline const QString Vertex = QStringLiteral("Vertex shader");
inline const QString Fragment = QStringLiteral("Fragment shader");
inline const QString Linking = QStringLiteral("Shader linking");
inline const QString MaterialInclude = QStringLiteral("Material include");
inline const QString MaterialVertexInclude = QStringLiteral("Material vertex include");
inline const QString MaterialWarning = QStringLiteral("Material warning");
inline const QString PreviewError = QStringLiteral("Preview error"); // set by the UI from a status message
}

// Renders an ISF shader through QRhi (Metal, Direct3D 11, or OpenGL on Linux) into a picture of its own, which is
// then drawn on the screen and shared with the video outputs. The picture's first row is its bottom (RhiSupport.h).
class ShaderEngine : public QObject {
    Q_OBJECT
public:
    ShaderEngine();
    ~ShaderEngine() override;
    // The caller owns the QRhi and its thread: initialize(), render(), release() and changes that may release a
    // live input happen there.
    void initialize(QRhi *rhi);
    void release();
    // Records one frame in `cb`, outside any pass: the picture, then, with a `screen`, the picture fitted on it.
    void render(QRhiCommandBuffer *cb, const QSize &viewportSize, QRhiRenderTarget *screen = nullptr);
    // One frame of its own (thumbnails, checks, tests): the picture, top row first; null when nothing could be drawn.
    QImage renderImage(const QSize &size);
    QRhiTexture *picture() const { return output ? output->texture.get() : nullptr; }
    struct AudioFrame {
        QList<QList<float>> wave, spectrum;
    };
    bool needsAudio() const;
    void setAudioFrame(std::shared_ptr<const AudioFrame> frame);
    bool isPlaying() const { return playing; }
    bool canTrackPointer() const { return program && !fixedOutputError; }
    void load(const QByteArray &source, const QJsonObject &header, const QString &path);
    QSize renderSize(const QSize &viewportSize) const;
    void setFixedRenderSize(const QSize &size);
    void setPlaying(bool playing);
    void setFilterEnabled(bool enabled);
    void seek(double time);
    void setValue(const QString &name, const QVariant &value);
    QVariant value(const QString &name) const;
    void setTransitionAnimation(bool enabled);
    void useTestCard();
    void setLiveInput(std::unique_ptr<LiveInput> input);
    void setShaderInput(const QString &name, const QByteArray &source, const QJsonObject &header, const QString &path);
    void setImage(const QString &name, const QImage &image);
    // The video outputs (Syphon, Spout, virtual webcam, OMT), disabled until the user enables them.
    OutputManager &outputs() { return outputManager; }
signals:
    // compiled is true when the preview renders; otherwise message explains why it does not.
    void status(const QString &message, bool compiled);
    void glslDiagnostic(const QString &stage, const QString &file, const QString &log, int line);
    void inputStatus(const QString &message);
    void testCardActiveChanged(bool active);
    void shaderInputError(const QString &name, const QString &message);
    void timeChanged(double time);
private:
    struct ShaderInput;
    struct Program;
    void renderShaderInputs(QRhiCommandBuffer *cb);
    bool renderPicture(QRhiCommandBuffer *cb, const QSize &viewportSize, QRhiResourceUpdateBatch *&updates);
    void compile(QRhiResourceUpdateBatch *updates);
    void reportCompiled();
    void reportError(const QString &message);
    void updateVideoInput(QRhiResourceUpdateBatch *updates);
    bool createTextures(QRhiResourceUpdateBatch *updates);
    void uploadAudioTextures(int textureLimit, QRhiResourceUpdateBatch *updates);
    bool ensurePicture(const QSize &size);
    QByteArray source;
    QJsonObject header;
    QString path;
    QHash<QString, QVariant> values;
    QHash<QString, QImage> images;
    std::map<QString, std::unique_ptr<ShaderInput>> shaderInputs;
    QHash<QString, QString> types;
    QRhi *rhi = nullptr;
    std::unique_ptr<Program> program;
    struct Texture {
        QString name;
        std::unique_ptr<QRhiTexture> texture; // null: an audio input not uploaded yet
        bool repeat = false;
    };
    std::vector<Texture> textures;
    // A TARGET of the PASSES: several passes may draw into the same one, in turn
    struct PassBuffer {
        QString name;
        bool persistent = false;
        bool floatingPoint = false;
        QJsonValue width, height;
        int draws = 0; // passes that draw into it
        QSize size;    // this frame's
        std::unique_ptr<RhiTarget> read, write;
    };
    std::vector<PassBuffer> passBuffers;
    struct RenderPass {
        int buffer = -1; // in passBuffers; none: the picture itself
        std::unique_ptr<QRhiBuffer> uniforms;
        std::unique_ptr<QRhiShaderResourceBindings> bindings;
        std::unique_ptr<QRhiGraphicsPipeline> pipeline;
        QVector<quint64> bound; // the textures the bindings show
    };
    std::vector<RenderPass> renderPasses;
    std::unique_ptr<RhiTarget> output;
    std::unique_ptr<QRhiBuffer> vertices;
    bool verticesUploaded = false;
    std::unique_ptr<QRhiSampler> clampSampler, repeatSampler;
    Blitter screenBlit, inputBlit, bufferBlit;
    std::unique_ptr<QRhiTexture> unfiltered; // the filter's input shown as it is
    QSize fixedRenderSize;
    bool fixedOutputError = false;
    OutputManager outputManager;
    QString bufferError;
    bool resetHistory = true;
    QElapsedTimer clock, videoClock, materialClock;
    std::unique_ptr<LiveInput> liveInput;
    QImage lastVideo, videoFrame;
    bool fxInput = false;
    bool filterEnabled = true;
    bool transitionAnimated = false;
    double transitionOffset = 0.0;
    QString lastInputStatus;
    double time = 0;
    int frame = 0;
    bool playing = true, dirty = true, imagesDirty = true;
    MaterialGenerators generators;
    QHash<QString, qint64> eventCounts; // event inputs and how many times each was triggered
    struct AudioTexture { bool spectrum; int width; };
    QHash<QString, AudioTexture> audioTextures;
    std::shared_ptr<const AudioFrame> audioFrame, uploadedAudio;
    QHash<QString, QJsonArray> materialChoices;
    QSet<QString> materialDefines;
};
