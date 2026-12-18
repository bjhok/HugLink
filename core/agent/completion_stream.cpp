// OpenAI/DeepSeek SSE framing, adapted from Opensky app/chat-stream.js.
#include "desktop_agent.h"
#include <QJsonDocument>

namespace hug {
bool CompletionStream::feed(const QByteArray &bytes) {
    received+=bytes.size();
    if (failed || received>1024*1024) { failed=true; return false; }
    // Frame before decoding: a network read may end inside a UTF-8 code point or CRLF.
    for (char c:bytes) {
        if (cr && c=='\n') { cr=false; continue; }
        cr=c=='\r';
        if (!cr && c!='\n') { line+=c; continue; }
        if (line.isEmpty()) {
            if (!data.isEmpty() && !event()) { failed=true; return false; }
            data.clear();
        } else if (line.startsWith("data:")) {
            data+=line.mid(5).trimmed();
            data+='\n';
        } else if (line.startsWith("event:") && line.mid(6).trimmed().toLower()=="error") {
            failed=true;
            return false;
        }
        line.clear();
    }
    return true;
}

bool CompletionStream::event() {
    if (ended) return false;
    if (data.trimmed()=="[DONE]") { ended=true; return !reason.isEmpty(); }
    const auto obj=QJsonDocument::fromJson(data).object();
    if (obj.contains("error") || obj.value("type")=="error" || !obj.value("choices").isArray()) return false;
    auto same=[](QString &dst,const QJsonValue &v) {
        if (v.isUndefined() || v.isNull()) return true;
        if (!v.isString() || (!dst.isEmpty() && dst!=v.toString())) return false;
        dst=v.toString();
        return true;
    };
    if (!same(generation,obj.value("id"))) return false;
    const auto choices=obj.value("choices").toArray();
    if (choices.isEmpty()) return true; // usage
    if (choices.size()!=1 || !reason.isEmpty()) return false;
    const auto choice=choices.first().toObject();
    if (choice.isEmpty() || choice.contains("error") || (choice.contains("index") && choice.value("index").toInt(-1)!=0)) return false;
    if (choice.contains("delta") && !choice.value("delta").isObject()) return false;
    const auto delta=choice.value("delta").toObject();
    if ((delta.contains("role") && delta.value("role")!="assistant") || delta.contains("function_call") ||
        delta.contains("error") || !delta.value("refusal").toString().isEmpty()) return false;
    auto append=[](QString &dst,const QJsonValue &v) {
        if (v.isUndefined() || v.isNull()) return true;
        if (!v.isString()) return false;
        dst+=v.toString();
        return true;
    };
    if (!append(content,delta.value("content"))) return false;
    const auto calls=delta.value("tool_calls");
    if (!calls.isUndefined() && !calls.isNull()) {
        if (!calls.isArray() || calls.toArray().size()>1) return false;
        if (!calls.toArray().isEmpty()) {
            const auto call=calls.toArray().first().toObject();
            if (call.isEmpty() || (call.contains("index") && call.value("index").toInt(-1)!=0) ||
                (call.contains("type") && call.value("type")!="function") || !same(callId,call.value("id"))) return false;
            if (call.contains("function") && !call.value("function").isObject()) return false;
            const auto fn=call.value("function").toObject();
            if (!append(name,fn.value("name")) || !append(arguments,fn.value("arguments"))) return false;
            tool=true;
        }
    }
    if (!same(reason,choice.value("finish_reason"))) return false;
    return reason.isEmpty() || reason==(tool?"tool_calls":"stop");
}

QByteArray CompletionStream::result() const {
    if (failed || !line.isEmpty() || !data.isEmpty() || reason.isEmpty()) return {};
    QJsonObject msg{{"role","assistant"},{"content",content}};
    if (tool) {
        if (callId.isEmpty() || name.isEmpty() || arguments.isEmpty()) return {};
        const QJsonObject fn{{"name",name},{"arguments",arguments}};
        msg["tool_calls"]=QJsonArray{QJsonObject{{"id",callId},{"type","function"},{"function",fn}}};
    }
    const QJsonObject choice{{"message",msg},{"finish_reason",reason}};
    return QJsonDocument(QJsonObject{{"choices",QJsonArray{choice}}}).toJson(QJsonDocument::Compact);
}
}
