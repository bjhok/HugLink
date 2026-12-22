#include "session.h"
#include "core/logging.h"
#include <windows.h>
#include <QDir>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QWindow>

int main(int argc, char **argv) {
    // Keep Win32 screen, cursor, capture and Qt window coordinates in the same
    // physical-pixel space on high-DPI and mixed-DPI desktops.
    const bool dpiAware = SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE;
    if (!dpiAware) SetProcessDPIAware();
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName("HugLink");
    QCoreApplication::setApplicationName("HugLink");
    hug::initLogging();
    hug::log("hug.app")->info(QStringLiteral("HugLink 启动 · Qt %1 · PID %2 · 程序目录 %3")
        .arg(QString::fromLatin1(qVersion()))
        .arg(QCoreApplication::applicationPid())
        .arg(QDir::toNativeSeparators(QCoreApplication::applicationDirPath())));
    if (!dpiAware) hug::log("hug.app")->warn(QStringLiteral("Per-monitor DPI awareness 不可用，已回退 SetProcessDPIAware"));
    const bool smoke = app.arguments().contains("--smoke");
    if (smoke) hug::log("hug.app")->info(QStringLiteral("冒烟模式 --smoke：加载界面后自动退出"));
    auto images = new Preview;
    Session session(images);
    QQmlApplicationEngine engine;
    engine.addImageProvider("click", images);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &session, &Session::cancel);
    engine.rootContext()->setContextProperty("session", &session);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty()) {
        hug::log("hug.app")->fatal(QStringLiteral("QML 界面加载失败: qrc:/Main.qml"));
        hug::shutdownLogging();
        return 1;
    }
    if (auto win=qobject_cast<QWindow*>(engine.rootObjects().first()))
        session.setBar(reinterpret_cast<HWND>(win->winId()));
    auto intent = engine.rootObjects().first()->findChild<QObject *>("intent");
    if (!intent) {
        hug::log("hug.app")->fatal(QStringLiteral("QML 缺少输入控件 intent，无法启动"));
        hug::shutdownLogging();
        return 2;
    }
    intent->installEventFilter(&session);
    if (smoke) QTimer::singleShot(400, &app, &QCoreApplication::quit);
    const int code = app.exec();
    hug::log("hug.app")->info(QStringLiteral("HugLink 退出 · 退出码 %1").arg(code));
    hug::shutdownLogging();
    return code;
}
