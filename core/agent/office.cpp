#include "office.h"
#include "core/logging.h"
#include "core/policy/web.h"
#include "core/documents/ooxml.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUuid>

namespace hug {
namespace {
std::optional<OfficeTool> app(const QString &name) {
    if (name == "word" || name == "微软文档") return OfficeTool::OpenWord;
    if (name == "excel" || name == "表格") return OfficeTool::OpenExcel;
    if (name == "wps" || name == "wps office") return OfficeTool::Wps;
    if (name == "edge" || name == "microsoft edge" || name == "微软浏览器") return OfficeTool::Edge;
    if (name == "chrome" || name == "google chrome" || name == "谷歌浏览器") return OfficeTool::Chrome;
    if (name == "firefox" || name == "火狐浏览器") return OfficeTool::Firefox;
    if (name == "browser" || name == "浏览器") return OfficeTool::Browser;
    if (name == "vscode" || name == "visual studio code" || name == "vs code") return OfficeTool::Code;
    if (name == "notepad" || name == QStringLiteral("记事本")) return OfficeTool::Notepad;
    if (name == "calculator" || name == QStringLiteral("计算器")) return OfficeTool::Calculator;
    if (name == "paint" || name == QStringLiteral("画图")) return OfficeTool::Paint;
    if (name == "documents" || name == QStringLiteral("文档文件夹")) return OfficeTool::Documents;
    return {};
}
QString safeTitle(QString name) {
    // Prefixing and fixing the extension also excludes device names and alternate data streams.
    name = name.left(48).replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N} _-]")), "_").trimmed();
    return name.isEmpty() ? QStringLiteral("文稿") : name;
}
bool validXmlText(const QString &text) {
    static const QRegularExpression invalid(QStringLiteral("[\\x00-\\x08\\x0B\\x0C\\x0E-\\x1F\\x{FFFE}\\x{FFFF}]"));
    return text.isValidUtf16() && !text.contains(invalid);
}
bool validRows(const QJsonArray &rows) {
    if (rows.isEmpty() || rows.size() > 300) return false;
    const auto count = rows.first().toArray().size();
    if (count < 1 || count > 40) return false;
    for (const auto &row : rows) {
        const auto cells = row.toArray();
        if (cells.size() != count) return false;
        for (const auto &cell : cells) {
            if (cell.isDouble()) continue;
            if (!cell.isString() || cell.toString().size() > 1024 || !validXmlText(cell.toString())) return false;
        }
    }
    return true;
}
QByteArray csv(const QJsonArray &rows) {
    QByteArray bytes("\xEF\xBB\xBF");
    const auto width = rows.first().toArray().size();
    for (const auto &row : rows) {
        auto cells = row.toArray();
        for (int i=0; i<width; ++i) {
            if (i) bytes += ',';
            if (cells[i].isDouble()) {
                bytes += QByteArray::number(cells[i].toDouble(), 'g', 15);
                continue;
            }
            auto value = cells[i].toString();
            const auto normalized = value.normalized(QString::NormalizationForm_KC).trimmed();
            if (!normalized.isEmpty() && QStringLiteral("=+-@").contains(normalized.front())) value.prepend('\'');
            value.replace('"', "\"\"");
            bytes += '"' + value.toUtf8() + '"';
        }
        bytes += "\r\n";
    }
    return bytes;
}
}

QString OfficeStep::extension() const {
    switch (tool) {
    case OfficeTool::Word: return ".docx";
    case OfficeTool::Excel: return ".xlsx";
    case OfficeTool::Text: return ".txt";
    case OfficeTool::Table: return ".csv";
    default: return {};
    }
}

QString officeRules() {
    return QStringLiteral(
        "仅在明确要求创建本地文件或单纯启动应用、打开网址时使用 {\"steps\":[...]}。"
        "只允许以下动作：1. 打开应用 {\"action\":\"open\",\"app\":\"应用名称\"}，名称必须与用户请求中明确指定的应用相同。"
        "2. 默认创建 Word 文稿 {\"action\":\"word\",\"title\":\"标题\",\"text\":\"多行正文\"}，正文不要重复标题或使用 Markdown。"
        "用户指定记事本或 TXT 时改用 action=text。创建文稿会自动保存并打开，不要先打开空记事本。"
        "3. 默认创建 Excel 表格 {\"action\":\"excel\",\"title\":\"标题\",\"rows\":[[\"列名\",\"金额\"],[\"示例\",12]]}，第一行为表头，"
        "每行等宽，最多300行40列，单元格为字符串或数值。编号保留前导零用字符串，金额用数字，禁止公式。用户指定 CSV 时改用 action=table。"
        "只用用户提供的事实，不编造实时信息。"
        "4. 仅允许打开用户明确提供的完整 http(s) 网址 {\"action\":\"web\",\"url\":\"原文网址\"}。禁止编造或修改网址。"
        "steps 不能用于键鼠输入或指定文件路径。");
}

std::optional<RequestedApp> authorizedApp(const QString &name, const QString &request) {
    // Accept typographic variants, not translations or arbitrary substrings.
    // Resolve back to the user's spelling before dispatching Windows Search.
    const auto normalize=[](const QString &text){ return text.normalized(QString::NormalizationForm_KC).trimmed(); };
    const auto candidate=normalize(name);
    static const QRegularExpression product(QStringLiteral(R"(\A[\p{L}\p{N}][\p{L}\p{N} +._-]*\z)"));
    if (candidate.size()>64 || !product.match(candidate).hasMatch()) return {};
    QStringList symbols;
    for (auto ch:candidate) if (!ch.isSpace()) symbols<<QRegularExpression::escape(QString(ch));
    const QRegularExpression reference("(?<![A-Za-z0-9_.-])"+symbols.join(" *")+"(?![A-Za-z0-9_.-])",
                                       QRegularExpression::CaseInsensitiveOption);
    const auto original=reference.match(normalize(request)).captured().simplified();
    if (original.isEmpty() || original.size()>64 || !product.match(original).hasMatch()) return {};
    const auto compact=original.toLower().remove(' ');
    static const QRegularExpression forbidden(QStringLiteral(
        R"((?:\.(?:exe|lnk|bat|cmd|ps1|vbs|com|msi)$|(?:^| )-(?:-|[A-Za-z])|^(?:cmd|powershell|pwsh|wt|terminal|windows terminal|命令提示符|终端)(?: |$)))"),QRegularExpression::CaseInsensitiveOption);
    if (forbidden.match(original).hasMatch() || forbidden.match(compact).hasMatch() || forbidden.match(candidate).hasMatch()) return {};
    auto known=app(original.toLower());
    if (!known) known=app(compact);
    return RequestedApp{known.value_or(OfficeTool::OpenApplication),original};
}

std::optional<OfficePlan> parseOfficePlan(const QByteArray &json, const QString &intent) {
    if (json.size() > 128*1024) return {};
    const auto root = QJsonDocument::fromJson(json).object();
    const auto steps = root.value("steps").toArray();
    if (root.size() != 1 || steps.isEmpty()) return {};
    OfficePlan plan;
    for (const auto &item : steps) {
        const auto obj = item.toObject();
        const auto action = obj.value("action").toString();
        if (steps.size() == 1 && obj.size() == 1 && action == "unsupported")
            return OfficePlan{{OfficeTool::Unsupported, {}, {}}};
        if (action == "web" && obj.size() == 2) {
            const auto literal = obj.value("url").toString();
            const auto url = website(literal);
            if (!url) return {};
            const QRegularExpression explicitUrl(QRegularExpression::escape(literal) + QStringLiteral("(?=$|[\\s，。；、])"));
            if (!explicitUrl.match(intent).hasMatch()) return {};
            plan.append({OfficeTool::Web, url->toString(QUrl::FullyEncoded), {}});
            continue;
        }
        if (action == "open" && obj.size() == 2) {
            const auto requested = obj.value(obj.contains("app") ? "app" : "text").toString().trimmed();
            const auto tool = authorizedApp(requested,intent);
            if (!tool) return {};
            plan.append(OfficeStep{tool->tool, tool->name, {}});
            continue;
        }
        if (obj.size() != 3 || !obj.value("title").isString()) return {};
        const auto title = obj.value("title").toString().trimmed();
        if (title.isEmpty() || title.size() > 120 || !validXmlText(title)) return {};
        if (action == "text" || action == "word") {
            const auto text = obj.value("text").toString();
            if (text.trimmed().isEmpty() || text.size() > 24000 || !validXmlText(text)) return {};
            plan.append({action == "word" ? OfficeTool::Word : OfficeTool::Text, title, text.toUtf8()});
        } else if (action == "table" || action == "excel") {
            const auto rows = obj.value("rows").toArray();
            if (!validRows(rows)) return {};
            if (action == "excel") plan.append({OfficeTool::Excel, title, {}, rows});
            else plan.append({OfficeTool::Table, title, csv(rows)});
        } else return {};
    }
    return plan;
}

std::optional<OfficePlan> parseWindowExport(const QByteArray &json) {
    auto plan = parseOfficePlan(json);
    if (!plan) return {};
    for (const auto &item : *plan)
        if (item.tool != OfficeTool::Word && item.tool != OfficeTool::Excel) return {};
    return plan;
}

QString saveNewDocument(const QString &directory, const OfficeStep &step) {
    if (step.extension().isEmpty() || !QDir::isAbsolutePath(directory)) {
        log("hug.office")->warn(QStringLiteral("保存文档失败: 扩展名或输出目录无效 (%1)").arg(directory));
        return {};
    }
    auto bytes = step.bytes;
    if (step.tool == OfficeTool::Word) bytes = ooxml::word(step.title, QString::fromUtf8(step.bytes));
    if (step.tool == OfficeTool::Excel) bytes = ooxml::excel(step.rows);
    if (bytes.isEmpty() || !QDir().mkpath(directory)) {
        log("hug.office")->warn(QStringLiteral("保存文档失败: 无法生成内容或创建目录 %1").arg(QDir::toNativeSeparators(directory)));
        return {};
    }
    const auto name = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-") + safeTitle(step.title)
        + "-" + QUuid::createUuid().toString(QUuid::Id128).left(8) + step.extension();
    QFile file(QDir(directory).filePath(name));
    if (!file.open(QIODevice::ReadWrite | QIODevice::NewOnly)) {
        log("hug.office")->error(QStringLiteral("保存文档失败: 无法创建 %1 (%2)").arg(QDir::toNativeSeparators(file.fileName()), file.errorString()));
        return {};
    }
    if (file.write(bytes) != bytes.size() || !file.flush() || !file.seek(0) || file.readAll() != bytes) {
        log("hug.office")->error(QStringLiteral("保存文档失败: 写入或回读校验不一致 %1").arg(QDir::toNativeSeparators(file.fileName())));
        file.remove();
        return {};
    }
    log("hug.office")->info(QStringLiteral("已写入文件: %1 (%2 字节)").arg(QDir::toNativeSeparators(file.fileName())).arg(bytes.size()));
    return file.fileName();
}
}
