// The Syphon output and input of the application, on this machine: a picture published by OutputManager is discovered
// and received, upright.
#include "LiveInput.h"
#include "OutputManager.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QTimer>
#include <QUuid>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    OffscreenRhi device;
    QRhi *rhi = device.rhi();
    if (!rhi) return 77;
    // Rows in memory, the bottom of the picture first: blue below red
    QImage picture(64, 32, QImage::Format_RGBA8888);
    for (int y = 0; y < picture.height(); ++y)
        for (int x = 0; x < picture.width(); ++x) picture.setPixelColor(x, y, y < 16 ? Qt::blue : Qt::red);
    std::unique_ptr<QRhiTexture> source(rhi->newTexture(QRhiTexture::RGBA8, picture.size()));
    if (!source->create()) return 1;

    const QString name = "ISFLab test " + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    OutputManager outputs;
    OutputSettings settings;
    settings.name = name;
    outputs.setSettings(settings);
    outputs.setEnabled(OutputKind::Syphon, true);

    std::unique_ptr<LiveInput> receiver;
    bool uploaded = false;
    QElapsedTimer clock;
    clock.start();
    QTimer timer;
    const auto finish = [&](int code) {
        timer.stop();
        receiver.reset();
        outputs.release();
        app.exit(code);
    };
    QObject::connect(&timer, &QTimer::timeout, &app, [&] {
        if (clock.elapsed() > 8000) {
            qWarning("FAIL: server created: %d; discovered: %d",
                     outputs.state(OutputKind::Syphon).level == OutputManager::State::Ok, bool(receiver));
            finish(1);
            return;
        }
        QRhiCommandBuffer *cb = nullptr;
        if (rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess) return;
        if (!uploaded) {
            auto *updates = rhi->nextResourceUpdateBatch();
            updates->uploadTexture(source.get(), picture);
            cb->resourceUpdate(updates);
            uploaded = true;
        }
        outputs.publish(rhi, cb, source.get());
        rhi->endOffscreenFrame();
        if (!receiver) {
            for (const auto &sender : createLiveInput({})->senders())
                if (sender.label.contains(name)) {
                    receiver = createLiveInput(sender.id);
                    break;
                }
        }
        if (!receiver) return;
        const auto image = receiver->frame();
        if (image.isNull()) return;
        const auto top = image.pixelColor(10, 4), bottom = image.pixelColor(10, 28);
        const bool passed = image.size() == QSize(64, 32) && top.red() > 250 && top.blue() < 5 &&
                            bottom.blue() > 250 && bottom.red() < 5;
        qInfo("%s: size %dx%d; top %s, bottom %s", passed ? "PASS" : "FAIL", image.width(), image.height(),
              qPrintable(top.name()), qPrintable(bottom.name()));
        finish(passed ? 0 : 1);
    });
    timer.start(33);
    return app.exec();
}
