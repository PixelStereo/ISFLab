#pragma once
// What ISFLab's rendering shares on QRhi: Metal on macOS, Direct3D 11 on Windows, OpenGL elsewhere.
// Every texture ISFLab keeps holds its picture's bottom row first, on every backend: images are uploaded that way, and
// shaders draw upside down where the framebuffer's first row is the top (ndcFlip). ISF coordinates and gl_FragCoord
// then mean what they mean in OpenGL.
#include <QSize>
#include <QString>
#include <memory>
#include <rhi/qrhi.h>
#include <rhi/qshaderbaker.h>

class QOffscreenSurface;

// -1 where a picture drawn with y up would put its top row first (Metal, Direct3D).
inline float rhiNdcFlip(const QRhi *rhi) { return rhi->isYUpInFramebuffer() == rhi->isYUpInNDC() ? 1.f : -1.f; }

// A QRhi of its own, without a window: thumbnails, batch checks, tests.
class OffscreenRhi {
public:
    OffscreenRhi();
    ~OffscreenRhi();
    QRhi *rhi() const { return device.get(); } // nullptr when the system has no usable graphics API
private:
    std::unique_ptr<QOffscreenSurface> surface;
    std::unique_ptr<QRhi> device;
};

// Vulkan-flavoured GLSL 440 baked for `rhi`'s backend. Invalid, with `error` the compiler's log, when it does not
// compile. Results are kept by their text.
QShader bakeShader(const QRhi *rhi, const QByteArray &source, QShader::Stage stage, QString *error);

// A texture drawn over a whole render target (or a viewport of it), optionally upside down.
class Blitter {
public:
    // `flip`: the target's first row (in memory) shows the texture's last one. prepare() records the updates and is
    // called outside the pass; draw() inside a pass begun on the same target.
    bool prepare(QRhi *rhi, QRhiRenderTarget *target, QRhiTexture *source, bool flip, QRhiResourceUpdateBatch *updates);
    void draw(QRhiCommandBuffer *cb, const QRhiViewport &viewport);
    void release();
private:
    std::unique_ptr<QRhiBuffer> uniforms;
    std::unique_ptr<QRhiSampler> sampler;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
    std::unique_ptr<QRhiGraphicsPipeline> pipeline;
    QRhiTexture *bound = nullptr;
    quint64 boundSerial = 0;
    QVector<quint32> format;
};

// A texture and the render target that draws into it.
struct RhiTarget {
    std::unique_ptr<QRhiTexture> texture;
    std::unique_ptr<QRhiTextureRenderTarget> target;
    std::unique_ptr<QRhiRenderPassDescriptor> pass;
    bool create(QRhi *rhi, QRhiTexture::Format format, const QSize &size);
    void reset() { target.reset(); pass.reset(); texture.reset(); }
    QSize size() const { return texture ? texture->pixelSize() : QSize(); }
};
