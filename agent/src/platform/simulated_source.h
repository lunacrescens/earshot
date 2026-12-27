#pragma once

#include "core/source.h"

#include <QTimer>

/// Plays made-up songs, for trying things out without a player.
class SimulatedSource : public MediaSource {
    Q_OBJECT
public:
    explicit SimulatedSource(QObject *parent = nullptr);
    void start() override;
    QString method() const override { return "Simulated songs"; }

private:
    void next();
    QTimer m_timer;
    int m_step = 0;
};
