// Spout output (Windows): the picture's Direct3D 11 texture is copied on the GPU into the sender's shared texture, never
// read back. The sender is pxs-texshare's.
#include "VideoOutput.h"
#include <pxs/texshare/spout.h>
#include <rhi/qrhi.h>

namespace {
class SpoutOutput final : public GpuOutput {
public:
    bool start(const OutputSettings &settings, QRhi *rhi, QString *error) override {
        if (rhi->backend() != QRhi::D3D11) {
            if (error) *error = "Spout needs the Direct3D 11 renderer.";
            return false;
        }
        const auto *native = static_cast<const QRhiD3D11NativeHandles *>(rhi->nativeHandles());
        std::string why;
        sender = pxs::texshare::spout::createSender(native->dev, settings.name.toStdString(), &why);
        if (!sender && error) *error = QString::fromStdString(why);
        return sender != nullptr;
    }
    void publish(QRhiCommandBuffer *cb, QRhiTexture *picture) override {
        cb->beginExternal();
        sender->send(reinterpret_cast<void *>(picture->nativeTexture().object));
        cb->endExternal();
    }
private:
    std::unique_ptr<pxs::texshare::spout::Sender> sender;
};
}

std::unique_ptr<GpuOutput> createSpoutOutput() { return std::make_unique<SpoutOutput>(); }
