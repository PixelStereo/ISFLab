#include "LiveInput.h"

namespace {
class NoLiveInput final : public LiveInput {
public:
    QString error() const override { return "This build does not include the native video-sharing SDK."; }
    QImage frame() override { return {}; }
};
}
std::unique_ptr<LiveInput> createShareInput(const QString &, QSize) {
    return std::make_unique<NoLiveInput>();
}
