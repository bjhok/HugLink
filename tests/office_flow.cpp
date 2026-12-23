#include "apps/desktop/session.h"
#include <QGuiApplication>
#include <QQuickWindow>
#include <QQuickItem>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

class OfficeFlow : public QObject {
    Q_OBJECT
private slots:
    void submitAndVerify() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QCoreApplication::setOrganizationName("HugLinkTest");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        auto preview = new Preview;
        QStringList opened;
        Session session(preview, dir.path(), [&opened](hug::OfficeTool, const QString &path) {
            opened.append(path);
            return !path.endsWith(".docx");
        });
        QQmlApplicationEngine engine;
        engine.addImageProvider("click", preview);
        engine.rootContext()->setContextProperty("session", &session);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto root = engine.rootObjects().first();
        auto intent = root->findChild<QObject *>("intent");
        auto window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(window && intent);
        auto snapshot = [window](const char *name) {
            QTest::qWait(60);
            if (qEnvironmentVariableIsSet("HUG_UI_PREVIEW"))
                window->grabWindow().save(qEnvironmentVariable("HUG_UI_PREVIEW") + "/" + name + ".png");
        };
        snapshot("startup");
        // Startup shows the settings page; title no longer says 设置.
        auto settings = root->findChild<QQuickItem *>("settingsScroll");
        QVERIFY(settings && settings->height()>0);
        auto url = root->findChild<QObject *>("endpoint");
        QVERIFY(url && window->height()>400);
        auto provider = root->findChild<QObject *>("provider");
        QVERIFY(provider && provider->property("count").toInt()==4);
        session.preferences()->choose(3);
        QCOMPARE(session.preferences()->index(),3);
        QTRY_COMPARE(url->property("text").toString(),
                     QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions"));
        auto modelField = root->findChild<QObject *>("modelId");
        QVERIFY(modelField);
        QTRY_COMPARE(modelField->property("text").toString(), QStringLiteral("qwen3-vl-plus"));
        QVERIFY(!modelField->property("readOnly").toBool());
        snapshot("qwen");
        auto desktop=root->findChild<QObject *>("desktop");
        auto primary=root->findChild<QObject *>("primary");
        auto saveButton=root->findChild<QQuickItem *>("save");
        QVERIFY(desktop && primary && saveButton);
        const int fullHeight=window->height();
        desktop->setProperty("checked",true);
        primary->setProperty("checked",true);
        const QPoint tabCenter(window->width()/2, qRound(settings->mapToScene({0,0}).y())-35);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,tabCenter);
        QTRY_COMPARE(settings->property("page").toInt(),1);
        auto mode=root->findChild<QQuickItem *>("captureMode");
        auto duration=root->findChild<QQuickItem *>("taskMinutes");
        QVERIFY(duration && duration->isVisible());
        QCOMPARE(duration->property("value").toInt(),15);
        duration->setProperty("value",42);
        QVERIFY(mode && mode->isVisible());
        QCOMPARE(mode->property("currentIndex").toInt(),0);
        mode->setProperty("currentIndex",1);
        auto hints=root->findChild<QQuickItem *>("controlHints");
        QVERIFY(hints && hints->isVisible());
        QVERIFY(!hints->property("checked").toBool());
        hints->setProperty("checked",true);
        auto verify=root->findChild<QQuickItem *>("verifyClicks");
        QVERIFY(verify && verify->isVisible());
        QVERIFY(!verify->property("checked").toBool());
        verify->setProperty("checked",true);
        auto speed=root->findChild<QQuickItem *>("pointerSpeed");
        QVERIFY(speed && speed->isVisible());
        QCOMPARE(speed->property("currentIndex").toInt(),1);
        speed->setProperty("currentIndex",0);
        snapshot("permissions");
        window->setHeight(370);
        snapshot("small");
        QVERIFY(settings->height()>0);
        QVERIFY(settings->property("contentHeight").toReal()>settings->height());
        QVERIFY(saveButton->mapToScene({0,saveButton->height()}).y()<=window->height());
        desktop->setProperty("checked",false);
        primary->setProperty("checked",false);
        window->setHeight(fullHeight);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,QPoint(window->width()/5,tabCenter.y()));
        QTRY_COMPARE(settings->property("page").toInt(),0);
        session.preferences()->choose(0);
        QCOMPARE(speed->property("currentIndex").toInt(),0);
        QCOMPARE(mode->property("currentIndex").toInt(),1);
        QVERIFY(intent && url);
        intent->installEventFilter(&session);
        QKeyEvent newline(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier, "\r");
        QCoreApplication::sendEvent(intent,&newline);
        QCOMPARE(intent->property("lineCount").toInt(),2);
        QVERIFY(!session.active());
        url->setProperty("text", QStringLiteral("http://127.0.0.1:%1/api/chat").arg(server.serverPort()));
        auto save = root->findChild<QObject *>("save");
        QVERIFY(save && QMetaObject::invokeMethod(save,"clicked"));
        QCOMPARE(session.preferences()->profile().taskMinutes,42);
        QCOMPARE(Preferences().taskMinutes(),42);
        QVERIFY(!session.preferences()->profile().liveScreen);
        QVERIFY(!session.preferences()->profile().controlHints);
        QVERIFY(!session.preferences()->profile().verifyClicks);
        QCOMPARE(session.preferences()->profile().index,0);
        Preferences persisted;
        QCOMPARE(persisted.profile().pointerSpeed,0);
        QCOMPARE(persisted.profile().provider.endpoint,session.preferences()->profile().provider.endpoint);
        // 开始 switches to the compact floating bar: input, send and settings only; no output panel.
        QTRY_VERIFY(!root->findChild<QObject *>("endpoint"));
        auto editor = root->findChild<QQuickItem *>("editorScroll");
        QVERIFY(editor && root->findChild<QObject *>("send") && root->findChild<QObject *>("gear"));
        QVERIFY(!root->findChild<QObject *>("reply"));
        QVERIFY(!root->findChild<QObject *>("replyScroll"));
        intent->setProperty("text", QString());
        snapshot("bar");
        const int compact = window->height();
        QVERIFY(compact > 60 && compact < 110);
        intent->setProperty("text",QStringLiteral("请帮我整理这份文档，按优先级列出三条建议。\n每条附上简短的原因。"));
        snapshot("input");
        QVERIFY(window->height()>compact);
        intent->setProperty("text",QString(680,'X'));
        QTRY_VERIFY(editor->property("contentHeight").toReal()>editor->height());
        intent->setProperty("text", QStringLiteral("整理一份测试计划和一张进度表"));
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(intent, &enter);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 3000);
        auto socket = server.nextPendingConnection();
        QTRY_VERIFY_WITH_TIMEOUT(socket->bytesAvailable() > 0, 2000);
        auto request = socket->readAll();
        QVERIFY(request.contains("POST /api/chat"));
        QVERIFY(!request.contains("images"));
        const QString plan = QStringLiteral(R"({"steps":[{"action":"text","title":"标题","text":"测试内容"},{"action":"table","title":"进度","rows":[["任务","进度"],["测试",100]]},{"action":"word","title":"简报","text":"执行摘要"},{"action":"excel","title":"周报","rows":[["编号","金额"],["001",33]]}]})");
        const auto body = QJsonDocument(QJsonObject{{"done",true},{"message",QJsonObject{{"content",plan}}}}).toJson();
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(!session.active(), 5000);
        QCOMPARE(opened.size(), 4);
        QFile output(opened.first());
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(output.readAll()), QStringLiteral("测试内容"));
        QVERIFY(opened[1].endsWith(".csv"));
        QVERIFY(opened[2].endsWith(".docx"));
        QVERIFY(opened[3].endsWith(".xlsx"));
        QCOMPARE(session.resultNames().size(), 4);
        QVERIFY(session.status().contains(QStringLiteral("1 个文件未能自动打开")));
        QVERIFY(session.hasResults());
        // Old offline phrases must go through the model too. Never call an app on a text-only answer.
        auto send=[&](const QString &question,const QString &answer) {
            intent->setProperty("text",question);
            QCoreApplication::sendEvent(intent,&enter);
            QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),3000);
            auto sock=server.nextPendingConnection();
            QTRY_VERIFY_WITH_TIMEOUT(sock->peek(65536).contains("latest_user_request"),2000);
            const auto wire=sock->readAll();
            QVERIFY(!wire.contains("image_url"));
            const auto body=QJsonDocument(QJsonObject{{"done",true},{"message",QJsonObject{{"content",answer}}}}).toJson();
            sock->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);
            sock->disconnectFromHost();
            QTRY_VERIFY_WITH_TIMEOUT(!session.active(),3000);
        };
        send(QStringLiteral("打开记事本，输入：本地测试"),R"({"action":"answer","text":"model only"})");
        QCOMPARE(session.status(),QString("model only"));
        // Answers stay in Session only; the floating bar never shows output content.
        QVERIFY(!root->findChild<QObject *>("reply"));
        QVERIFY(!root->findChild<QObject *>("replyScroll"));
        const auto notice=QStringLiteral("悬停后目标控件或画面已变化，未点击。请根据最新截图重新确认目标。");
        const auto answer=[&](const QString &text) {
            send(QStringLiteral("布局测试"),QString::fromUtf8(QJsonDocument(QJsonObject{{"action","answer"},{"text",text}}).toJson()));
        };
        answer(notice);
        snapshot("bar-answer");
        QCOMPARE(session.status(),notice);
        QVERIFY(!root->findChild<QObject *>("reply"));
        const int answerHeight = window->height();
        const auto longText=notice.repeated(12)+QString(250,'Z')+QStringLiteral("最后一行");
        answer(longText);
        QCOMPARE(session.status(),longText);
        QCOMPARE(window->height(),answerHeight);
        answer(notice);
        QCOMPARE(session.status(),notice);
        QCOMPARE(opened.size(),4);
        QVERIFY(QMetaObject::invokeMethod(root,"setup"));
        auto autoOpen=root->findChild<QObject *>("autoOpen");
        QVERIFY(autoOpen);
        autoOpen->setProperty("checked",false);
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("save"),"clicked"));
        QTRY_VERIFY(!root->findChild<QObject *>("autoOpen"));
        send(QStringLiteral("Excel原表：编号|金额\n0001|22"),R"({"steps":[{"action":"excel","title":"ModelOutput","rows":[["id","amount"],["0001",22]]}]})");
        QCOMPARE(opened.size(),4);
        QCOMPARE(session.resultNames().size(),1);
        QVERIFY(session.resultNames().first().contains("ModelOutput"));
        send(QStringLiteral("打开计算器"),R"({"steps":[{"action":"open","app":"计算器"}]})");
        QCOMPARE(opened.size(),4); // desktop access was never granted
        QVERIFY(!server.hasPendingConnections());
    }
};
QTEST_MAIN(OfficeFlow)
#include "office_flow.moc"
