#pragma once
#include <QImage>
#include <QPainter>

namespace hug {
// Preview and compare exactly the same region, including near image edges.
struct Patch {
    QRect bounds;
    QPoint center;
    QImage pixels;
    static Patch around(const QImage &source, QPoint point) {
        auto rect = QRect(point - QPoint(100, 50), QSize(201, 101)).intersected(source.rect());
        return {rect, point - rect.topLeft(), source.copy(rect)};
    }
    bool matches(const QImage &fresh) const {
        return !pixels.isNull() && fresh.rect().contains(bounds) && pixels == fresh.copy(bounds);
    }
    QImage marked() const {
        QImage image = pixels;
        QPainter p(&image);
        p.setPen(QPen(Qt::white, 4));
        p.drawEllipse(center, 9, 9);
        p.setPen(QPen(Qt::red, 2));
        p.drawEllipse(center, 9, 9);
        p.drawPoint(center);
        return image;
    }
};
}
