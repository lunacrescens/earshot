#pragma once

#include "media.h"

#include <QObject>
#include <memory>
#include <vector>

/// One way of finding out what is playing. Implementations deliver every
/// signal on the thread that created them.
class MediaSource : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void start() = 0;
    /// Shown in Settings, for example "MPRIS".
    virtual QString method() const = 0;

signals:
    void updated(const Media &media);
    void removed(const QString &session);
    void methodChanged();
    void warning(const QString &text);
};

/// Implemented once per operating system.
std::unique_ptr<MediaSource> createPlatformSource();
