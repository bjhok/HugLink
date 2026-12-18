#include "session.h"
#include <windows.h>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QWindow>

int main(int argc, char **argv) {
    // Keep Win32 screen, cursor, capture and Qt window coordinates in the same
    // physical-pixel space on high-DPI and mixed-DPI desktops.
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        SetProcessDPIAware();
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName("HugLink");
    QCoreApplication::setApplicationName("HugLink");
    auto images = new Preview;
    Session session(images);
    QQmlApplicationEngine engine;
    engine.addImageProvider("click", images);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &session, &Session::cancel);
    engine.rootContext()->setContextProperty("session", &session);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    if (auto win=qobject_cast<QWindow*>(engine.rootObjects().first()))
        session.setBar(reinterpret_cast<HWND>(win->winId()));
    auto intent = engine.rootObjects().first()->findChild<QObject *>("intent");
    if (!intent) return 2;
    intent->installEventFilter(&session);
    if (app.arguments().contains("--smoke")) QTimer::singleShot(400, &app, &QCoreApplication::quit);
    return app.exec();
}
