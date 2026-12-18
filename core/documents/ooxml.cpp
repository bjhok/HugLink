#include "ooxml.h"
#include <QBuffer>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
// Qt 6.5's ZIP API is private. Keep the dependency isolated in this translation unit.
#include <QtGui/private/qzipwriter_p.h>
#include <QtGui/private/qzipreader_p.h>

namespace hug::ooxml {
namespace {
using Parts = QList<QPair<QString, QByteArray>>;
const QByteArray officeType = "application/vnd.openxmlformats-officedocument.";
const QByteArray officeRel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";

QByteArray relationships(const QList<QPair<QByteArray, QByteArray>> &links) {
    QByteArray xml = R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)";
    int id = 0;
    for (const auto &[type, target] : links)
        xml += "<Relationship Id=\"rId" + QByteArray::number(++id) + "\" Type=\"" + officeRel + '/' + type + "\" Target=\"" + target + "\"/>";
    return xml + "</Relationships>";
}

QByteArray pack(Parts parts, const QList<QByteArray> &types) {
    QByteArray manifest = R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/>)";
    for (int i=0; i<types.size(); ++i)
        manifest += "<Override PartName=\"/" + parts[i].first.toUtf8() + "\" ContentType=\"" + officeType + types[i] + "\"/>";
    parts.append({"[Content_Types].xml", manifest + "</Types>"});
    parts.append({"_rels/.rels", relationships({{"officeDocument", parts.first().first.toUtf8()}})});
    QByteArray bytes;
    QBuffer device(&bytes);
    if (!device.open(QIODevice::WriteOnly)) return {};
    QZipWriter archive(&device);
    for (const auto &[name, data] : parts) {
        QXmlStreamReader xml(data);
        while (!xml.atEnd()) xml.readNext();
        if (xml.hasError()) return {};
        archive.addFile(name, data);
    }
    archive.close();
    if (archive.status() != QZipWriter::NoError) return {};
    QBuffer input(&bytes);
    if (!input.open(QIODevice::ReadOnly)) return {};
    QZipReader check(&input);
    if (check.count() != parts.size()) return {};
    for (const auto &[name, data] : parts)
        if (check.fileData(name) != data) return {};
    return bytes;
}

void paragraph(QXmlStreamWriter &xml, const QString &text, bool heading) {
    xml.writeStartElement("w:p");
    xml.writeStartElement("w:pPr");
    if (heading) xml.writeEmptyElement("w:keepNext");
    xml.writeEmptyElement("w:spacing");
    xml.writeAttribute("w:after", heading ? "280" : "140");
    xml.writeAttribute("w:line", "360");
    if (heading) {
        xml.writeEmptyElement("w:jc");
        xml.writeAttribute("w:val", "center");
    }
    xml.writeEndElement();
    xml.writeStartElement("w:r");
    xml.writeStartElement("w:rPr");
    xml.writeEmptyElement("w:rFonts");
    xml.writeAttribute("w:ascii", "Calibri");
    xml.writeAttribute("w:eastAsia", "Microsoft YaHei");
    if (heading) xml.writeEmptyElement("w:b");
    xml.writeEmptyElement("w:color");
    xml.writeAttribute("w:val", heading ? "193A68" : "202C3C");
    xml.writeEmptyElement("w:sz");
    xml.writeAttribute("w:val", heading ? "36" : "22");
    xml.writeEndElement();
    bool first = true;
    for (const auto &part : text.split('\t')) {
        if (!first) xml.writeEmptyElement("w:tab");
        first = false;
        xml.writeStartElement("w:t");
        xml.writeAttribute("xml:space", "preserve");
        xml.writeCharacters(part);
        xml.writeEndElement();
    }
    xml.writeEndElement();
    xml.writeEndElement();
}

QString column(int index) {
    QString result;
    for (int n=index+1; n>0; n=(n-1)/26) result.prepend(QChar('A'+(n-1)%26));
    return result;
}
const QByteArray styles = R"(<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
<fonts count="2"><font><sz val="11"/><name val="Calibri"/></font><font><b/><sz val="11"/><color rgb="FFFFFFFF"/><name val="Calibri"/></font></fonts>
<fills count="3"><fill><patternFill patternType="none"/></fill><fill><patternFill patternType="gray125"/></fill><fill><patternFill patternType="solid"><fgColor rgb="FF193A68"/><bgColor indexed="64"/></patternFill></fill></fills>
<borders count="1"><border><left/><right/><top/><bottom/><diagonal/></border></borders>
<cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>
<cellXfs count="3"><xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/>
<xf numFmtId="0" fontId="1" fillId="2" borderId="0" xfId="0" applyFont="1" applyFill="1" applyAlignment="1"><alignment vertical="center" wrapText="1"/></xf>
<xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0" applyAlignment="1"><alignment vertical="center" wrapText="1"/></xf></cellXfs>
<cellStyles count="1"><cellStyle name="Normal" xfId="0" builtinId="0"/></cellStyles></styleSheet>)";
}

QByteArray word(const QString &title, const QString &body) {
    QByteArray data;
    QXmlStreamWriter xml(&data);
    xml.writeStartDocument();
    xml.writeStartElement("w:document");
    xml.writeNamespace("http://schemas.openxmlformats.org/wordprocessingml/2006/main", "w");
    xml.writeStartElement("w:body");
    paragraph(xml, title, true);
    const auto lines = QString(body).replace("\r\n", "\n").replace('\r', '\n').split('\n');
    for (const auto &line : lines) paragraph(xml, line, false);
    xml.writeEndDocument();
    if (xml.hasError()) return {};
    return pack({{"word/document.xml", data}}, {"wordprocessingml.document.main+xml"});
}

QByteArray excel(const QJsonArray &rows) {
    if (rows.isEmpty() || rows.size() > 300) return {};
    const int count = int(rows.first().toArray().size());
    if (!count || count > 40) return {};
    QList<int> widths(count, 12);
    for (const auto &row : rows) {
        const auto cells = row.toArray();
        if (cells.size() != count) return {};
        for (int c=0; c<count; ++c) {
            if (!cells[c].isString() && !cells[c].isDouble()) return {};
            int width = 4;
            for (QChar ch : cells[c].toString()) width += ch.unicode() < 128 ? 1 : 2;
            widths[c] = qBound(widths[c], width, 52);
        }
    }
    const QByteArray book = R"(<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><sheets><sheet name="Sheet1" sheetId="1" r:id="rId1"/></sheets></workbook>)";
    QByteArray data;
    QXmlStreamWriter xml(&data);
    xml.writeStartDocument();
    xml.writeStartElement("worksheet");
    xml.writeDefaultNamespace("http://schemas.openxmlformats.org/spreadsheetml/2006/main");
    xml.writeStartElement("sheetViews");
    xml.writeStartElement("sheetView");
    xml.writeAttribute("workbookViewId", "0");
    xml.writeEmptyElement("pane");
    xml.writeAttribute("ySplit", "1");
    xml.writeAttribute("topLeftCell", "A2");
    xml.writeAttribute("activePane", "bottomLeft");
    xml.writeAttribute("state", "frozen");
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeStartElement("cols");
    for (int c=0; c<count; ++c) {
        xml.writeEmptyElement("col");
        xml.writeAttribute("min", QString::number(c+1));
        xml.writeAttribute("max", QString::number(c+1));
        xml.writeAttribute("width", QString::number(widths[c]));
        xml.writeAttribute("customWidth", "1");
    }
    xml.writeEndElement();
    xml.writeStartElement("sheetData");
    int r = 0;
    for (const auto &row : rows) {
        xml.writeStartElement("row");
        xml.writeAttribute("r", QString::number(++r));
        int c = 0;
        for (const auto &value : row.toArray()) {
            xml.writeStartElement("c");
            xml.writeAttribute("r", column(c++) + QString::number(r));
            xml.writeAttribute("s", r == 1 ? "1" : "2");
            if (value.isDouble()) {
                xml.writeTextElement("v", QString::number(value.toDouble(), 'g', 15));
            } else {
                // Never serialize model strings as formulas, even if they begin with '='.
                xml.writeAttribute("t", "inlineStr");
                xml.writeStartElement("is");
                xml.writeStartElement("t");
                xml.writeAttribute("xml:space", "preserve");
                xml.writeCharacters(value.toString());
                xml.writeEndElement();
                xml.writeEndElement();
            }
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }
    xml.writeEndElement();
    xml.writeEmptyElement("autoFilter");
    xml.writeAttribute("ref", "A1:" + column(count-1) + QString::number(r));
    xml.writeEndDocument();
    if (xml.hasError()) return {};
    return pack({{"xl/workbook.xml",book}, {"xl/worksheets/sheet1.xml",data}, {"xl/styles.xml",styles},
                 {"xl/_rels/workbook.xml.rels",relationships({{"worksheet","worksheets/sheet1.xml"},{"styles","styles.xml"}})}},
                {"spreadsheetml.sheet.main+xml", "spreadsheetml.worksheet+xml", "spreadsheetml.styles+xml"});
}
}
