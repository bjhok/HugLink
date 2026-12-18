#include "screen_actions.h"
#include <QRect>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>

namespace hug {
namespace { constexpr int maxActions=8; }
bool validScreenActions(const Actions &actions,QSize size) {
    if (size.isEmpty() || actions.isEmpty() || actions.size()>maxActions) return false;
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
Actions parseScreenActions(const QByteArray &content,QSize size,QSize imageSize) {
    if (content.size()>32768) return {};
    const auto obj=QJsonDocument::fromJson(content).object();
    const auto list=obj.contains("actions") ? obj.value("actions").toArray() : QJsonArray{obj};
    const bool pixels=obj.value("space").toString()=="pixels";
    if ((obj.contains("actions") && obj.size()!=(pixels?2:1)) || list.isEmpty() || list.size()>maxActions) return {};
    const QSize inputSize = pixels && !imageSize.isEmpty() ? imageSize : size;
    const auto mapPoint = [&](QPoint point) {
        if (!pixels || inputSize == size || inputSize.width() <= 1 || inputSize.height() <= 1) return point;
        return QPoint(qRound(point.x() * (size.width()-1) / double(inputSize.width()-1)),
                      qRound(point.y() * (size.height()-1) / double(inputSize.height()-1)));
    };
    Actions result;
    for (const auto &step:list) {
        const auto a=parseAction(QJsonDocument(step.toObject()).toJson(QJsonDocument::Compact),inputSize,pixels);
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
QString screenPreview(const Action &action) {
    if (action.kind==Kind::Click) return QStringLiteral("单击主屏 (%1, %2)").arg(action.point.x()).arg(action.point.y());
    return action.preview();
}
}
