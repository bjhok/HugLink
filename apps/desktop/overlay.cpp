// Qt port of Opensky overlay.js: use the primary display's logical geometry at paint time.
#include "overlay.h"
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>

ScreenOverlay::ScreenOverlay(QList<hug::ScreenMark> items) : marks(std::move(items)) {
    setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
             Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    auto fmt=format();
    fmt.setAlphaBufferSize(8);
    setFormat(fmt);
    auto display=QGuiApplication::primaryScreen();
    setScreen(display);
    setGeometry(display->geometry());
}
void ScreenOverlay::paintEvent(QPaintEvent *) {
    QPainter p(this);
    draw(p,size(),marks);
}
void ScreenOverlay::draw(QPainter &p,QSize size,const QList<hug::ScreenMark> &marks) {
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(QRect({},size),Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor blue(28,100,242);
    QFont font=p.font();
    font.setPixelSize(15);
    font.setBold(true);
    p.setFont(font);
    for (const auto &mark:marks) {
        const auto &r=mark.bounds;
        const QRectF area(r.x()*size.width()/1000.,r.y()*size.height()/1000.,
                          r.width()*size.width()/1000.,r.height()*size.height()/1000.);
        p.setBrush(Qt::NoBrush);
        for (int width:{7,4}) {
            p.setPen(QPen(width==7 ? QColor(255,255,255,205) : blue,width));
            if (mark.kind=="line") p.drawLine(area.topLeft(),area.bottomRight());
            else if (mark.kind=="box") p.drawRoundedRect(area,6,6);
            else p.drawEllipse(area.topLeft(),6,6);
        }
        if (mark.label.isEmpty()) continue;
        const auto text=p.fontMetrics().elidedText("H · "+mark.label,Qt::ElideRight,qMin(340,size.width()-36));
        const int w=p.fontMetrics().horizontalAdvance(text)+22;
        const int x=qBound(6,qRound(area.x()),qMax(6,size.width()-w-6));
        const int y=qBound(6,qRound(area.y())+(area.y()<44?12:-39),qMax(6,size.height()-36));
        p.setBrush(blue);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRect(x,y,w,30),8,8);
        p.setPen(Qt::white);
        p.drawText(QRect(x,y,w,30),Qt::AlignCenter,text);
    }
}
