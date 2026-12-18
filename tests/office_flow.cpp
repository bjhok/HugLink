#include "apps/desktop/session.h"
#include <QGuiApplication>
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
        QVERIFY(root->property("height").toInt()<95);
        QVERIFY(!root->findChild<QObject *>("endpoint"));
        QVERIFY(QMetaObject::invokeMethod(root,"setup"));
        session.preferences()->choose(0);
        auto url = root->findChild<QObject *>("endpoint");
        QVERIFY(intent && url);
        intent->installEventFilter(&session);
        url->setProperty("text", QStringLiteral("http://127.0.0.1:%1/api/chat").arg(server.serverPort()));
        auto save = root->findChild<QObject *>("save");
        QVERIFY(save && QMetaObject::invokeMethod(save,"clicked"));
        QCOMPARE(session.preferences()->profile().index,0);
        Preferences persisted;
        QCOMPARE(persisted.profile().provider.endpoint,session.preferences()->profile().provider.endpoint);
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
        QCOMPARE(opened.size(),4);
        QVERIFY(QMetaObject::invokeMethod(root,"setup"));
        auto autoOpen=root->findChild<QObject *>("autoOpen");
        QVERIFY(autoOpen);
        autoOpen->setProperty("checked",false);
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("save"),"clicked"));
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
