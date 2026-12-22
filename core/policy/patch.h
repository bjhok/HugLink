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
    // BitBlt's unused high byte is not part of the displayed RGB. Keep the hit
    // area exact, but allow a small peripheral change (e.g. a blinking caret).
    bool matchesDisplay(const QImage &crop) const {
        if (pixels.isNull() || crop.size()!=pixels.size() || !pixels.rect().contains(center)) return false;
        if (crop==pixels) return true;
        if (pixels.format()!=QImage::Format_RGB32 || crop.format()!=pixels.format()) return false;
        const QRect target(center-QPoint(16,16),QSize(33,33));
        int allowance=crop.width()*crop.height()/100;
        for (int y=0; y<crop.height(); ++y) {
            const auto before=reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
            const auto after=reinterpret_cast<const QRgb *>(crop.constScanLine(y));
            for (int x=0; x<crop.width(); ++x) {
                if (((before[x]^after[x]) & 0xffffffu)==0) continue;
                if (target.contains(x,y) || --allowance<0) return false;
            }
        }
        return true;
    }
    // Only used for a stable hover on an independently identified control.
    // Compare against the original frame: a new glyph or popup with even one
    // large colour change must not pass merely because it stopped moving.
    bool mildHover(const QImage &crop) const {
        if (pixels.isNull() || pixels.format()!=QImage::Format_RGB32 || crop.format()!=pixels.format() ||
            crop.size()!=pixels.size() || !pixels.rect().contains(center)) return false;
        for (int y=0; y<crop.height(); ++y) {
            const auto before=reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
            const auto after=reinterpret_cast<const QRgb *>(crop.constScanLine(y));
            for (int x=0; x<crop.width(); ++x) {
                const auto a=before[x], b=after[x];
                if (qAbs(qRed(a)-qRed(b))>32 || qAbs(qGreen(a)-qGreen(b))>32 ||
                    qAbs(qBlue(a)-qBlue(b))>32) return false;
            }
        }
        return true;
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
