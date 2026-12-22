#include "preferences.h"
#include "platform/windows/credentials.h"
#include <QSettings>
using namespace hug;
namespace {
Provider preset(int index) {
    if (index==0) return {Api::Ollama,QUrl("http://127.0.0.1:11434/api/chat"),"qwen2.5vl:7b"};
    if (index==1) return {Api::OpenAI,QUrl("https://api.openai.com/v1/chat/completions"),{}};
    return Provider::deepSeek();
}
QString group(int index) { return QStringLiteral("provider%1/").arg(index); }
Provider load(int index) {
    QSettings s;
    auto p=preset(index);
    if (index!=2) {
        p.endpoint=QUrl(s.value(group(index)+"url",p.endpoint.toString()).toString(),QUrl::StrictMode);
        p.model=s.value(group(index)+"model",p.model).toString();
    }
    return p;
}
}
Preferences::Preferences() {
    QSettings s;
    current.index=qBound(0,s.value("service",2).toInt(),2);
    current.provider=load(current.index);
    current.desktop=s.value("desktop",false).toBool();
    current.primary=current.desktop && s.value("primary",false).toBool();
    current.pointerSpeed=qBound(0,s.value("pointerSpeed",1).toInt(),2);
    current.liveScreen=current.primary && s.value("liveScreen",false).toBool();
    current.controlHints=current.primary && s.value("controlHints",false).toBool();
    current.verifyClicks=current.primary && s.value("verifyClicks",false).toBool();
    current.firstFrame=current.primary && s.value("firstFrame",false).toBool();
    current.automatic=s.value("automatic",false).toBool();
    current.openFiles=s.value("openFiles",true).toBool();
    current.gpu=s.value("gpu",false).toBool();
    current.selection=s.value("selection",false).toBool();
    draft=current;
}
QString Preferences::label() const {
    static const QStringList labels{"Ollama", "OpenAI", "DeepSeek"};
    return labels.at(current.index)+QStringLiteral("  ·  ")+current.provider.model;
}
void Preferences::notify(const QString &status) { message=status; emit edited(); }
void Preferences::begin() { draft=current; emit optionsChanged(); notify(); }
void Preferences::choose(int index) {
    if (index<0 || index>2) return;
    draft.index=index;
    draft.provider=load(index);
    notify();
}
bool Preferences::keySaved() const {
    return remote() && !credential(draft.provider.endpoint).isEmpty();
}
void Preferences::configureKey(const QString &url) {
    if (!remote()) return;
    auto p=draft.provider;
    if (custom()) p.endpoint=QUrl(url.trimmed(),QUrl::StrictMode);
    p.model="test";
    if (custom() && !p.valid()) return notify(QStringLiteral("请检查接口地址"));
    draft.provider.endpoint=p.endpoint;
    notify(configureCredential(p.endpoint));
}
bool Preferences::save(const QString &url,const QString &model,bool desktop,bool automatic,bool openFiles,bool gpu,bool selection,bool primary,bool firstFrame,bool liveScreen,int pointerSpeed,bool controlHints,bool verifyClicks) {
    if (custom()) {
        draft.provider.endpoint=QUrl(url.trimmed(),QUrl::StrictMode);
        draft.provider.model=model.trimmed();
    }
    if (!draft.provider.valid()) { notify(QStringLiteral("请检查模型和接口地址，仅本机可用 HTTP")); return false; }
    QSettings s;
    s.setValue("service",index());
    s.setValue(group(index())+"url",endpoint());
    s.setValue(group(index())+"model",this->model());
    s.setValue("desktop", draft.desktop=desktop);
    s.setValue("primary", draft.primary=desktop && primary);
    s.setValue("pointerSpeed",draft.pointerSpeed=qBound(0,pointerSpeed,2));
    s.setValue("liveScreen",draft.liveScreen=draft.primary && liveScreen);
    s.setValue("controlHints",draft.controlHints=draft.primary && controlHints);
    s.setValue("verifyClicks",draft.verifyClicks=draft.primary && verifyClicks);
    s.setValue("firstFrame",draft.firstFrame=draft.primary && firstFrame);
    s.setValue("automatic",draft.automatic=automatic);
    s.setValue("openFiles",draft.openFiles=openFiles);
    s.setValue("gpu",draft.gpu=gpu);
    s.setValue("selection",draft.selection=selection && desktop);
    s.sync();
    if (s.status()!=QSettings::NoError) { notify(QStringLiteral("保存设置失败")); return false; }
    current=draft;
    emit optionsChanged();
    emit saved();
    return true;
}
