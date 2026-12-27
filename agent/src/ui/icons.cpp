#include "ui/icons.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QStyleHints>

namespace {
/// An ear made of two strokes, on a 100×100 canvas.
void drawEar(QPainter &painter, const QColor &color)
{
    QPainterPath outer(QPointF(27, 42));
    outer.cubicTo(27, 24, 39, 13, 54, 13);
    outer.cubicTo(70, 13, 80, 25, 80, 40);
    outer.cubicTo(80, 58, 63, 61, 61, 75);
    outer.cubicTo(59, 86, 51, 89, 44, 87);
    outer.cubicTo(38, 85, 35, 81, 34, 76);
    QPainterPath inner(QPointF(42, 42));
    inner.cubicTo(42, 33, 47, 28, 54, 28);
    inner.cubicTo(61, 28, 65, 34, 65, 40);
    inner.cubicTo(65, 49, 55, 50, 52, 58);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(outer);
    painter.drawPath(inner);
}
}

QIcon trayIcon(bool active)
{
#ifdef Q_OS_MACOS
    const QColor color = Qt::black;  // macOS recolours mask icons itself.
#else
    const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    const QColor color = dark ? Qt::white : QColor(40, 34, 60);
#endif
    QIcon icon;
    for (int size : {16, 18, 22, 24, 32, 36, 44, 48, 64}) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.scale(size / 100.0, size / 100.0);
        painter.setOpacity(active ? 1.0 : 0.4);
        drawEar(painter, color);
        painter.end();
        icon.addPixmap(pixmap);
    }
#ifdef Q_OS_MACOS
    icon.setIsMask(true);
#endif
    return icon;
}

QPixmap appIcon(int size)
{
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(size / 100.0, size / 100.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x3e, 0x02, 0xc7));
    painter.drawRoundedRect(QRectF(8, 8, 84, 84), 19, 19);
    painter.translate(18, 18);
    painter.scale(0.64, 0.64);
    drawEar(painter, Qt::white);
    return pixmap;
}
