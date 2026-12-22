#include "screen_actions.h"
#include <QRect>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>

namespace hug {
bool validScreenActions(const Actions &actions,QSize size) {
    if (size.isEmpty() || actions.isEmpty() || actions.size()>12) return false;
    const QRect bounds(QPoint{},size);
    for (const auto &a:actions) {
        if (a.pointer()) {
            if (!bounds.contains(a.point)) return false;
            if (a.kind==Kind::Drag && (!bounds.contains(a.end) || a.point==a.end)) return false;
            if (a.kind==Kind::Scroll && (!a.amount || a.amount < -10 || a.amount>10)) return false;
        } else if (a.kind==Kind::Press) {
            if (normalizeChord(a.text).isEmpty()) return false;
        } else if (a.kind!=Kind::Type || !validInputText(a.text)) return false;
    }
    return true;
}
std::optional<Action> parseScreenStep(QJsonObject step,QSize size,bool pixels,const QList<Node> &listed,const Screenshot &shot) {
    // IDs refer to the current observation in both the full and magnified view;
    // their stored bounds are physical screen pixels, so no coordinate mode is
    // needed when clicking a listed control by id.
    if (step.contains("id")) {
        const int ref=step.value("id").toInt();
        if (pixels || ref<=0 || step.size()!=2) return {};
        for (const auto &n:listed) {
            if (n.reference!=ref || !n.clickable() || !QRect(QPoint{},size).contains(n.bounds)) continue;
            if (n.option() ? (step.value("action")!="choose" || n.checked!=false) : step.value("action")!="click") return {};
            Action a{Kind::Click,n.bounds.center()};
            a.targetLabel=n.name.simplified();
            a.reference=ref;
            return a;
        }
        return {};
    }
    if (step.contains("screenshotId") || shot.detail) {
        if (pixels || shot.source!=size) return {};
        return shot.pixelAction(step);
    }
    const auto target=step.take("target");
    auto action=parseAction(QJsonDocument(step).toJson(QJsonDocument::Compact),size,pixels);
    if (action && action->pointer()) action->normalizedPoint=!pixels;
    if (!action || target.isUndefined()) return action;
    const auto label=target.toString();
    if (!action->clicks() || label.size()>96 || !validInputText(label) || label.simplified().isEmpty()) return {};
    action->targetLabel=label.simplified();
    return action;
}
Actions parseScreenActions(const QByteArray &content,QSize size,QSize imageSize,const QList<Node> &listed,const Screenshot &shot) {
    if (content.size()>32768) return {};
    const auto obj=QJsonDocument::fromJson(content).object();
    const auto list=obj.contains("actions") ? obj.value("actions").toArray() : QJsonArray{obj};
    // pixels means physical desktop pixels, even when the JPEG was downscaled.
    // Only an explicitly image-relative coordinate should be scaled back up.
    const bool imagePixels=obj.value("space")=="image_pixels";
    const bool pixels=imagePixels || obj.value("space")=="pixels";
    if ((obj.contains("actions") && obj.size()!=(pixels?2:1)) || list.isEmpty() ||
        (imagePixels && imageSize.isEmpty())) return {};
    const QSize inputSize=imagePixels ? imageSize : size;
    const auto mapPoint = [&](QPoint point) {
        if (!imagePixels || inputSize==size) return point;
        return QPoint(qRound(double(point.x())*(size.width()-1)/qMax(1,inputSize.width()-1)),
                      qRound(double(point.y())*(size.height()-1)/qMax(1,inputSize.height()-1)));
    };
    Actions result;
    for (const auto &step:list) {
        const auto a=parseScreenStep(step.toObject(),inputSize,pixels,listed,shot);
        if (!a) return {};
        auto mapped=*a;
        if (mapped.pointer()) {
            mapped.point=mapPoint(mapped.point);
            if (mapped.kind==Kind::Drag) mapped.end=mapPoint(mapped.end);
        }
        result.append(mapped);
    }
    if (!validScreenActions(result,size)) return {};
    return result;
}
bool canChain(const Action &previous,const Action &next) {
    if (previous.kind==Kind::Move) return true;
    if (previous.kind==Kind::Click)
        return next.kind==Kind::Type || (next.kind==Kind::Press && next.text=="ctrl+a");
    return previous.kind==Kind::Press && previous.text=="ctrl+a" && next.kind==Kind::Type;
}
QString screenPreview(const Action &action) {
    if (action.reference) return QStringLiteral("单击「%1」(%2, %3)").arg(action.targetLabel.left(48)).arg(action.point.x()).arg(action.point.y());
    if (action.kind==Kind::Click) return QStringLiteral("单击主屏 (%1, %2)").arg(action.point.x()).arg(action.point.y());
    return action.preview();
}
}
