#pragma once
#include "LiveInput.h"
#include "MaterialGenerators.h"
#include "OutputManager.h"
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <QOpenGLFunctions>
#include <QObject>
#include <QVariant>
#include <memory>
#include <map>
#include <vector>
#include <utility>

class QOpenGLShaderProgram;
class QOpenGLTexture;
class QOpenGLFramebufferObject;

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

class ShaderEngine : public QObject, protected QOpenGLFunctions {
    Q_OBJECT
public:
    ShaderEngine();
    ~ShaderEngine() override;
    // The OpenGL version every context that renders shaders asks for; call before the QGuiApplication exists.
    static void configureDefaultFormat();

    // The caller owns the GL context and keeps it current for initialization,
    // rendering, cleanup, and changes that may release a live input.
    void initialize();
    void release();
    void render(GLuint framebuffer, const QSize &viewportSize);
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
    void renderShaderInputs(GLuint framebuffer, const QSize &viewportSize);
    void compile();
    void reportCompiled();
    void reportError(const QString &message);
    void updateVideoInput(GLuint framebuffer);
    bool createTextures();
    void uploadAudioTextures(int textureLimit);
    // Location of a uniform in the current program, looked up once per compile.
    int uniform(const QByteArray &name);
    QHash<QByteArray, int> uniformLocations;
    QByteArray source;
    QJsonObject header;
    QString path;
    QHash<QString, QVariant> values;
    QHash<QString, QImage> images;
    std::map<QString, std::unique_ptr<ShaderInput>> shaderInputs;
    QHash<QString, QString> types;
    std::unique_ptr<QOpenGLShaderProgram> program;
    std::vector<std::pair<QString, std::unique_ptr<QOpenGLTexture>>> textures;
    struct RenderPass {
        QString target;
        bool persistent = false;
        bool floatingPoint = false;
        QJsonValue width, height;
        std::unique_ptr<QOpenGLFramebufferObject> read, write;
    };
    std::vector<RenderPass> renderPasses;
    QSize fixedRenderSize;
    std::unique_ptr<QOpenGLFramebufferObject> fixedOutput;
    bool fixedOutputError = false;
    bool outputTargetFailed = false;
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
    GLuint vbo = 0, vao = 0;
};
