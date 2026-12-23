#include "preferences.h"
#include "core/logging.h"
#include "platform/windows/credentials.h"
#include <QSettings>
using namespace hug;
namespace {
Provider preset(int index) {
    if (index==0) return {Api::Ollama,QUrl("http://127.0.0.1:11434/api/chat"),"qwen2.5vl:7b"};
    if (index==1) return {Api::OpenAI,QUrl("https://api.openai.com/v1/chat/completions"),{}};
    if (index==2) return Provider::deepSeek();
    return Provider::qwen();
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
    current.index=qBound(0,s.value("service",2).toInt(),3);
    current.provider=load(current.index);
    current.desktop=s.value("desktop",false).toBool();
    current.primary=current.desktop && s.value("primary",false).toBool();
    current.pointerSpeed=qBound(0,s.value("pointerSpeed",1).toInt(),2);
    const int minutes=s.value("taskMinutes",15).toInt();
    if (minutes>=1 && minutes<=1440) current.taskMinutes=minutes;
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
    static const QStringList labels{"Ollama", "OpenAI", "DeepSeek", "千问"};
    return labels.at(current.index)+QStringLiteral("  ·  ")+current.provider.model;
}
void Preferences::notify(const QString &status) { message=status; emit edited(); }
void Preferences::begin() { draft=current; emit optionsChanged(); notify(); }
void Preferences::choose(int index) {
    if (index<0 || index>3) return;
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
    if (custom() && !p.valid()) {
        log("hug.prefs")->warn(QStringLiteral("配置密钥中止: 接口地址无效"));
        return notify(QStringLiteral("请检查接口地址"));
    }
    draft.provider.endpoint=p.endpoint;
    const auto status=configureCredential(p.endpoint);
    emit connectionChanged();
    log("hug.prefs")->info(QStringLiteral("配置密钥 (%1): %2").arg(p.endpoint.host(), status));
    notify(status);
}
bool Preferences::save(const QString &url,const QString &model,bool desktop,bool automatic,bool openFiles,bool gpu,bool selection,bool primary,bool firstFrame,bool liveScreen,int pointerSpeed,bool controlHints,bool verifyClicks,int taskMinutes) {
    if (taskMinutes<1 || taskMinutes>1440) {
        notify(QStringLiteral("任务时长请填写 1 到 1440 之间的整数分钟"));
        return false;
    }
    if (custom()) {
        draft.provider.endpoint=QUrl(url.trimmed(),QUrl::StrictMode);
        draft.provider.model=model.trimmed();
    }
    if (!draft.provider.valid()) {
        log("hug.prefs")->warn(QStringLiteral("保存设置失败: 模型或接口地址无效"));
        notify(QStringLiteral("请检查模型和接口地址，仅本机可用 HTTP"));
        return false;
    }
    QSettings s;
    s.setValue("service",index());
    s.setValue(group(index())+"url",endpoint());
    s.setValue(group(index())+"model",this->model());
    s.setValue("desktop", draft.desktop=desktop);
    s.setValue("primary", draft.primary=desktop && primary);
    s.setValue("pointerSpeed",draft.pointerSpeed=qBound(0,pointerSpeed,2));
    s.setValue("taskMinutes",draft.taskMinutes=taskMinutes);
    s.setValue("liveScreen",draft.liveScreen=draft.primary && liveScreen);
    s.setValue("controlHints",draft.controlHints=draft.primary && controlHints);
    s.setValue("verifyClicks",draft.verifyClicks=draft.primary && verifyClicks);
    s.setValue("firstFrame",draft.firstFrame=draft.primary && firstFrame);
    s.setValue("automatic",draft.automatic=automatic);
    s.setValue("openFiles",draft.openFiles=openFiles);
    s.setValue("gpu",draft.gpu=gpu);
    s.setValue("selection",draft.selection=selection && desktop);
    s.sync();
    if (s.status()!=QSettings::NoError) {
        log("hug.prefs")->error(QStringLiteral("保存设置失败: QSettings 状态 %1").arg(int(s.status())));
        notify(QStringLiteral("保存设置失败"));
        return false;
    }
    log("hug.prefs")->info(QStringLiteral("设置已保存: %1 · 模型 %2 · 桌面权限 %3 · 主屏 %4 · 自动执行 %5 · 实时采样 %6 · 首轮发图 %7 · 控件提示 %8 · 落点复核 %9 · 指针速度 %10 · 打开文件 %11 · GPU 采集 %12 · Office 选区 %13")
        .arg(draft.provider.endpoint.toString(), draft.provider.model)
        .arg(draft.desktop ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.primary ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.automatic ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.liveScreen ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.firstFrame ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.controlHints ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.verifyClicks ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.pointerSpeed)
        .arg(draft.openFiles ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.gpu ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(draft.selection ? QStringLiteral("开") : QStringLiteral("关")));
    const bool reset=current.index!=draft.index || current.provider.endpoint!=draft.provider.endpoint ||
                     current.provider.model!=draft.provider.model;
    current=draft;
    if (reset) emit connectionChanged();
    emit optionsChanged();
    emit saved();
    return true;
}
