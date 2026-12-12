// Syphon output (macOS): the picture's Metal texture is copied on the GPU into the server's shared surface, never read
// back. The server is pxs-texshare's.
#include "VideoOutput.h"
#include <pxs/texshare/syphon.h>
#include <rhi/qrhi.h>
#import <Metal/Metal.h>

namespace {
class SyphonOutput final : public GpuOutput {
public:
    bool start(const OutputSettings &settings, QRhi *rhi, QString *error) override {
        if (rhi->backend() != QRhi::Metal) {
            if (error) *error = "Syphon needs the Metal renderer.";
            return false;
        }
        const auto *native = static_cast<const QRhiMetalNativeHandles *>(rhi->nativeHandles());
        std::string why;
        server = pxs::texshare::syphon::createServer((__bridge void *)native->dev, settings.name.toStdString(), &why);
        if (!server && error) *error = QString::fromStdString(why);
        return server != nullptr;
    }
    void publish(QRhiCommandBuffer *cb, QRhiTexture *picture) override {
        cb->beginExternal();
        const auto *native = static_cast<const QRhiMetalCommandBufferNativeHandles *>(cb->nativeHandles());
        id<MTLCommandBuffer> commands = (id<MTLCommandBuffer>)native->commandBuffer;
        if (server->record((__bridge void *)commands, reinterpret_cast<void *>(picture->nativeTexture().object))) {
            const std::shared_ptr<pxs::texshare::syphon::Server> shared = server; // kept until the frame is announced
            [commands addCompletedHandler:^(id<MTLCommandBuffer>) { shared->publish(); }];
        }
        cb->endExternal();
    }
    int receivers() const override { return -1; } // Syphon only says whether there are any
private:
    std::shared_ptr<pxs::texshare::syphon::Server> server;
};
}

std::unique_ptr<GpuOutput> createSyphonOutput() { return std::make_unique<SyphonOutput>(); }
