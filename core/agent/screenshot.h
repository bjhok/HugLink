#pragma once
#include "core/policy/action.h"
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>

namespace hug {
// Coordinates always refer to the exact image encoded for this decision.
// The full-size source stays local for hit tests and last-moment checks.
struct Screenshot {
    int serial=0;
    QSize source;
    QRect bounds;
    QSize image;
    bool detail=false;

    static Screenshot view(int number,QSize size,int limit,std::optional<QPoint> center={}) {
        const QRect whole(QPoint{},size);
        if (number<=0 || whole.isEmpty() || limit<=0) return {};
        if (!center || !whole.contains(*center)) {
            const QSize scaled=qMax(size.width(),size.height())>limit ?
                size.scaled(limit,limit,Qt::KeepAspectRatio) : size;
            return {number,size,whole,scaled,false};
        }
        const auto span=size.boundedTo({640,400});
        const int x=qBound(0,center->x()-span.width()/2,size.width()-span.width());
        const int y=qBound(0,center->y()-span.height()/2,size.height()-span.height());
        return {number,size,QRect({x,y},span),span*2,true};
    }
    QImage render(const QImage &full) const {
        if (full.size()!=source || image.isEmpty()) return {};
        auto pixels=detail ? full.copy(bounds) : full;
        return pixels.size()==image ? pixels : pixels.scaled(image,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    }
    QString id() const { return "s"+QString::number(serial); }
    QString description() const {
        auto info=QStringLiteral(" Screenshot %1, JPEG %2x%3. ")
            .arg(id()).arg(image.width()).arg(image.height());
        if (detail) return info+QStringLiteral("This is a magnified detail. Use screenshotId=\"%1\" and LOCAL JPEG pixels only (x 0..%2, y 0..%3). Never use full-screen coordinates here. Use wait to return to full view. ")
            .arg(id()).arg(image.width()-1).arg(image.height()-1);
        return info+QStringLiteral("Prefer current control IDs. Otherwise omit screenshotId and use normalized 0..1000 independently on each axis, center (500,500). Never mix JPEG and physical coordinates. Only for exact JPEG pixels supply screenshotId=\"%1\" with x 0..%2, y 0..%3. For small targets request inspect alone with normalized x,y. Execute only ONE action and verify the next image. ")
            .arg(id()).arg(image.width()-1).arg(image.height()-1);
    }
    QPoint localToSource(QPoint point) const {
        return bounds.topLeft()+QPoint(
            qRound(double(point.x())*(bounds.width()-1)/qMax(1,image.width()-1)),
            qRound(double(point.y())*(bounds.height()-1)/qMax(1,image.height()-1)));
    }
    // inspect maps to a full-screen point that starts the next magnified view.
    // It works in both the full view and a magnified view: with screenshotId
    // the coordinates are pixels of the current JPEG, without it they are
    // normalized (0..1000) within the current view.
    std::optional<QPoint> inspection(QJsonObject step) const {
        if (serial<=0 || image.isEmpty() || source.isEmpty() || step.value("action")!="inspect") return {};
        const bool local=step.contains("screenshotId");
        if (local && step.value("screenshotId").toString()!=id()) return {};
        if (step.size()!=(local?4:3)) return {};
        if (local) step.remove("screenshotId");
        step["action"]="move";
        if (local) {
            auto a=parseAction(QJsonDocument(step).toJson(QJsonDocument::Compact),image,true);
            if (!a || !a->pointer()) return {};
            return localToSource(a->point);
        }
        const QSize reference=detail ? bounds.size() : source;
        auto a=parseAction(QJsonDocument(step).toJson(QJsonDocument::Compact),reference,false);
        if (!a || !a->pointer()) return {};
        return detail ? bounds.topLeft()+a->point : a->point;
    }
    std::optional<Action> pixelAction(QJsonObject step) const {
        if (serial<=0 || image.isEmpty() || step.take("screenshotId").toString()!=id()) return {};
        auto a=parseAction(QJsonDocument(step).toJson(QJsonDocument::Compact),image,true);
        if (!a || !a->pointer()) return {};
        auto map=[&](QPoint p) { return localToSource(p); };
        a->point=map(a->point);
        if (a->kind==Kind::Drag) {
            a->end=map(a->end);
            if (a->end==a->point) return {};
        }
        return a;
    }
};
}
