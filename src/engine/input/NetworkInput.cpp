// The live inputs of the platform (Syphon, Spout, shared memory) and, through pxs-av, NDI and OMT sources of the
// network. A source's id says which it is: "ndi:…", "omt:…", or the platform's own.
#include "LiveInput.h"
#ifdef ISFLAB_OUTPUT_NDI
#include <pxs/av/ndi.h>
#endif
#ifdef ISFLAB_OUTPUT_OMT
#include <pxs/av/omt.h>
#endif
#include <pxs/av/video.h>
#include <atomic>
#include <mutex>
#include <thread>

namespace {
// A finder takes a moment to see the sources: it is kept while the application runs.
void addSources(QList<LiveSender> &result, pxs::av::Finder *finder, const QString &prefix, const QString &transport) {
    if (!finder) return;
    for (const auto &source : finder->sources())
        result << LiveSender{prefix + QString::fromStdString(source.id),
                             transport + " — " + QString::fromStdString(source.name)};
}

// Captured in a thread of its own: opening a receiver and waiting for a picture would hold the preview.
class NetworkInput final : public LiveInput {
public:
    using Open = std::unique_ptr<pxs::av::VideoReceiver> (*)(const std::string &, const pxs::av::ReceiverOptions &,
                                                             std::string *);
    NetworkInput(Open open, const QString &source) {
        thread = std::thread([this, open, id = source.toStdString()] {
            pxs::av::ReceiverOptions options;
            options.name = "ISFLab";
            options.preferred = pxs::av::PixelFormat::Rgba;
            std::string why;
            const auto receiver = open(id, options, &why);
            if (!receiver) {
                std::lock_guard lock(mutex);
                problem = QString::fromStdString(why);
                return;
            }
            while (!stopping) {
                const auto *video = receiver->capture(100);
                if (!video) continue;
                auto picture = image(*video);
                std::lock_guard lock(mutex);
                if (!picture.isNull()) latest = std::move(picture);
            }
        });
    }
    ~NetworkInput() override {
        stopping = true;
        thread.join();
    }
    QString error() const override {
        std::lock_guard lock(mutex);
        return problem;
    }
    QImage frame() override {
        std::lock_guard lock(mutex);
        return std::exchange(latest, QImage());
    }
private:
    static QImage image(const pxs::av::VideoFrame &video) {
        using Format = pxs::av::PixelFormat;
        const auto format = video.format == Format::Rgba ? QImage::Format_RGBA8888
            : video.format == Format::Rgbx ? QImage::Format_RGBX8888
            : video.format == Format::Bgra ? QImage::Format_ARGB32
            : video.format == Format::Bgrx ? QImage::Format_RGB32 : QImage::Format_Invalid;
        if (format == QImage::Format_Invalid || video.width > 8192 || video.height > 8192) return {};
        return QImage(video.data, video.width, video.height, video.stride, format).copy();
    }
    mutable std::mutex mutex;
    QImage latest;
    QString problem;
    std::atomic<bool> stopping{false};
    std::thread thread;
};

class AllInputs final : public LiveInput {
public:
    QList<LiveSender> senders() override {
        QList<LiveSender> result;
        if (const auto platform = createShareInput({}, {})) result = platform->senders();
#ifdef ISFLAB_OUTPUT_NDI
        static auto *ndi = pxs::av::ndi::createFinder().release();
#endif
#ifdef ISFLAB_OUTPUT_OMT
        static auto *omt = pxs::av::omt::createFinder().release();
#endif
        static bool listened = false;
        if (!std::exchange(listened, true)) std::this_thread::sleep_for(std::chrono::seconds(1)); // the first answers
#ifdef ISFLAB_OUTPUT_NDI
        addSources(result, ndi, "ndi:", "NDI");
#endif
#ifdef ISFLAB_OUTPUT_OMT
        addSources(result, omt, "omt:", "OMT");
#endif
        return result;
    }
    QImage frame() override { return {}; }
};
}

std::unique_ptr<LiveInput> createLiveInput(const QString &sender, QSize dimensions) {
    if (sender.isEmpty()) return std::make_unique<AllInputs>();
#ifdef ISFLAB_OUTPUT_NDI
    if (sender.startsWith("ndi:"))
        return std::make_unique<NetworkInput>(&pxs::av::ndi::createReceiver, sender.mid(4));
#endif
#ifdef ISFLAB_OUTPUT_OMT
    if (sender.startsWith("omt:"))
        return std::make_unique<NetworkInput>(&pxs::av::omt::createReceiver, sender.mid(4));
#endif
    return createShareInput(sender, dimensions);
}
