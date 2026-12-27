#include "platform/simulated_source.h"

#include <QBuffer>
#include <QImage>
#include <QPainter>

namespace {
QByteArray cover(const QColor &sky, const QColor &sun)
{
    QImage image(600, 600, QImage::Format_RGB32);
    QPainter painter(&image);
    QLinearGradient gradient(0, 0, 0, 600);
    gradient.setColorAt(0, sky.darker(180));
    gradient.setColorAt(1, sky.lighter(130));
    painter.fillRect(image.rect(), gradient);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(sun);
    painter.setPen(Qt::NoPen);
    painter.drawEllipse(QPoint(300, 340), 130, 130);
    painter.end();
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return png;
}
}

SimulatedSource::SimulatedSource(QObject *parent) : MediaSource(parent)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &SimulatedSource::next);
}

void SimulatedSource::start() { next(); }

void SimulatedSource::next()
{
    Media media;
    media.session = "simulator";
    media.appId = "earshot.simulator";
    media.appName = "Simulator";
    media.playing = true;
    media.positionMs = 0;
    int seconds = 40;
    switch (m_step++ % 5) {
    case 0:
        media.title = "Paper Lanterns";
        media.artist = "The Night Ferry";
        media.album = "Harbour Lights";
        media.artwork = cover(QColor(190, 80, 90), QColor(255, 214, 120));
        break;
    case 1:  // Skipped: too short to be announced.
        media.title = "Skipped Song";
        media.artist = "Nobody";
        media.durationMs = 200'000;
        seconds = 3;
        break;
    case 2:  // An ad, which must never appear.
        media.title = "Advertisement";
        media.isAd = true;
        seconds = 4;
        break;
    case 3:
        media.title = "Slow Tide";
        media.artist = "Marigold Avenue";
        media.album = "Low Water";
        media.artwork = cover(QColor(60, 150, 170), QColor(240, 232, 214));
        break;
    case 4:  // The same song, paused.
        media.title = "Slow Tide";
        media.artist = "Marigold Avenue";
        media.album = "Low Water";
        media.playing = false;
        media.positionMs = 40'000;
        seconds = 10;
        break;
    }
    if (media.durationMs == 0) media.durationMs = seconds * 1000;
    emit updated(media);
    m_timer.start(seconds * 1000);
}
