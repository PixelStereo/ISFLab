// Spout input (Windows), through pxs-texshare's Direct3D 11 receiver: the sender's texture is copied into memory.
#include "LiveInput.h"
#include <pxs/texshare/spout.h>
#include <d3d11.h>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;

class SpoutInput final : public LiveInput {
public:
    explicit SpoutInput(QString sender) : sender(std::move(sender)) {}

    QList<LiveSender> senders() override {
        QList<LiveSender> result;
        for (const auto &source : pxs::texshare::spout::senders())
            result << LiveSender{QString::fromStdString(source.id), QString::fromStdString(source.name)};
        return result;
    }

    QImage frame() override {
        if (sender.isEmpty()) return {};
        if (!receiver) {
            if (!device && FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                                    D3D11_SDK_VERSION, &device, nullptr, &context)))
                return {};
            receiver = pxs::texshare::spout::createReceiver(device.Get(), sender.toStdString());
            if (!receiver) return {};
        }
        int width = 0, height = 0;
        auto *texture = static_cast<ID3D11Texture2D *>(receiver->frame(&width, &height));
        if (!texture || width < 1 || height < 1 || width > 8192 || height > 8192) return {};
        D3D11_TEXTURE2D_DESC description{};
        texture->GetDesc(&description);
        const bool rgba = description.Format == DXGI_FORMAT_R8G8B8A8_UNORM;
        D3D11_TEXTURE2D_DESC wanted{};
        if (staging) staging->GetDesc(&wanted);
        if (!staging || wanted.Width != description.Width || wanted.Height != description.Height ||
            wanted.Format != description.Format) {
            description.Usage = D3D11_USAGE_STAGING;
            description.BindFlags = 0;
            description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            description.MiscFlags = 0;
            staging.Reset();
            if (FAILED(device->CreateTexture2D(&description, nullptr, &staging))) return {};
        }
        context->CopyResource(staging.Get(), texture);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return {};
        const QImage pixels = QImage(static_cast<const uchar *>(mapped.pData), int(description.Width),
                                     int(description.Height), qsizetype(mapped.RowPitch),
                                     rgba ? QImage::Format_RGBA8888 : QImage::Format_ARGB32).copy();
        context->Unmap(staging.Get(), 0);
        return pixels;
    }
private:
    QString sender;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> staging;
    std::unique_ptr<pxs::texshare::spout::Receiver> receiver;
};
}

std::unique_ptr<LiveInput> createShareInput(const QString &sender, QSize) {
    return std::make_unique<SpoutInput>(sender);
}
