#include "OutputManager.h"
#include <algorithm>
#include <cstring>

QString outputKindName(OutputKind kind) {
    switch (kind) {
    case OutputKind::Syphon: return QStringLiteral("Syphon");
    case OutputKind::Spout: return QStringLiteral("Spout");
    case OutputKind::V4l2: return QStringLiteral("Virtual webcam (v4l2loopback)");
    case OutputKind::Omt: return QStringLiteral("OMT");
    case OutputKind::Ndi: return QStringLiteral("NDI®");
    }
    return {};
}

bool outputIsGpu(OutputKind kind) { return kind == OutputKind::Syphon || kind == OutputKind::Spout; }

bool outputCompiled(OutputKind kind) {
    switch (kind) {
    case OutputKind::Syphon:
#ifdef ISFLAB_OUTPUT_SYPHON
        return true;
#else
        return false;
#endif
    case OutputKind::Spout:
#ifdef ISFLAB_OUTPUT_SPOUT
        return true;
#else
        return false;
#endif
    case OutputKind::V4l2:
#ifdef ISFLAB_OUTPUT_V4L2
        return true;
#else
        return false;
#endif
    case OutputKind::Omt:
#ifdef ISFLAB_OUTPUT_OMT
        return true;
#else
        return false;
#endif
    case OutputKind::Ndi:
#ifdef ISFLAB_OUTPUT_NDI
        return true;
#else
        return false;
#endif
    }
    return false;
}

namespace {
class TapOutput final : public CpuOutput {
public:
    explicit TapOutput(std::function<void(const CpuFrame &)> receive) : receive(std::move(receive)) {}
    bool start(const OutputSettings &, QSize, QString *) override { return true; }
    void send(const CpuFrame &frame) override { receive(frame); }
private:
    std::function<void(const CpuFrame &)> receive;
};
}
std::unique_ptr<CpuOutput> createTapOutput(std::function<void(const CpuFrame &)> receive) {
    return std::make_unique<TapOutput>(std::move(receive));
}

OutputManager::OutputManager() {
    qRegisterMetaType<OutputManager::State>();
    clock.start();
}

OutputManager::~OutputManager() = default; // release() has already run, the QRhi still there

void OutputManager::setSettings(const OutputSettings &settings) { current = settings; }

void OutputManager::setState(OutputKind kind, State::Level level, const QString &text, int receivers) {
    const State state{level, text, receivers};
    if (states[int(kind)] == state) return;
    states[int(kind)] = state;
    emit stateChanged(kind, state);
}

void OutputManager::setEnabled(OutputKind kind, bool enabled) {
    if (wanted[int(kind)] == enabled) return;
    if (enabled && !outputCompiled(kind)) {
        setState(kind, State::Error, QStringLiteral("Not available in this build."));
        return;
    }
    wanted[int(kind)] = enabled;
    failed[int(kind)] = false;
    anyWanted = testWanted || std::any_of(wanted.begin(), wanted.end(), [](bool on) { return on; });
    if (enabled) {
        // The output starts at the next publish(), when the picture's size is known
        setState(kind, State::Ok, QStringLiteral("Starting…"));
        return;
    }
    if (outputIsGpu(kind)) {
        gpu[int(kind)].reset();
        shared[int(kind)].reset();
    }
    else {
        stopCpu();                // the thread runs the outputs: stop it, then start the ones that remain
        cpu[int(kind)].reset();
        cpuSize = {};             // startCpu() at the next picture
    }
    if (!anyWanted) releaseBuffers();
    setState(kind, State::Off, {});
}

void OutputManager::setTestOutput(std::shared_ptr<CpuOutput> output) {
    stopCpu();
    testOutput = std::move(output);
    testWanted = bool(testOutput);
    testStarted = false;
    cpuSize = {};
    anyWanted = testWanted || std::any_of(wanted.begin(), wanted.end(), [](bool on) { return on; });
    if (!anyWanted) releaseBuffers();
}

void OutputManager::stopCpu() {
    if (thread) dropped += thread->dropped();
    thread.reset(); // joins: the outputs are no longer used by their thread
}

void OutputManager::startCpu(const QSize &size) {
    stopCpu();
    cpuSize = size;
    std::vector<std::shared_ptr<CpuOutput>> running;
    for (OutputKind kind : CpuOutputKinds) {
        const int i = int(kind);
        if (!wanted[i] || failed[i]) continue;
        // A running output that can change its size keeps running
        if (!cpu[i] || cpu[i]->fixedSize()) {
            cpu[i] = kind == OutputKind::V4l2 ? createV4l2Output()
                   : kind == OutputKind::Omt ? createOmtOutput() : createNdiOutput();
            QString error;
            if (!cpu[i] || !cpu[i]->start(current, size, &error)) {
                cpu[i].reset();
                failed[i] = true;
                setState(kind, State::Error, error.isEmpty() ? QStringLiteral("Could not start.") : error);
                continue;
            }
            setState(kind, State::Ok, cpu[i]->description().isEmpty() ? current.name : cpu[i]->description(),
                     cpu[i]->receivers());
        }
        running.push_back(cpu[i]);
    }
    if (testOutput) {
        if (!testStarted) {
            QString error;
            testStarted = testOutput->start(current, size, &error);
        }
        if (testStarted) running.push_back(testOutput);
    }
    if (!running.empty()) thread = std::make_unique<CpuSendThread>(std::move(running));
}

void OutputManager::releaseBuffers() {
    // A read-back in flight writes its result later: wait for it before the results are reused or destroyed
    if (rhi && std::any_of(readbacks.begin(), readbacks.end(), [](const Readback &r) { return r.busy; }))
        rhi->finish();
    for (auto &readback : readbacks) readback.result.data.clear();
}

void OutputManager::release() {
    stopCpu();
    releaseBuffers();
    for (auto &output : gpu) output.reset();
    for (auto &copy : shared) copy.reset();
    for (auto &output : cpu) output.reset();
    testStarted = false;
    cpuSize = {};
    rhi = nullptr;
    for (int i = 0; i < OutputKindCount; ++i) failed[i] = false;
}

void OutputManager::refreshState(OutputKind kind, const QString &text) {
    const int receivers = outputIsGpu(kind) ? (gpu[int(kind)] ? gpu[int(kind)]->receivers() : -1)
                                            : (cpu[int(kind)] ? cpu[int(kind)]->receivers() : -1);
    setState(kind, State::Ok, text, receivers);
}

void OutputManager::publishShared(OutputKind kind, QRhiCommandBuffer *cb, QRhiTexture *picture) {
    const int i = int(kind);
    if (!shared[i]) shared[i] = std::make_unique<Shared>();
    auto &copy = *shared[i];
    if (copy.target.size() != picture->pixelSize() &&
        !copy.target.create(rhi, QRhiTexture::BGRA8, picture->pixelSize()))
        return;
    auto *updates = rhi->nextResourceUpdateBatch();
    // The picture's first row is its bottom, as Syphon expects; Spout expects the top
    if (!copy.blit.prepare(rhi, copy.target.target.get(), picture, kind == OutputKind::Spout, updates)) {
        updates->release();
        return;
    }
    const QSize size = picture->pixelSize();
    cb->beginPass(copy.target.target.get(), Qt::black, {1.0f, 0}, updates);
    copy.blit.draw(cb, QRhiViewport(0, 0, size.width(), size.height()));
    cb->endPass();
    gpu[i]->publish(cb, copy.target.texture.get());
}

void OutputManager::publish(QRhi *device, QRhiCommandBuffer *cb, QRhiTexture *picture) {
    if (!anyWanted || !picture) return;
    rhi = device;
    const QSize size = picture->pixelSize();
    ++counter;
    for (OutputKind kind : {OutputKind::Syphon, OutputKind::Spout}) {
        const int i = int(kind);
        if (!wanted[i] || failed[i]) continue;
        if (!gpu[i]) {
            gpu[i] = kind == OutputKind::Syphon ? createSyphonOutput() : createSpoutOutput();
            QString error;
            if (!gpu[i] || !gpu[i]->start(current, rhi, &error)) {
                gpu[i].reset();
                failed[i] = true;
                setState(kind, State::Error, error.isEmpty() ? QStringLiteral("Could not start.") : error);
                continue;
            }
            setState(kind, State::Ok, current.name);
        }
        publishShared(kind, cb, picture);
        if (counter % 30 == 1) refreshState(kind, current.name);
    }
    bool wantsCpu = testWanted;
    for (OutputKind kind : CpuOutputKinds) wantsCpu |= wanted[int(kind)] && !failed[int(kind)];
    if (!wantsCpu) return;
    if (cpuSize != size) startCpu(size);
    if (!thread) return;
    readBack(cb, picture);
    if (counter % 30 == 1)
        for (OutputKind kind : CpuOutputKinds)
            if (cpu[int(kind)]) refreshState(kind, states[int(kind)].text);
}

void OutputManager::readBack(QRhiCommandBuffer *cb, QRhiTexture *picture) {
    const auto free = std::find_if(readbacks.begin(), readbacks.end(), [](const Readback &r) { return !r.busy; });
    if (free == readbacks.end()) {
        ++dropped;
        return;
    }
    Readback *readback = &*free;
    readback->busy = true;
    readback->timestamp100ns = clock.nsecsElapsed() / 100;
    readback->result.completed = [this, readback] {
        readback->busy = false;
        const QSize size = readback->result.pixelSize;
        if (!thread || size != cpuSize) return; // stopped, or read before the picture changed its size
        if (CpuFrame *frame = thread->acquire()) {
            frame->rgba.assign(readback->result.data.cbegin(), readback->result.data.cend());
            frame->width = size.width();
            frame->height = size.height();
            frame->timestamp100ns = readback->timestamp100ns;
            thread->submit(frame);
        }
    };
    auto *updates = rhi->nextResourceUpdateBatch();
    updates->readBackTexture({picture}, &readback->result);
    cb->resourceUpdate(updates);
}
