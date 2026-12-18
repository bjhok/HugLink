// Link test-only desktop and UIA doubles. Never inspect or activate a user's window.
#include "apps/desktop/session.h"
#include <QtTest>
#include <QTcpServer>
#include <QTcpSocket>
#include <atomic>

#include "virtual_desktop.h"

class WindowFlow : public QObject {
    Q_OBJECT
    QTemporaryDir config;
    QTcpServer server;
    QString url;
    void respond(const QString &json, const QByteArray &expected, bool visual=true) {
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 4000);
        auto socket = server.nextPendingConnection();
        auto payload=[&]{
            const auto bytes=socket->peek(512*1024);
            const auto pos=bytes.indexOf("\r\n\r\n");
            return pos<0 ? QJsonObject{} : QJsonDocument::fromJson(bytes.mid(pos+4)).object();
        };
        QTRY_VERIFY_WITH_TIMEOUT(!payload().isEmpty(),2000);
        const auto messages=payload()["messages"].toArray();
        const auto user=messages.last().toObject();
        const auto prompt=user["content"].toString();
        const auto context=messages.first().toObject()["content"].toString()+prompt;
        socket->readAll();
        QCOMPARE(user.contains("images"),visual);
        QVERIFY2(context.contains(QString::fromUtf8(expected)),qPrintable("Expected "+QString::fromUtf8(expected)+" in: "+prompt.left(1500)));
        const auto body = QJsonDocument(QJsonObject{{"done",true},{"message",QJsonObject{{"content",json}}}}).toJson();
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
    }
private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("HugLinkTest");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,config.path());
        QVERIFY(server.listen(QHostAddress::LocalHost));
        url = QStringLiteral("http://127.0.0.1:%1/api/chat").arg(server.serverPort());
    }
    void switchScrollRepairExport() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Preview preview;
        int launches = 0;
        Session s(&preview,dir.path(),[&](hug::OfficeTool, const QString &) { ++launches; return false; });
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false));
        s.ask(QStringLiteral("查看当前页面，再切换到 Excel 对比并导出"));
        respond(R"({"action":"observe","app":"Excel"})", "Excel",false);
        respond(R"({"action":"find","text":"sheet"})", "Budget");
        respond(R"({"action":"switch","id":2,"note":"price 35"})", "sheet");
        respond(R"({"action":"scroll","x":500,"y":500,"dy":2})", "price 35");
        respond(R"({"steps":[{"action":"open","app":"word"}]})", "price 35");
        respond(R"({"steps":[{"action":"word","title":"Report","text":"35"},{"action":"excel","title":"List","rows":[["Price"],[35]]}]})", QStringLiteral("失败").toUtf8());
        QTRY_VERIFY_WITH_TIMEOUT(!s.active(),3000);
        QCOMPARE(hug::selected.load(),hug::second);
        QCOMPARE(hug::grants,0);
        QCOMPARE(hug::scrolls.load(),1);
        QCOMPARE(launches,0);
        QCOMPARE(s.resultNames().size(),2);
        for (const auto &name : s.resultNames()) QVERIFY(QFileInfo(dir.filePath(name)).size()>0);
    }
    void conversationAndEdit() {
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false));
        hug::writable=true;
        s.ask("what is 6 times 7?");
        respond(R"({"action":"answer","text":"answer is 42"})","6 times 7",false);
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),QString("answer is 42"));
        s.ask("type the result in this box");
        respond(R"({"action":"observe"})","answer is 42",false);
        respond(R"({"action":"type","text":"42"})","answer is 42");
        respond(R"({"action":"answer","text":"verified"})",QStringLiteral("已读回新增文字").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),QString("verified"));
        QCOMPARE(hug::written,QString("42"));
        hug::writable=false;
    }
    void nativeToolLoop() {
        using namespace hug::screen;
        reset(); sample=true;
        Preview preview;
        Session s(&preview,{},[](hug::OfficeTool,const QString &){return false;});
        s.preferences()->choose(1);
        QVERIFY(s.preferences()->save(url,"fixture",true,true,false,false,false,true,true));
        Preferences reread;
        QVERIFY(reread.profile().firstFrame);
        auto exchange=[&](QByteArray answer,int round,bool stream) {
            QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),4000);
            auto socket=server.nextPendingConnection();
            auto read=[&]{
                const auto bytes=socket->peek(512*1024);
                const auto pos=bytes.indexOf("\r\n\r\n");
                return pos<0?QJsonObject{}:QJsonDocument::fromJson(bytes.mid(pos+4)).object();
            };
            QTRY_VERIFY_WITH_TIMEOUT(!read().isEmpty(),2000);
            const auto request=read();
            const auto msgs=request["messages"].toArray();
            QCOMPARE(request["tools"].toArray().first().toObject()["function"].toObject()["name"].toString(),"desktop");
            QCOMPARE(socket->readAll().count("image_url\""),2);
            QCOMPARE(msgs.last().toObject()["content"].toArray().last().toObject()["type"].toString(),"image_url");
            if (round==1) {
                QCOMPARE(msgs.size(),2);
                QCOMPARE(msgs.last().toObject()["content"].toArray().first().toObject()["text"].toString(),"Fill the field");
            } else if (round==2) {
                QCOMPARE(msgs.size(),5);
                QCOMPARE(msgs[3].toObject()["tool_call_id"].toString(),"id1");
                QVERIFY(msgs[3].toObject()["content"].toString().contains(QStringLiteral("已提交")));
                QVERIFY(msgs.last().toObject()["content"].toArray()[1].toObject()["text"].toString().contains(QStringLiteral("已读回新增文字")));
            }
            const QByteArray type=stream?"text/event-stream; charset=utf-8":"application/json";
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: "+type+"\r\nConnection: close\r\nContent-Length: "+QByteArray::number(answer.size())+"\r\n\r\n"+answer);
            socket->disconnectFromHost();
        };
        s.ask("Fill the field");
        const QString args=R"({"steps":[{"action":"click","x":730,"y":488},{"action":"type","text":"Example"}]})";
        const QJsonObject fn{{"name","desktop"},{"arguments",args}};
        const QJsonObject call{{"id","id1"},{"function",fn},{"index",0}};
        const QJsonObject delta{{"tool_calls",QJsonArray{call}}};
        const QJsonObject obj{{"choices",QJsonArray{QJsonObject{{"delta",delta},{"finish_reason","tool_calls"}}}}};
        exchange("data: "+QJsonDocument(obj).toJson(QJsonDocument::Compact)+"\n\ndata: [DONE]\n\n",1,true);
        exchange(R"({"choices":[{"message":{"role":"assistant","content":"verified"},"finish_reason":"stop"}]})",2,false);
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),"verified");
        QCOMPARE(value,"Example");
        QCOMPARE(fullShots,2);
        QCOMPARE(afterWrite,1);
        const auto count=events.size();
        s.ask("click");
        const QJsonObject inert{{"message",QJsonObject{{"content",args}}},{"finish_reason","stop"}};
        exchange(QJsonDocument(QJsonObject{{"choices",QJsonArray{inert}}}).toJson(),3,false);
        QTRY_VERIFY(!s.active());
        QVERIFY(s.status().contains(QStringLiteral("未执行")));
        QCOMPARE(events.size(),count);
        reset();
    }
    void nativeLaunchReobserve() {
        using namespace hug::screen;
        reset();
        int launched=0;
        Preview preview;
        Session s(&preview,{},[&](hug::OfficeTool tool,const QString &arg){
            if (tool!=hug::OfficeTool::Notepad || !arg.isEmpty()) return false;
            ++launched;
            active={hug::second,hug::second,2};
            return true;
        });
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        auto respondTool=[&](QJsonArray steps,int round){
            QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),4000);
            auto socket=server.nextPendingConnection();
            auto read=[&]{
                const auto wire=socket->peek(512*1024);
                return QJsonDocument::fromJson(wire.mid(wire.indexOf("\r\n\r\n")+4)).object();
            };
            QTRY_VERIFY_WITH_TIMEOUT(!read().isEmpty(),2000);
            auto msgs=read()["messages"].toArray();
            QVERIFY(msgs.last().toObject()["images"].isArray());
            if (round>1) QCOMPARE(msgs.at(msgs.size()-2).toObject()["tool_name"].toString(),"desktop");
            if (round==2) {
                QCOMPARE(launched,1);
                QVERIFY(hug::screen::events.isEmpty());
            }
            socket->readAll();
            const QJsonObject fn{{"name","desktop"},{"arguments",QJsonObject{{"steps",steps}}}};
            QJsonObject msg{{"role","assistant"},{"content","verified"}};
            if (!steps.isEmpty()) msg["tool_calls"]=QJsonArray{QJsonObject{{"function",fn}}};
            const auto body=QJsonDocument(QJsonObject{{"done",true},{"message",msg}}).toJson();
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);
            socket->disconnectFromHost();
        };
        s.ask("打开记事本，输入文字");
        respondTool({QJsonObject{{"action","open"},{"text","记事本"}},QJsonObject{{"action","wait"}}},1);
        respondTool({QJsonObject{{"action","type"},{"text","键盘"}}},2);
        respondTool({},3);
        QTRY_VERIFY(!s.active());
        QCOMPARE(value,QStringLiteral("键盘"));
        QCOMPARE(s.status(),"verified");
        reset();
    }
    void modelOnly() {
        using namespace hug::screen;
        reset();
        Preview preview;
        int launches=0;
        Session s(&preview,{},[&](hug::OfficeTool,const QString &){ ++launches; return true; });
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false));
        for (const QString &text : QStringList{"点击 300,200","按 Ctrl+F","输入：元","打开计算器","Excel原表：编号|金额","搜索 Qt"}) {
            s.ask(text);
            respond(R"({"action":"answer","text":"model veto"})",text.toUtf8(),false);
            QTRY_VERIFY(!s.active());
            QCOMPARE(s.status(),QString("model veto"));
        }
        QCOMPARE(shots.load(),0);
        QCOMPARE(launches,0);
        QVERIFY(events.isEmpty());
        QCOMPARE(mouse,QPoint(40,40));
        s.ask(QStringLiteral("点击 300,200"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"space":"pixels","actions":[{"action":"click","x":300,"y":200}]})","1200x800");
        respond(R"({"action":"answer","text":"checked"})","(300, 200)");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(mouse,QPoint(300,200));
    }
    void primaryCrossWindow() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        Preferences persisted;
        QVERIFY(persisted.profile().primary);
        s.ask(QStringLiteral("在右边的空框里写个问候"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"space":"pixels","actions":[{"action":"move","x":600,"y":400},{"action":"click","x":820,"y":400},{"action":"press","text":"Ctrl+A"},{"action":"type","text":"Hi🙂"}]})", "primary display");
        respond(R"({"action":"answer","text":"verified"})",QStringLiteral("已读回新增文字").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(mouse,QPoint(820,400));
        QCOMPARE(active.window,hug::second);
        QCOMPARE(events.size(),5);
        QCOMPARE(events[0].kind,hug::Kind::Click);
        QCOMPARE(events[1].text,QString("ctrl+a"));
        QCOMPARE(events.last().text,QStringLiteral("🙂"));
        QCOMPARE(hug::grants,0);
        QCOMPARE(shots.load(),3);
        QVERIFY(!server.hasPendingConnections());
        reset();
        s.ask(QStringLiteral("检查输入坐标"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"space":"pixels","actions":[{"action":"click","x":400,"y":300},{"action":"double_click","x":1200,"y":600}]})","primary display");
        respond(R"({"action":"answer","text":"repaired"})",QStringLiteral("整批动作无效").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),QString("repaired"));
        QVERIFY(events.isEmpty());
        QCOMPARE(mouse,QPoint(40,40));
    }
    void primaryStops() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        secret=true;
        s.ask(QStringLiteral("输入：test"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        QTRY_VERIFY(!s.active());
        QVERIFY(events.isEmpty());
        QCOMPARE(shots.load(),0);
        secret=false; changeAfterCharacter=true;
        s.ask(QStringLiteral("输入：test"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"type","text":"test"})","primary display");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        reset();
        s.ask(QStringLiteral("去右边的框"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"space":"pixels","actions":[{"action":"move","x":650,"y":300},{"action":"click","x":650,"y":300}]})","primary display");
        QTRY_COMPARE(mouse,QPoint(650,300));
        mouse={0,0};
        QTRY_VERIFY(!s.active());
        QVERIFY(events.isEmpty());
        reset();
    }
    void primaryVision() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        s.ask(QStringLiteral("查看当前屏幕，然后移动光标"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"actions":[{"action":"move","x":1000,"y":1000},{"action":"press","text":"ctrl+f"}]})", "primary display");
        respond(R"({"action":"answer","text":"done"})", "CTRL+F");
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),QString("done"));
        QCOMPARE(mouse,QPoint(1199,799));
        QCOMPARE(shots.load(),2);
        QCOMPARE(events.size(),1);
        QCOMPARE(hug::grants,0);
        reset();
        QVERIFY(s.preferences()->save(url,"test",true,false,false,false,false,true,false));
        s.ask(QStringLiteral("查看当前屏幕并点击"));
        clickable=false;
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"click","x":100,"y":500})","primary display");
        QTRY_VERIFY(s.active());
        s.cancel();
        QVERIFY(events.isEmpty());
    }
    void syntheticField() {
        using namespace hug::screen;
        reset(); sample=true;
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false));
        s.ask("Fill the title field");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"actions":[{"action":"click","x":730,"y":488},{"action":"type","text":"Demo 739"}]})","primary display");
        respond(R"({"action":"answer","text":"Demo 739"})",QStringLiteral("已读回新增文字").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(value,QString("Demo 739"));
        QCOMPARE(afterWrite,1);
        QCOMPARE(fullShots,2);
        QCOMPARE(s.status(),value);
        reset();
    }
    void waitAndPreventReplay() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        s.ask("find the section after loading");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"wait"})","primary display");
        respond(R"({"action":"scroll","x":200,"y":300,"dy":3})",QStringLiteral("已等待").toUtf8());
        respond(R"({"action":"scroll","x":200,"y":300,"dy":3})",QStringLiteral("已提交").toUtf8());
        respond(R"({"action":"answer","text":"no more"})",QStringLiteral("已阻止重复").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(s.status(),QString("no more"));
    }
    void noModelNoInput() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        s.ask(QStringLiteral("点击 300,200"));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),3000);
        auto socket=server.nextPendingConnection();
        QTRY_VERIFY_WITH_TIMEOUT(socket->peek(65536).contains("latest_user_request"),2000);
        socket->readAll();
        socket->write("HTTP/1.1 503 Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        socket->disconnectFromHost();
        QTRY_VERIFY(!s.active());
        QVERIFY(s.status().contains("503"));
        QVERIFY(events.isEmpty());
        QCOMPARE(shots.load(),0);
        QCOMPARE(mouse,QPoint(40,40));
    }
    void cancelSwitch() {
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false));
        s.ask(QStringLiteral("看看当前页面"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        QVERIFY(s.active());
        s.cancel();
        QTest::qWait(600);
        QVERIFY(!s.active());
        QCOMPARE(hug::grants,0);
        QVERIFY(!server.hasPendingConnections());
    }
};
QTEST_MAIN(WindowFlow)
#include "window_flow.moc"
