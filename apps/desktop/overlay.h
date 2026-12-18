#pragma once
#include "core/agent/desktop_agent.h"
#include <QRasterWindow>

// An input-transparent, non-activating primary-screen window. No desktop pixels are stored.
class ScreenOverlay final : public QRasterWindow {
public:
    explicit ScreenOverlay(QList<hug::ScreenMark> marks);
    static void draw(QPainter &p,QSize size,const QList<hug::ScreenMark> &marks);
private:
    void paintEvent(QPaintEvent *) override;
    QList<hug::ScreenMark> marks;
};
