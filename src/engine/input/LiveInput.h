#pragma once
#include <QImage>
#include <QList>
#include <QSize>
#include <QString>
#include <memory>

struct LiveSender { QString id, label; };
class LiveInput {
public:
    virtual ~LiveInput() = default;
    virtual QList<LiveSender> senders() { return {}; }
    virtual QString error() const { return {}; }
    // The newest picture, top row first; null when there is no new one.
    virtual QImage frame() = 0;
};

std::unique_ptr<LiveInput> createLiveInput(const QString &sender, QSize dimensions = {});
// The platform's own sharing alone (Syphon, Spout, shared memory), for createLiveInput.
std::unique_ptr<LiveInput> createShareInput(const QString &sender, QSize dimensions);
