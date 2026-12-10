// OMT output with the real libomt (skipped, exit code 77, when the library or its discovery service is missing):
// a picture sent by the output is received by an OMT receiver of the same process, upright. With --bench, also prints
// the time the conversion and the VMX encoding take per picture at 720p and 1080p.
#include "OutputManager.h"
#include <pxs/av/omt.h>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QUuid>
#include <ctime>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <iostream>

namespace {
double processCpuSeconds() { // all threads
#ifdef Q_OS_WIN
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    const auto seconds = [](FILETIME t) { return double((uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e7; };
    return seconds(kernel) + seconds(user);
#else
    timespec time{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time);
    return double(time.tv_sec) + double(time.tv_nsec) / 1e9;
#endif
}

CpuFrame picture(int width, int height, int phase) {
    CpuFrame frame;
    frame.width = width;
    frame.height = height;
    frame.rgba.resize(size_t(width) * height * 4);
    for (int y = 0; y < height; ++y) // red on the top half, blue at the bottom (the bottom row first), plus a moving texture
        for (int x = 0; x < width; ++x) {
            uint8_t *pixel = frame.rgba.data() + (size_t(y) * width + x) * 4;
            const uint8_t noise = uint8_t(((x * 7 + y * 13 + phase * 31) ^ (x * y)) & 0x3f);
            const bool top = y >= height / 2;
            pixel[0] = top ? uint8_t(192 + noise) : noise;
            pixel[1] = noise / 2;
            pixel[2] = top ? noise : uint8_t(192 + noise);
            pixel[3] = 255;
        }
    return frame;
}
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const bool bench = app.arguments().contains("--bench");
    OutputSettings settings;
    settings.name = "ISFLab test " + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8); // libomt cuts long names
    auto output = createOmtOutput();
    QString error;
    if (!output || !output->start(settings, QSize(640, 360), &error)) {
        std::cerr << "OMT unavailable: " << qPrintable(error) << "\n";
        return 77;
    }
    if (bench) {
        for (const QSize size : {QSize(1280, 720), QSize(1920, 1080)}) {
            std::vector<CpuFrame> frames;
            for (int i = 0; i < 8; ++i) frames.push_back(picture(size.width(), size.height(), i));
            for (int i = 0; i < 10; ++i) output->send(frames[size_t(i) % 8]); // warm-up
            QThread::msleep(500);
            const double cpuBefore = processCpuSeconds();
            QElapsedTimer clock;
            clock.start();
            const int count = 120;
            for (int i = 0; i < count; ++i) output->send(frames[size_t(i) % 8]);
            const double wall = clock.nsecsElapsed() / 1e6 / count;
            QThread::msleep(1000); // libomt may encode in threads of its own: let them finish
            std::cout << size.width() << "x" << size.height() << ": " << wall << " ms per picture in send() (conversion + libomt), "
                      << (processCpuSeconds() - cpuBefore) * 1000 / count << " ms of CPU time per picture in all threads\n";
        }
        return 0;
    }
    // The receiving side
    auto finder = pxs::av::omt::createFinder();
    if (!finder) return 77;
    CpuFrame sent = picture(640, 360, 0);
    std::unique_ptr<pxs::av::VideoReceiver> receiver;
    QElapsedTimer wait;
    wait.start();
    while (wait.elapsed() < 10000) {
        output->send(sent);
        if (!receiver) {
            for (const pxs::av::Source &source : finder->sources())
                if (QString::fromStdString(source.id).contains(settings.name)) {
                    receiver = pxs::av::omt::createReceiver(source.id);
                    break;
                }
        } else if (const pxs::av::VideoFrame *frame = receiver->capture(200)) {
            if (frame->width != 640 || frame->height != 360) { std::cerr << "wrong size\n"; return 1; }
            const auto *pixels = frame->data;
            const auto *top = pixels + size_t(frame->stride) * 4 + 4 * 10,
                       *bottom = pixels + size_t(frame->stride) * (frame->height - 5) + 4 * 10;
            // BGRA, top row first: red above blue (the codec may be lossy)
            if ((frame->format != pxs::av::PixelFormat::Bgra && frame->format != pxs::av::PixelFormat::Bgrx)
                || top[2] < 150 || top[0] > 100 || bottom[0] < 150 || bottom[2] > 100) {
                std::cerr << "the received picture is not upright\n";
                return 1;
            }
            std::cout << "received " << frame->width << "x" << frame->height << "\n";
            return 0;
        }
        QThread::msleep(30);
    }
    std::cerr << "no OMT picture received\n";
    return 1;
}
