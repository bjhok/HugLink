#pragma once
#include "action.h"

namespace hug {
using Actions=QList<Action>;
Actions parseScreenActions(const QByteArray &content,QSize size,QSize imageSize = {});
bool validScreenActions(const Actions &actions,QSize size);
QString screenPreview(const Action &action);
}
