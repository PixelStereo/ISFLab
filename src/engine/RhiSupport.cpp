#include "RhiSupport.h"
#include <QCryptographicHash>
#include <QHash>
#include <QMutex>
#include <QOffscreenSurface>
#include <QSurfaceFormat>

OffscreenRhi::OffscreenRhi() {
#if defined(Q_OS_MACOS)
    QRhiMetalInitParams params;
    device.reset(QRhi::create(QRhi::Metal, &params));
#elif defined(Q_OS_WIN)
    QRhiD3D11InitParams params;
    device.reset(QRhi::create(QRhi::D3D11, &params));
#else
    QRhiGles2InitParams params;
    surface.reset(QRhiGles2InitParams::newFallbackSurface(QSurfaceFormat::defaultFormat()));
    params.fallbackSurface = surface.get();
    params.format = QSurfaceFormat::defaultFormat();
    device.reset(QRhi::create(QRhi::OpenGLES2, &params));
#endif
}

OffscreenRhi::~OffscreenRhi() { device.reset(); } // before its surface

QShader bakeShader(const QRhi *rhi, const QByteArray &source, QShader::Stage stage, QString *error) {
    struct Baked { QShader shader; QString error; };
    static QMutex mutex;
    static QHash<QByteArray, Baked> cache;
    const QByteArray key = QCryptographicHash::hash(source, QCryptographicHash::Sha256) + char(rhi->backend()) + char(stage);
    {
        QMutexLocker lock(&mutex);
        if (const auto found = cache.constFind(key); found != cache.cend()) {
            if (error) *error = found->error;
            return found->shader;
        }
    }
    QShaderBaker baker;
    baker.setSourceString(source, stage);
    QList<QShaderBaker::GeneratedShader> targets;
    switch (rhi->backend()) {
    case QRhi::Metal: targets = {{QShader::MslShader, QShaderVersion(21)}}; break;
    case QRhi::D3D11:
    case QRhi::D3D12: targets = {{QShader::HlslShader, QShaderVersion(50)}}; break;
    case QRhi::OpenGLES2:
        targets = {{QShader::GlslShader, QShaderVersion(150)}, {QShader::GlslShader, QShaderVersion(130)},
                   {QShader::GlslShader, QShaderVersion(300, QShaderVersion::GlslEs)}};
        break;
    default: targets = {{QShader::SpirvShader, QShaderVersion(100)}}; break;
    }
    baker.setGeneratedShaders(targets);
    baker.setGeneratedShaderVariants({QShader::StandardShader});
    Baked result{baker.bake(), {}};
    if (!result.shader.isValid()) result.error = baker.errorMessage();
    QMutexLocker lock(&mutex);
    if (cache.size() > 256) cache.clear();
    cache.insert(key, result);
    if (error) *error = result.error;
    return result.shader;
}

bool Blitter::prepare(QRhi *rhi, QRhiRenderTarget *target, QRhiTexture *source, bool flip,
                      QRhiResourceUpdateBatch *updates) {
    static const char vertex[] =
        "#version 440\n"
        "layout(std140, binding = 0) uniform Blit { float ndcFlip; float flip; };\n"
        "layout(location = 0) out vec2 uv;\n"
        "void main() {\n"
        "    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
        "    uv = vec2(p.x, flip > 0.5 ? 1.0 - p.y : p.y);\n"
        "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
        "    gl_Position.y *= ndcFlip;\n"
        "}\n";
    static const char fragment[] =
        "#version 440\n"
        "layout(location = 0) in vec2 uv;\n"
        "layout(location = 0) out vec4 color;\n"
        "layout(binding = 1) uniform sampler2D image;\n"
        "void main() { color = texture(image, uv); }\n";
    if (!uniforms) {
        uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
        sampler.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                      QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        if (!uniforms->create() || !sampler->create()) { release(); return false; }
    }
    if (bound != source || boundSerial != source->globalResourceId() || !bindings) {
        bindings.reset(rhi->newShaderResourceBindings());
        bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, uniforms.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, source, sampler.get())});
        if (!bindings->create()) { release(); return false; }
        bound = source;
        boundSerial = source->globalResourceId();
    }
    auto *pass = target->renderPassDescriptor();
    if (!pipeline || format != pass->serializedFormat()) {
        QString error;
        const auto vs = bakeShader(rhi, vertex, QShader::VertexStage, &error);
        const auto fs = bakeShader(rhi, fragment, QShader::FragmentStage, &error);
        if (!vs.isValid() || !fs.isValid()) { qWarning("ISFLab: %s", qPrintable(error)); return false; }
        pipeline.reset(rhi->newGraphicsPipeline());
        pipeline->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
        pipeline->setShaderResourceBindings(bindings.get());
        pipeline->setRenderPassDescriptor(pass);
        pipeline->setSampleCount(target->sampleCount());
        if (!pipeline->create()) { pipeline.reset(); return false; }
        format = pass->serializedFormat();
    }
    // Rows as they are in memory: a straight copy reads upside down where NDC's top is the target's first row
    const float values[4] = {rhi->isYUpInNDC() ? 1.f : -1.f, flip != !rhi->isYUpInFramebuffer() ? 1.f : 0.f, 0.f, 0.f};
    updates->updateDynamicBuffer(uniforms.get(), 0, sizeof values, values);
    return true;
}

void Blitter::draw(QRhiCommandBuffer *cb, const QRhiViewport &viewport) {
    cb->setGraphicsPipeline(pipeline.get());
    cb->setViewport(viewport);
    cb->setShaderResources(bindings.get());
    cb->draw(3);
}

void Blitter::release() {
    pipeline.reset();
    bindings.reset();
    sampler.reset();
    uniforms.reset();
    bound = nullptr;
    format.clear();
}

bool RhiTarget::create(QRhi *rhi, QRhiTexture::Format textureFormat, const QSize &size) {
    reset();
    texture.reset(rhi->newTexture(textureFormat, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
    if (!texture->create()) { reset(); return false; }
    target.reset(rhi->newTextureRenderTarget({texture.get()}));
    pass.reset(target->newCompatibleRenderPassDescriptor());
    target->setRenderPassDescriptor(pass.get());
    if (!target->create()) { reset(); return false; }
    return true;
}
