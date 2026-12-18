// Opt-in live visual model test. This executable links only virtual desktop/input implementations.
#include "virtual_desktop.h"
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QFontDatabase>
#include <QRandomGenerator>
#include <cstdio>

int main(int argc,char **argv) {
    QGuiApplication app(argc,argv);
    QCoreApplication::setOrganizationName("HugLink");
    QCoreApplication::setApplicationName("HugLink");
    if (!app.arguments().contains("--live-model")) return 2;
    if (QFontDatabase::addApplicationFont(qEnvironmentVariable("SystemRoot")+"/Fonts/segoeui.ttf")<0) {
        puts("Segoe UI unavailable, cannot render the test field.");
        return 6;
    }
    QTemporaryDir temp;
    if (!temp.isValid()) return 3;
    using namespace hug::screen;
    reset();
    sample=true;
    field.translate(0,QRandomGenerator::global()->bounded(-180,180));
    Preview preview;
    Session session(&preview,temp.path(),[](hug::OfficeTool,const QString&){return false;});
    const auto &profile=session.preferences()->profile();
    if (!profile.desktop || !profile.primary || !profile.automatic) {
        puts("Enable desktop, primary monitor and automatic input in HugLink first.");
        return 4;
    }
    const auto expected=QString("Demo %1").arg(QRandomGenerator::global()->bounded(1000,10000));
    bool rejected=false;
    QObject::connect(&session,&Session::changed,&app,[&]{
        printf("%s\n",session.status().toUtf8().constData()); fflush(stdout);
        if (session.active() && (session.status().contains("F8") || fullShots>6)) {
            rejected=true;
            QTimer::singleShot(0,&session,&Session::cancel);
        }
        if (!session.active()) app.quit();
    });
    QTimer::singleShot(0,&session,[&]{
        session.ask(QStringLiteral("请在当前画面找到 Meeting title 的白色输入框，先单击框中央，键入 %1，不要按回车。看新画面核实后只回复框里的文字。").arg(expected));
    });
    app.exec();
    bool hit=false;
    for (const auto &event:events) if (event.kind==hug::Kind::Click && field.contains(event.point)) hit=true;
    const bool ok=!rejected && hit && value==expected && afterWrite>0 && session.status()==expected;
    printf("model: click=%d text=%d review=%d verified_answer=%d\n",int(hit),int(value==expected),int(afterWrite>0),int(ok));
    return ok ? 0 : 5;
}
