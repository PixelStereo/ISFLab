#include "ShaderChecker.h"
#include "ShaderEngine.h"

namespace {
const QSize checkSize(64, 36);
}

ShaderChecker::ShaderChecker() = default;

ShaderChecker::~ShaderChecker() {
    if (engine) engine->release(); // before its device
}

QString ShaderChecker::initialize() {
    device = std::make_unique<OffscreenRhi>();
    if (!device->rhi()) return "Cannot use the graphics system to check shaders.";
    engine = std::make_unique<ShaderEngine>();
    QObject::connect(engine.get(), &ShaderEngine::status, [this](const QString &message, bool ok) {
        lastStatus = message;
        compiled = ok;
    });
    engine->initialize(device->rhi());
    engine->setPlaying(false);
    return {};
}

QString ShaderChecker::check(const QByteArray &source, const QJsonObject &header, const QString &path) {
    lastStatus.clear();
    compiled = false;
    engine->load(source, header, path);
    engine->renderImage(checkSize);
    if (compiled) return {};
    return lastStatus.isEmpty() ? QString("The preview did not compile.") : lastStatus;
}
