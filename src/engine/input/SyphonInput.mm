// Syphon input (macOS), through pxs-texshare's Metal client: the sender's texture is copied into memory.
#include "LiveInput.h"
#include <pxs/texshare/syphon.h>
#import <Metal/Metal.h>

namespace {
class SyphonInput final : public LiveInput {
public:
    explicit SyphonInput(QString sender) : sender(std::move(sender)) {}

    QList<LiveSender> senders() override {
        QList<LiveSender> result;
        for (const auto &source : pxs::texshare::syphon::servers())
            result << LiveSender{QString::fromStdString(source.id), QString::fromStdString(source.name)};
        return result;
    }

    QImage frame() override {
        if (sender.isEmpty()) return {};
        @autoreleasepool {
            if (!client) {
                device = MTLCreateSystemDefaultDevice();
                queue = [device newCommandQueue];
                client = pxs::texshare::syphon::createClient((__bridge void *)device, sender.toStdString());
                if (!client) return {};
            }
            int width = 0, height = 0;
            id<MTLTexture> image = (__bridge id<MTLTexture>)client->frame(&width, &height);
            if (!image || width < 1 || height < 1 || width > 8192 || height > 8192) return {};
            const NSUInteger stride = NSUInteger(width) * 4, bytes = stride * NSUInteger(height);
            if (!buffer || buffer.length != bytes) buffer = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
            id<MTLCommandBuffer> commands = [queue commandBuffer];
            id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
            [blit copyFromTexture:image sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(width, height, 1) toBuffer:buffer destinationOffset:0
           destinationBytesPerRow:stride destinationBytesPerImage:bytes];
            [blit endEncoding];
            [commands commit];
            [commands waitUntilCompleted];
            const bool rgba = image.pixelFormat == MTLPixelFormatRGBA8Unorm;
            const QImage pixels(static_cast<const uchar *>(buffer.contents), width, height, qsizetype(stride),
                                rgba ? QImage::Format_RGBA8888 : QImage::Format_ARGB32);
            // Syphon's first row is the bottom of the picture
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            return pixels.flipped(Qt::Vertical);
#else
            return pixels.mirrored();
#endif
        }
    }
private:
    QString sender;
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLBuffer> buffer = nil;
    std::unique_ptr<pxs::texshare::syphon::Client> client;
};
}

std::unique_ptr<LiveInput> createShareInput(const QString &sender, QSize) {
    return std::make_unique<SyphonInput>(sender);
}
