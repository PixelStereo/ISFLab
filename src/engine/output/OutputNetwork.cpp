// NDI and OMT outputs: the picture is read back and sent over the network as BGRX. The transports are pxs-av's
// (third_party/pxs-av), which loads the NDI runtime, libomt and libvmx at run time: ISFLab builds and runs without them,
// an output works as soon as they are found (the output settings' folder, NDI_RUNTIME_DIR_V6 or OMT_LIBRARY_DIR, next to
// the application, or the system's library folders). NDI® is a registered trademark of Vizrt NDI AB.
#include "VideoOutput.h"
#include "PixelConvert.h"
#ifdef ISFLAB_OUTPUT_NDI
#include <pxs/av/ndi.h>
#endif
#ifdef ISFLAB_OUTPUT_OMT
#include <pxs/av/omt.h>
#endif

namespace {
constexpr int kFrameRate = 60; // the preview repaints at 60 Hz
using Create = std::unique_ptr<pxs::av::VideoSender> (*)(const pxs::av::SenderOptions &, std::string *);

class NetworkOutput final : public CpuOutput {
public:
    explicit NetworkOutput(Create create) : create(create) {}
    bool start(const OutputSettings &settings, QSize, QString *error) override {
        pxs::av::SenderOptions options;
        options.name = settings.name.toStdString();
        options.load.folder = settings.libraryFolder.toStdString();
        options.quality = settings.omtQuality;
        std::string why;
        sender = create(options, &why);
        if (!sender && error) *error = QString::fromStdString(why);
        return sender != nullptr;
    }
    void send(const CpuFrame &frame) override {
        const size_t bytes = size_t(frame.width) * size_t(frame.height) * 4;
        bgra.resize(bytes); // reallocates only when the picture's size changes
        PixelConvert::rgbaBottomUpToBgra(frame.rgba.data(), frame.width, frame.height, bgra.data());
        pxs::av::VideoFrame video;
        video.data = bgra.data();
        video.width = frame.width;
        video.height = frame.height;
        video.stride = frame.width * 4;
        video.format = pxs::av::PixelFormat::Bgrx; // the picture is sent without its alpha
        video.fpsN = kFrameRate;
        video.fpsD = 1;
        video.timestamp = frame.timestamp100ns;
        sender->send(video);
        if ((++count % 30) == 1) receiverCount = sender->receivers();
    }
private:
    Create create;
    std::unique_ptr<pxs::av::VideoSender> sender;
    std::vector<uint8_t> bgra;
    unsigned count = 0;
};
}

#ifdef ISFLAB_OUTPUT_NDI
std::unique_ptr<CpuOutput> createNdiOutput() { return std::make_unique<NetworkOutput>(&pxs::av::ndi::createSender); }
#endif
#ifdef ISFLAB_OUTPUT_OMT
std::unique_ptr<CpuOutput> createOmtOutput() { return std::make_unique<NetworkOutput>(&pxs::av::omt::createSender); }
#endif
