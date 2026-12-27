#pragma once

#include "core/source.h"

#include <QThread>

class SmtcWorker;

/// Watches every session of the System Media Transport Controls.
class WinSource : public MediaSource {
    Q_OBJECT
public:
    explicit WinSource(QObject *parent = nullptr);
    ~WinSource() override;
    void start() override;
    QString method() const override;

    /// Turns an AppUserModelID or program name into something readable.
    static QString appName(const QString &appId);

private:
    QThread m_thread;
    SmtcWorker *m_worker;
    bool m_failed = false;
};
