#pragma once
#include <QByteArray>
#include <QList>
#include <QJsonArray>
#include <QString>
#include <optional>

namespace hug {
// A plan contains data, never executable commands, arbitrary URLs or filesystem paths.
enum class OfficeTool { Notepad, Calculator, Paint, Documents, Text, Table, Word, Excel, OpenWord, OpenExcel, Wps, Browser, Chrome, Edge, Firefox, Code, OpenApplication, Web, Unsupported };
struct OfficeStep {
    OfficeTool tool;
    QString title;
    QByteArray bytes;
    QJsonArray rows;
    QString extension() const;
};
using OfficePlan = QList<OfficeStep>;
struct RequestedApp {
    OfficeTool tool;
    QString name; // Original user spelling, never a model-supplied alternative.
};
std::optional<RequestedApp> authorizedApp(const QString &name, const QString &request);
std::optional<OfficePlan> parseOfficePlan(const QByteArray &json, const QString &intent = {});
std::optional<OfficePlan> parseWindowExport(const QByteArray &json);
QString saveNewDocument(const QString &directory, const OfficeStep &step);
QString officeRules();
}
