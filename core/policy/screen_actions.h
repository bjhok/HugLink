#pragma once
#include "action.h"
#include "core/agent/tree.h"
#include "core/agent/screenshot.h"
#include <QJsonObject>

namespace hug {
using Actions=QList<Action>;
bool containsClick(const QJsonArray &steps);
std::optional<Action> parseScreenStep(QJsonObject step,QSize size,bool pixels=false,const QList<Node> &listed={},const Screenshot &shot={});
Actions parseScreenActions(const QByteArray &content,QSize size,QSize imageSize = {},const QList<Node> &listed={},const Screenshot &shot={});
bool validScreenActions(const Actions &actions,QSize size);
// A new location or an intent-changing key must be planned against a new frame.
bool canChain(const Action &previous,const Action &next);
QString screenPreview(const Action &action);
}
