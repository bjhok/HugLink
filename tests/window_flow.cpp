// Link test-only desktop and UIA doubles. Never inspect or activate a user's window.
#include "apps/desktop/session.h"
#include <QtTest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QScopeGuard>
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
        const bool native=payload().contains("tools");
        auto context=messages.first().toObject()["content"].toString()+prompt;
        if (native && messages.size()>2) context+=messages.at(messages.size()-2).toObject()["content"].toString();
        socket->readAll();
        QCOMPARE(user.contains("images"),visual);
        QVERIFY2(context.contains(QString::fromUtf8(expected)),qPrintable("Expected "+QString::fromUtf8(expected)+" in: "+prompt.left(1500)));
        QJsonObject message{{"content",json}};
        const auto args=QJsonDocument::fromJson(json.toUtf8()).object();
        if (native && args.contains("steps")) {
            const QJsonObject fn{{"name","desktop"},{"arguments",args}};
            message=QJsonObject{{"tool_calls",QJsonArray{QJsonObject{{"function",fn}}}}};
        }
        const auto body = QJsonDocument(QJsonObject{{"done",true},{"message",message}}).toJson();
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
    }
    void verifyPoint(const QByteArray &verdict=R"({"on_target":true})",bool openAI=false) {
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),4000);
        auto socket=server.nextPendingConnection();
        auto payload=[&]{
            const auto bytes=socket->peek(1024*1024);
            const auto pos=bytes.indexOf("\r\n\r\n");
            return pos<0 ? QJsonObject{} : QJsonDocument::fromJson(bytes.mid(pos+4)).object();
        };
        QTRY_VERIFY_WITH_TIMEOUT(!payload().isEmpty(),2000);
        const auto request=payload();
        QVERIFY(!request.contains("tools") && !request["stream"].toBool());
        const auto msgs=request["messages"].toArray();
        QCOMPARE(msgs.size(),2);
        QVERIFY(msgs.first().toObject()["content"].toString().contains("on_target"));
        const auto user=msgs.last().toObject();
        const auto data=openAI ? user["content"].toArray().last().toObject()["image_url"].toObject()["url"].toString().section(',',1)
                               : user["images"].toArray().first().toString();
        const auto image=QImage::fromData(QByteArray::fromBase64(data.toLatin1()));
        QVERIFY(image.width()>=1200 && image.height()>800); // Desktop and enlarged detail
        socket->readAll();
        const QJsonObject message{{"content",QString::fromUtf8(verdict)}};
        const QJsonObject result=openAI ? QJsonObject{{"choices",QJsonArray{QJsonObject{{"message",message},{"finish_reason","stop"}}}}}
                                        : QJsonObject{{"done",true},{"message",message}};
        const auto body=QJsonDocument(result).toJson();
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);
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
        QVERIFY(s.preferences()->save(url,"fixture",true,true,false,false,false,true,true,false,1,false,true));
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
                QVERIFY(value.isEmpty());
                QVERIFY(msgs[3].toObject()["content"].toString().contains(QStringLiteral("已丢弃未执行")));
            } else if (round==4) {
                QCOMPARE(msgs.size(),8);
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
        verifyPoint(R"({"on_target":true})",true);
        const QString typeArgs=R"({"steps":[{"action":"type","text":"Example"}]})";
        const QJsonObject typeFn{{"name","desktop"},{"arguments",typeArgs}};
        const QJsonObject typeCall{{"id","id2"},{"type","function"},{"function",typeFn}};
        const QJsonObject typeMessage{{"role","assistant"},{"tool_calls",QJsonArray{typeCall}}};
        const QJsonObject typeChoice{{"message",typeMessage},{"finish_reason","tool_calls"}};
        exchange(QJsonDocument(QJsonObject{{"choices",QJsonArray{typeChoice}}}).toJson(),2,false);
        exchange(R"({"choices":[{"message":{"role":"assistant","content":"verified"},"finish_reason":"stop"}]})",4,false);
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),"verified");
        QCOMPARE(value,"Example");
        QCOMPARE(fullShots,3);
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
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false,false,1,false,true));
        Preferences persisted;
        QVERIFY(persisted.profile().primary);
        s.ask(QStringLiteral("在右边的空框里写个问候"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"space":"pixels","actions":[{"action":"move","x":600,"y":400},{"action":"click","x":820,"y":400},{"action":"press","text":"Ctrl+A"},{"action":"type","text":"Hi🙂"}]})", "primary display");
        respond(R"({"action":"click","screenshotId":"s2","x":820,"y":400})",QStringLiteral("已丢弃未执行").toUtf8());
        verifyPoint();
        respond(R"({"action":"press","text":"Ctrl+A"})","Screenshot s3");
        respond(R"({"action":"type","text":"Hi🙂"})","Screenshot s4");
        respond(R"({"action":"answer","text":"verified"})",QStringLiteral("已读回新增文字").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(mouse,QPoint(820,400));
        QCOMPARE(active.window,hug::second);
        QCOMPARE(events.size(),5);
        QCOMPARE(events[0].kind,hug::Kind::Click);
        QCOMPARE(events[1].text,QString("ctrl+a"));
        QCOMPARE(events.last().text,QStringLiteral("🙂"));
        QCOMPARE(hug::grants,0);
        QCOMPARE(shots.load(),7); // Five observations plus pre-move and post-hover checks.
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
    void redirectedFocusAndEditor() {
        using namespace hug;
        screen::reset();
        selected=first;
        formPage=true;
        const auto cleanup=qScopeGuard([]{formPage=false; screen::reset();});
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("Fill out the inventory form");
        respond(R"({"steps":[{"action":"click","id":101,"target":"edit"}]})","sharing an immediate parent");
        respond(R"({"steps":[{"action":"type","text":"wrong"}]})","focus: current id 203");
        respond(R"({"steps":[{"action":"click","x":250,"y":752}]})",QStringLiteral("实际焦点在另一个输入框").toUtf8());
        respond(R"({"steps":[{"action":"type","text":"OK","screenshotId":"s4"}]})","focus: current id 403");
        respond("checked",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(screen::events.size(),4);
        QCOMPARE(screen::events.at(1).point,QPoint(300,601));
        QCOMPARE(screen::value,"OK");
    }
    void boundControlVeto() {
        using namespace hug;
        screen::reset();
        selected=first;
        adjacentButtons=true;
        const auto cleanup=qScopeGuard([]{adjacentButtons=false; screen::reset();});
        screen::pointLabel="Jump";
        screen::clickable=false;
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true,false,1,true,true));
        s.ask("Stay on this item");
        respond(R"({"steps":[{"action":"click","id":101}]})","Screenshot s1");
        verifyPoint(R"({"on_target":false})");
        respond("stopped",QStringLiteral("落点复核未通过").toUtf8());
        QTRY_VERIFY(!s.active());
        QVERIFY(screen::events.isEmpty() && screen::pathPoints.isEmpty());
    }
    void followUpApproval() {
        using namespace hug;
        screen::reset();
        int launches=0;
        Preview preview;
        Session s(&preview,{},[&](OfficeTool,const QString &name){++launches;return name=="SampleApp";});
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false));
        s.ask("Check SampleApp");
        respond(R"({"action":"answer","text":"ready"})","SampleApp",false);
        QTRY_VERIFY(!s.active());
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("continue the last task");
        respond(R"({"steps":[{"action":"open","text":"SampleApp"}]})","continue the last task");
        QTRY_VERIFY(s.awaitingApproval());
        QVERIFY(s.status().contains("SampleApp"));
        QCOMPARE(launches,0);
        QTest::qWait(480);
        s.confirm();
        respond("checked","SampleApp");
        QTRY_VERIFY(!s.active());
        QCOMPARE(launches,1);
        QVERIFY(s.preferences()->save(url,"another-model",true,true,false,false,false,true,true));
        s.ask("check again");
        respond(R"({"steps":[{"action":"open","text":"SampleApp"}]})","check again");
        respond("stopped",QStringLiteral("未启动").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(launches,1);
        QVERIFY(screen::events.isEmpty());
    }
    void temporaryObstruction() {
        using namespace hug;
        selected=first;
        pointerActions.clear();
        const auto cleanup=qScopeGuard([]{coveredChecks=0; pointerActions.clear();});
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false));
        for (int count:{3,100}) {
            coveredChecks=count;
            s.ask("inspect this page");
            respond(R"({"action":"observe"})","latest_user_request",false);
            respond(R"({"action":"scroll","x":500,"y":500,"dy":2})","inspect this page");
            if (count==3) {
                respond(R"({"action":"answer","text":"checked"})",QStringLiteral("遮挡已消失").toUtf8());
                QTRY_VERIFY(!s.active());
            } else {
                QTRY_VERIFY(s.paused());
                QVERIFY(s.status().contains(QStringLiteral("仍被遮挡")));
                s.cancel();
            }
            QVERIFY(pointerActions.isEmpty());
        }
    }
    void sameDocumentNavigation() {
        using namespace hug;
        selected=first;
        const auto cleanup=qScopeGuard([]{browserTitle.clear(); documentId="doc"; pointerActions.clear();});
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false));
        for (bool changed:{false,true}) {
            pointerActions.clear();
            browserTitle="Article - Edge";
            s.ask("inspect this article");
            respond(R"({"action":"observe"})","latest_user_request",false);
            respond(R"({"action":"click","x":500,"y":500})","inspect this article");
            QTRY_COMPARE(pointerActions.size(),1);
            browserTitle="Updated - Edge";
            if (changed) documentId="another";
            if (changed) {
                QTRY_VERIFY(s.paused());
                QVERIFY(!server.hasPendingConnections());
                QVERIFY(s.status().contains(QStringLiteral("未发图")));
                s.cancel();
            } else {
                respond(R"({"action":"answer","text":"checked"})","Updated - Edge");
                QTRY_VERIFY(!s.active());
            }
            QCOMPARE(pointerActions.size(),1);
        }
    }
    void browserPageConsent() {
        hug::screen::reset();
        hug::browserTitle="ExamplePortal - Search - Microsoft Edge";
        const auto reset=qScopeGuard([]{hug::browserTitle.clear();});
        hug::searches=0;
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false));
        s.ask("open ExamplePortal");
        respond(R"({"action":"launch","app":"ExamplePortal"})","launch",false);
        QTRY_VERIFY(s.awaitingApproval());
        QVERIFY(s.status().contains("Microsoft Edge") && !server.hasPendingConnections());
        QCOMPARE(hug::searches,0);
        QTest::qWait(500);
        s.confirm();
        respond(R"({"action":"answer","text":"done"})","open ExamplePortal");
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),"done");
        QCOMPARE(hug::grants,0);
    }
    void timeLimitResume() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        for (bool primary:{true,false}) {
            QVERIFY(s.preferences()->save(url,"test",true,false,false,false,false,primary,primary,false,1,false,false,27));
            s.ask("review this");
            if (!primary) respond(R"({"action":"observe"})","latest_user_request",false);
            QTRY_VERIFY(server.hasPendingConnections());
            auto socket=server.nextPendingConnection();
            QTRY_VERIFY(socket->bytesAvailable()>0);
            QVERIFY(QMetaObject::invokeMethod(&s,"pauseForTimeout"));
            QVERIFY(s.paused() && s.status().contains("27"));
            QTRY_COMPARE(socket->state(),QAbstractSocket::UnconnectedState);
            s.resume();
            respond(primary?"verified":R"({"action":"answer","text":"verified"})","review this");
            QTRY_VERIFY(!s.active());
            QCOMPARE(s.status(),"verified");
            QVERIFY(events.isEmpty());
        }
    }
    void avoidOwnEntryAndCycles() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("check progress");
        pointLabel="HugLink";
        const auto a=R"({"steps":[{"action":"click","x":150,"y":200}]})";
        const auto b=R"({"steps":[{"action":"click","x":300,"y":400}]})";
        respond(a,"Screenshot s1");
        QTRY_VERIFY(server.hasPendingConnections());
        QVERIFY(events.isEmpty() && pathPoints.isEmpty());
        pointLabel.clear();
        respond(R"({"progress":{"current":"item 3"},"steps":[{"action":"click","x":150,"y":200}]})",QStringLiteral("自身入口").toUtf8());
        respond(b,"item 3");
        respond(a,"item 3");
        respond(b,"item 3");
        respond(a,"item 3");
        respond("blocked",QStringLiteral("已阻止重复循环").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),4);
        reset();
    }
    void runningOrSearch() {
        using namespace hug;
        screen::reset();
        selected=first;
        searches=confirmations=0;
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        s.ask("打开 Excel，检查画面");
        respond(R"({"action":"launch","app":"Excel"})","launch",false);
        respond(R"({"action":"answer","text":"checked"})","primary display");
        QTRY_VERIFY(!s.active());
        QCOMPARE(selected.load(),second);
        QCOMPARE(searches,0);
        s.ask("打开微信，并检查画面");
        respond(R"({"action":"observe"})","launch",false);
        respond(R"({"action":"open","app":"微信"})","Windows Search");
        respond(R"({"action":"answer","text":"verified"})",QStringLiteral("已请求打开 微信").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),"verified");
        QCOMPARE(searches,1);
        QCOMPARE(query,QStringLiteral("微信"));
        QCOMPARE(confirmations,1);
        QVERIFY(screen::events.isEmpty());
        confirmations=0;
        query.clear();
        s.ask("打开微信");
        respond(R"({"steps":[{"action":"open","app":"微信"}]})","launch",false);
        QTRY_VERIFY(!query.isEmpty());
        searchFocused=false;
        QTRY_VERIFY(!s.active());
        QCOMPARE(confirmations,0);
        QVERIFY(s.status().contains(QStringLiteral("焦点已变化")));
        searchFocused=true;
        query.clear();
        s.ask("打开微信");
        respond(R"({"action":"launch","app":"微信"})","launch",false);
        QTRY_VERIFY(!query.isEmpty());
        s.cancel();
        QTest::qWait(750);
        QCOMPARE(confirmations,0);
        QVERIFY(!server.hasPendingConnections());
    }
    void observeUnknownApplication() {
        using namespace hug;
        screen::reset();
        selected=first;
        searches=confirmations=0;
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        // The virtual driver never matches this product to any process. Even a
        // one-step office response must hand off to the full-screen agent.
        s.ask("打开ab星图，填写标题");
        respond(R"({"steps":[{"action":"open","app":"AB 星图"}]})","launch",false);
        respond(R"({"action":"wait"})",QStringLiteral("进程名未确认").toUtf8());
        QCOMPARE(query,QStringLiteral("ab星图"));
        respond(R"({"action":"open","app":"AB星图"})","1200x800");
        screen::sample=true; // the target field appears on a later observation
        respond(R"({"action":"type","text":"wrong"})",QStringLiteral("未重复启动").toUtf8());
        respond(R"({"actions":[{"action":"click","x":750,"y":500},{"action":"type","text":"stale"}]})",QStringLiteral("未提交输入").toUtf8());
        respond(R"({"action":"type","text":"ok"})",QStringLiteral("后续动作未执行").toUtf8());
        respond(R"({"action":"answer","text":"verified"})",QStringLiteral("已读回新增文字").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),"verified");
        QCOMPARE(searches,1);
        QCOMPARE(confirmations,1);
        QCOMPARE(screen::shots.load(),8); // six whole screens and two local checks
        QCOMPARE(screen::fullShots,4); // last four frames include the new field
        QCOMPARE(screen::value,"ok");
        QCOMPARE(screen::events.size(),3);
        QCOMPARE(screen::events.first().kind,Kind::Click);
        screen::reset();
    }
    void barRemainsVisible() {
        // Transparent, non-activating test HWND only. Screen and input are still
        // virtual. Count even brief hide/show cycles between model requests.
        WNDCLASSW wc{};
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpszClassName=L"HugLinkTestBar";
        wc.lpfnWndProc=[](HWND hwnd,UINT message,WPARAM w,LPARAM l)->LRESULT {
            if (message==WM_SHOWWINDOW && !w) SetWindowLongPtrW(hwnd,GWLP_USERDATA,1);
            return DefWindowProcW(hwnd,message,w,l);
        };
        QVERIFY(RegisterClassW(&wc));
        const auto bar=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED|WS_EX_TRANSPARENT,
            wc.lpszClassName,L"",WS_POPUP,650,300,200,100,nullptr,nullptr,wc.hInstance,nullptr);
        const auto cleanup=qScopeGuard([&]{ DestroyWindow(bar); UnregisterClassW(wc.lpszClassName,wc.hInstance); });
        QVERIFY(bar);
        QVERIFY(SetLayeredWindowAttributes(bar,0,0,LWA_ALPHA));
        ShowWindow(bar,SW_SHOWNOACTIVATE);
        QVERIFY(IsWindowVisible(bar));
        RECT original{};
        QVERIFY(GetWindowRect(bar,&original));
        hug::screen::reset();
        Preview preview;
        Session s(&preview);
        s.setBar(bar);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false,false,1,false,true));
        s.ask("click twice");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"click","x":100,"y":500})","primary display");
        verifyPoint();
        QTRY_VERIFY(server.hasPendingConnections());
        RECT current{};
        QVERIFY(GetWindowRect(bar,&current) && EqualRect(&original,&current));
        const QString click=R"({"space":"pixels","actions":[{"action":"click","x":750,"y":350}]})";
        respond(click,"primary display");
        QTRY_VERIFY(server.hasPendingConnections());
        // If Windows didn't support capture exclusion, a masked frame was
        // discarded and the model has to propose the click on a fresh frame.
        DWORD affinity=0;
        if (!GetWindowDisplayAffinity(bar,&affinity) || affinity!=0x11)
            respond(click,QStringLiteral("对话条已移开").toUtf8());
        verifyPoint();
        QTRY_VERIFY(server.hasPendingConnections());
        QCOMPARE(hug::screen::events.size(),2);
        QVERIFY(GetWindowRect(bar,&current) && !PtInRect(&current,{750,350}));
        QVERIFY(IsWindowVisible(bar));
        respond(R"({"action":"answer","text":"verified"})","primary display");
        QTRY_VERIFY(!s.active());
        QVERIFY(GetWindowRect(bar,&current) && EqualRect(&original,&current));
        QVERIFY(IsWindowVisible(bar));
        QCOMPARE(GetWindowLongPtrW(bar,GWLP_USERDATA),LONG_PTR(0));
        hug::screen::reset();
    }
    void primaryPatchRecovery() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        s.ask("Click the targets");
        respond(R"({"action":"observe"})","latest_user_request",false);
        changedCrops=1;
        respond(R"({"action":"click","x":100,"y":500})","primary display");
        QTRY_COMPARE(events.size(),1); // transient change cleared without another model call
        for (int i=0;i<3;++i) {
            const auto click=QString(R"({"action":"click","x":%1,"y":500})").arg(200+i*50);
            changedCrops=3;
            respond(click,QStringLiteral("已提交").toUtf8());
            QTRY_COMPARE(changedCrops,0);
            QCOMPARE(events.size(),i+1); // no click on the changed target
            respond(click,QStringLiteral("主屏目标区域已变化").toUtf8());
            QTRY_COMPARE(events.size(),i+2); // same coordinates, freshly planned
        }
        respond(R"({"action":"answer","text":"verified"})",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),"verified");
        QCOMPARE(events.size(),4);
        reset();
    }
    void primaryControlRecovery() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        const QString stale=R"({"actions":[{"action":"click","x":200,"y":500},{"action":"type","text":"obsolete"}]})";
        s.ask("Use the input after loading");
        respond(R"({"action":"observe"})","latest_user_request",false);
        unavailablePoints=1;
        respond(stale,"primary display");
        respond(R"({"action":"type","text":"wrong field"})",QStringLiteral("目标控件暂不可用").toUtf8());
        respond(R"({"action":"click","x":350,"y":500})",QStringLiteral("上次点击未执行").toUtf8());
        QTRY_COMPARE(events.size(),1);
        QCOMPARE(events.first().kind,hug::Kind::Click);
        QVERIFY(events.first().point.x()>350);
        QVERIFY(value.isEmpty());
        QTRY_VERIFY(server.hasPendingConnections());
        blockFocusOnRead=2; // The live check after approval no longer matches.
        respond(R"({"action":"type","text":"obsolete"})",QStringLiteral("已提交").toUtf8());
        respond(R"({"action":"type","text":"ok"})",QStringLiteral("输入目标已变化").toUtf8());
        respond(R"({"action":"answer","text":"verified"})",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(value,"ok");
        reset();
        // Manual mode retains its pause on the third failure before approval.
        QVERIFY(s.preferences()->save(url,"test",true,false,false,false,false,true));
        s.ask("Resume this operation");
        respond(R"({"action":"observe"})","latest_user_request",false);
        unavailablePoints=3;
        for (int i=0;i<3;++i) respond(stale,"primary display");
        QTRY_VERIFY(s.paused());
        QVERIFY(s.active() && !s.awaitingApproval() && events.isEmpty());
        const auto before=shots.load();
        s.confirm();
        QVERIFY(s.paused());
        s.resume();
        respond(R"({"action":"answer","text":"resumed"})",QStringLiteral("继续后").toUtf8());
        QTRY_VERIFY(!s.active());
        QVERIFY(shots.load()>before);
        QCOMPARE(s.status(),"resumed");
        QVERIFY(events.isEmpty());
        reset();
    }
    void fullAccessHoverRecovery() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        QVERIFY(!s.preferences()->profile().verifyClicks);
        bool prompted=false;
        connect(&s,&Session::changed,&s,[&]{prompted |= s.paused() || s.awaitingApproval();});
        s.ask("Find the correct button after loading");
        respond(R"({"action":"observe"})","latest_user_request",false);
        replaceControl=true;
        for (int i=0;i<5;++i) {
            // Simulate a different control replacing each proposed one on hover.
            const auto batch=QString(R"({"actions":[{"action":"click","x":%1,"y":500},{"action":"type","text":"stale"}]})").arg(100+100*i);
            respond(batch,"primary display");
            QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),3500);
            QVERIFY(events.isEmpty() && !prompted);
        }
        replaceControl=false;
        transientPeers=1;
        respond(R"({"action":"click","x":450,"y":500})",QStringLiteral("换用可验证的其他路径").toUtf8());
        respond(R"({"action":"answer","text":"verified"})",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(events.first().kind,hug::Kind::Click);
        QCOMPARE(transientPeers,0);
        QVERIFY(!prompted && value.isEmpty());
        reset();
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
        QTRY_VERIFY(s.paused());
        QVERIFY(s.status().contains(QStringLiteral("受保护")));
        s.resume();
        QTRY_VERIFY(s.paused());
        QCOMPARE(shots.load(),0);
        QVERIFY(!server.hasPendingConnections() && events.isEmpty());
        secret=false;
        s.resume();
        respond(R"({"action":"answer","text":"continued"})","primary display");
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),"continued");
        QVERIFY(events.isEmpty());
        s.ask("Type after loading");
        respond(R"({"action":"observe"})","latest_user_request",false);
        QTRY_VERIFY(server.hasPendingConnections());
        secret=true;
        respond(R"({"action":"type","text":"test"})","primary display");
        QTRY_VERIFY(s.paused());
        QVERIFY(events.isEmpty());
        s.cancel();
        s.resume();
        QVERIFY(!s.active());
        secret=false; changeAfterCharacter=true;
        s.ask(QStringLiteral("输入：test"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"type","text":"test"})","primary display");
        respond(R"({"action":"answer","text":"focus changed"})",QStringLiteral("正在重新观察").toUtf8());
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
        respond(R"({"action":"press","text":"ctrl+f"})","Screenshot s2");
        respond(R"({"action":"answer","text":"done"})", "CTRL+F");
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),QString("done"));
        QCOMPARE(mouse,QPoint(1199,799));
        QCOMPARE(shots.load(),3);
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
        respond(R"({"action":"type","text":"Demo 739"})","Screenshot s2");
        QVERIFY(value.isEmpty());
        respond(R"({"action":"answer","text":"Demo 739"})",QStringLiteral("已读回新增文字").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(value,QString("Demo 739"));
        QCOMPARE(afterWrite,1);
        QCOMPARE(fullShots,3);
        QCOMPARE(s.status(),value);
        reset();
    }
    void adjacentButtonGuard() {
        using namespace hug::screen;
        reset();
        hug::adjacentButtons=true;
        hug::selected=hug::first;
        const auto clean=qScopeGuard([] { hug::adjacentButtons=false; hug::screen::reset(); });
        clickable=false;
        pointLabel="Jump";
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("Use the Jump button");
        // Wrong neighboring button. Do not jump across to it even if the label was copied.
        respond(R"({"steps":[{"action":"click","target":"Jump","x":170,"y":145},{"action":"type","text":"bad"}]})","Remove");
        QTRY_VERIFY(server.hasPendingConnections());
        QCOMPARE(mouse,QPoint(40,40));
        QVERIFY(events.isEmpty());
        // A point near the edge but inside the intended button should use its real center.
        respond(R"({"steps":[{"action":"click","screenshotId":"s2","target":"Jump","x":175,"y":116}]})",QStringLiteral("坐标落在目标控件之外").toUtf8());
        respond("verified",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(mouse,QPoint(140,115));
        QCOMPARE(events.size(),1);
        QCOMPARE(events.first().point,mouse);
    }
    void anonymousEditHint() {
        using namespace hug::screen;
        reset();
        hug::editHint=true;
        hug::selected=hug::first;
        const auto clean=qScopeGuard([]{ hug::editHint=false; hug::screen::reset(); });
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("Focus the search field");
        respond(QStringLiteral(R"json({"steps":[{"action":"click","screenshotId":"s1","target":"搜索 (215,68)"},{"action":"type","text":"stale"}]})json"),R"([101,"edit","",)");
        respond(R"({"steps":[{"action":"type","text":"wrong field"}]})",QStringLiteral("点击缺少坐标").toUtf8());
        respond(R"({"steps":[{"action":"click","id":301,"screenshotId":"s3"}]})",QStringLiteral("上次点击未执行").toUtf8());
        respond("verified",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(events.first().point,QPoint(140,115));
    }
    void visualVeto() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false,false,1,false,true));
        for (const auto &verdict:QList<QByteArray>{R"({"on_target":false})",R"({"on_target":true,"action":"click"})",R"({"on_target":"true"})"}) {
            s.ask("Click the intended row and enter text");
            respond(R"({"action":"observe"})","latest_user_request",false);
            respond(R"({"actions":[{"action":"click","x":404,"y":500},{"action":"type","text":"stale"}]})","primary display");
            verifyPoint(verdict);
            respond(R"({"action":"answer","text":"replanned"})",QStringLiteral("落点复核未通过").toUtf8());
            QTRY_VERIFY(!s.active());
            QCOMPARE(mouse,QPoint(40,40));
            QVERIFY(events.isEmpty() && value.isEmpty());
        }
    }
    void visualVetoRecovery() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true,false,1,false,true));
        Preferences persisted;
        QVERIFY(persisted.profile().verifyClicks);
        s.ask("Click the intended button");
        respond(R"({"steps":[{"action":"click","x":500,"y":500}]})","Screenshot s1");
        verifyPoint(R"({"on_target":false})");
        respond(R"({"steps":[{"action":"click","screenshotId":"s1","x":100,"y":100}]})","magnified detail");
        respond(R"({"steps":[{"action":"click","screenshotId":"s3","x":200,"y":250}]})","Screenshot s3");
        QVERIFY(events.isEmpty() && pathPoints.isEmpty());
        verifyPoint();
        respond("verified","Screenshot s4");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(events.first().point,QPoint(200,250));
        reset();
    }
    void clickValidation() {
        using namespace hug::screen;
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        auto rejected=[&](const QString &action,const QString &reason){
            s.ask("Use the visible button");
            respond(R"({"action":"observe"})","latest_user_request",false);
            respond(action,"primary display");
            respond(R"({"action":"answer","text":"replanned"})",reason.toUtf8());
            QTRY_VERIFY(!s.active());
            QCOMPARE(s.status(),"replanned");
            QVERIFY(events.isEmpty());
        };
        reset();
        clickable=false; pointLabel="Next";
        rejected(R"({"action":"click","x":200,"y":500,"target":"Play"})","控件名称与目标不符");
        QCOMPARE(mouse,QPoint(40,40));
        reset(); replaceControl=true;
        rejected(R"({"action":"double_click","x":200,"y":500})","悬停后目标控件");
        // A document refining into a list item with a large pixel change is
        // still a new-looking target and must wait for the next observation.
        reset(); clickable=false; pointLabel="Play";
        hoverRefine=true; hoverBaseBounds=QRect(140,350,200,100);
        hoverChildRole="list item"; hoverChildBounds=QRect(200,380,80,40);
        replacePixels=true;
        rejected(R"({"action":"click","x":200,"y":500})","悬停后目标控件");
        reset(); hoverFlicker=true;
        rejected(R"({"action":"click","x":200,"y":500})","悬停后目标控件");
        // Same UIA peer + two identical frames: the pixel change is hover
        // styling rather than new content.
        reset(); clickable=false; pointLabel="Play"; replacePixels=true;
        s.ask("Click after a stable large style change");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"click","x":200,"y":500})","primary display");
        respond(R"({"action":"answer","text":"done"})",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(s.status(),QString("done"));
        // A document -> list item refinement at the same point with stable
        // pixels is allowed (Chromium reports the container before hover).
        reset(); clickable=false; pointLabel="Play";
        hoverRefine=true; hoverBaseBounds=QRect(140,350,200,100);
        hoverChildRole="list item"; hoverChildBounds=QRect(200,380,80,40);
        s.ask("Click an option inside the document");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"click","x":200,"y":500})","primary display");
        respond(R"({"action":"answer","text":"done"})",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(s.status(),QString("done"));
        reset(); hoverTintSamples=3;
        s.ask("Click after a stable hover tint");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"click","x":200,"y":500})","primary display");
        respond(R"({"action":"answer","text":"done"})",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(s.status(),QString("done"));
        QVERIFY(hoverTintSamples>0);
        reset(); hoverTintSamples=1;
        s.ask("Click after a transient animation");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"click","x":200,"y":500})","primary display");
        respond(R"({"action":"answer","text":"done"})",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(hoverTintSamples,0);
        reset(); clickable=false; pointLabel="Play"; hoverTintSamples=2;
        s.ask("Click Play once");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"click","x":200,"y":500,"target":"Play"})","primary display");
        respond(R"({"actions":[{"action":"click","x":204,"y":500},{"action":"type","text":"wrong"}]})",QStringLiteral("已提交").toUtf8());
        respond(R"({"action":"answer","text":"done"})",QStringLiteral("附近重复试点").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(hoverTintSamples,0);
        QCOMPARE(events.first().kind,hug::Kind::Click);
        QVERIFY(value.isEmpty());
        reset();
    }
    void repeatedFailureStops() {
        using namespace hug::screen;
        reset(); clickable=false; pointLabel="Next";
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        s.ask("Click the Play button");
        respond(R"({"action":"observe"})","latest_user_request",false);
        for (int i=0;i<6;++i)
            respond(R"({"action":"click","x":200,"y":500,"target":"Play"})","primary display");
        QTRY_VERIFY_WITH_TIMEOUT(!s.active(),5000);
        QVERIFY(s.status().contains(QStringLiteral("同一原因连续失败")));
        QVERIFY(events.isEmpty());
        reset();
    }
    void detailClickAndStalePixels() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("Inspect and click the small button");
        respond(R"({"steps":[{"action":"inspect","x":1000,"y":1000}]})","Screenshot s1");
        respond(R"({"steps":[{"action":"click","screenshotId":"s1","x":100,"y":50}]})","magnified detail");
        respond(R"({"steps":[{"action":"inspect","x":1000,"y":1000}]})","Screenshot s3");
        QVERIFY(events.isEmpty() && pathPoints.isEmpty());
        respond(R"({"steps":[{"action":"click","screenshotId":"s4","x":640,"y":400}]})","JPEG 1280x800");
        respond("verified","Screenshot s5");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(events[0].point,QPoint(880,600));
        reset();
    }
    void boundWindowScreenshots() {
        hug::selected=hug::first;
        hug::pointerActions.clear();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false));
        s.ask("Look closely at the current browser and click");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"wait"})","Screenshot s1");
        respond(R"({"action":"node","id":101})","Screenshot s2");
        respond(R"({"action":"inspect","x":900,"y":700})",QStringLiteral("控件编号不属于").toUtf8());
        respond(R"({"action":"click","screenshotId":"s4","x":440,"y":100})","JPEG 640x400");
        respond(R"({"action":"answer","text":"checked"})","Screenshot s5");
        QTRY_VERIFY(!s.active());
        QCOMPARE(hug::pointerActions.size(),1);
        QCOMPARE(hug::pointerActions[0].point,QPoint(220,50));
        QCOMPARE(hug::grants,0);
    }
    void windowNodeRefresh() {
        hug::selected=hug::first;
        hug::pointerActions.clear();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false));
        s.ask("Select the visible document");
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"node","id":101})","Budget");
        respond(R"({"action":"node","id":101})","Screenshot s2");
        respond(R"({"action":"answer","text":"finished"})",QStringLiteral("控件编号不属于").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(hug::pointerActions.size(),1);
        QCOMPARE(hug::pointerActions.first().point,QPoint(159,99));
        QCOMPARE(hug::grants,0);
    }
    void multipleControlsAndEarlyFinish() {
        using namespace hug::screen;
        reset();
        hug::optionsPage=true;
        hug::selected=hug::first;
        const auto clean=qScopeGuard([] { hug::screen::reset(); });
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false,false,1,true));
        QVERIFY(Preferences().profile().controlHints && !Preferences().profile().firstFrame);
        s.ask(QStringLiteral("请依次勾选两个选项"));
        respond(R"({"action":"observe"})","latest_user_request",false);
        respond(R"({"action":"choose","id":101})","Alpha");
        respond(QStringLiteral(R"({"action":"answer","text":"已勾选第一项"})"),QStringLiteral("选项已选中").toUtf8());
        respond(R"({"action":"choose","id":202})",QStringLiteral("结束前复核").toUtf8());
        QCOMPARE(events.size(),1);
        respond(R"({"action":"choose","id":402})",QStringLiteral("整批动作无效").toUtf8());
        respond(QStringLiteral(R"({"action":"answer","text":"已完成"})"),QStringLiteral("确认选中 2 次").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),2);
        QCOMPARE(events[1].point,hug::choices[1].center());
        QCOMPARE(hug::checkedMask.load(),3);
    }
    void nativeControlsAndScrollRecovery() {
        using namespace hug::screen;
        reset();
        hug::optionsPage=true;
        hug::selected=hug::first;
        const auto clean=qScopeGuard([] { hug::screen::reset(); });
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("Set the Beta preference");
        respond(R"({"steps":[{"action":"scroll","x":800,"y":300,"dy":2}]})","Beta");
        respond(R"({"steps":[{"action":"scroll","x":200,"y":300,"dy":2}]})",QStringLiteral("滚轮可能发往其他窗口").toUtf8());
        respond(R"({"steps":[{"action":"scroll","x":201,"y":301,"dy":3}]})",QStringLiteral("画面基本未变").toUtf8());
        respond(R"({"steps":[{"action":"choose","id":402}]})",QStringLiteral("已阻止重复滚动").toUtf8());
        respond("Verified","Set the Beta preference");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),2);
        QCOMPARE(events[0].kind,hug::Kind::Scroll);
        QCOMPARE(events[1].point,hug::choices[1].center());
        QCOMPARE(hug::checkedMask.load(),2);
    }
    void interruptedModelResponse() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("Check account settings");
        respond(R"({"steps":[{"action":"press","text":"ctrl+f"}]})","Screenshot s1");
        auto disconnectModel=[&](int serial){
            QTRY_VERIFY(server.hasPendingConnections());
            auto socket=server.nextPendingConnection();
            QTRY_VERIFY(socket->peek(512*1024).contains("Screenshot s"));
            auto matches=[&](int n){return socket->peek(512*1024).contains("Screenshot s"+QByteArray::number(n)+",");};
            // Qt may reconnect internally before reporting a headerless disconnect.
            for (int i=0;serial==3 && matches(2) && i<5;++i) {
                socket->readAll();
                socket->disconnectFromHost();
                QTRY_VERIFY(server.hasPendingConnections());
                socket=server.nextPendingConnection();
                QTRY_VERIFY(socket->peek(512*1024).contains("Screenshot s"));
            }
            QVERIFY2(matches(serial),qPrintable(s.status()));
            socket->readAll();
            // First drop the connection before HTTP headers, then truncate a 200 body.
            if (serial!=2) socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 400\r\n\r\n{\"done\":");
            socket->disconnectFromHost();
        };
        disconnectModel(2);
        disconnectModel(3);
        disconnectModel(4);
        QTRY_VERIFY(s.paused());
        QVERIFY(s.status().contains(QStringLiteral("连接中断")));
        QCOMPARE(events.size(),1);
        s.resume();
        respond("OK","Screenshot s5");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        s.ask("Check again");
        disconnectModel(6);
        QTRY_VERIFY(s.status().contains("1/2"));
        s.cancel();
        QTest::qWait(950);
        QVERIFY(!server.hasPendingConnections() && !s.active());
        QCOMPARE(events.size(),1);
        reset();
    }
    void rateLimitRequiresResume() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true));
        s.ask("Check account settings");
        respond(R"({"steps":[{"action":"press","text":"ctrl+f"}]})","Check account settings");
        QTRY_VERIFY(server.hasPendingConnections());
        auto socket=server.nextPendingConnection();
        // Closing with unread upload data can reset the connection and turn
        // the simulated 429 into a transport retry on Windows.
        auto completeRequest=[&]{
            const auto bytes=socket->peek(512*1024);
            const auto split=bytes.indexOf("\r\n\r\n");
            return split>=0 && QJsonDocument::fromJson(bytes.mid(split+4)).isObject();
        };
        QTRY_VERIFY(completeRequest());
        socket->readAll();
        socket->write("HTTP/1.1 429 Too Many Requests\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
        socket->disconnectFromHost();
        QTRY_VERIFY(s.paused());
        QVERIFY(s.status().contains("429"));
        QTest::qWait(450);
        QVERIFY(!server.hasPendingConnections());
        s.resume();
        respond("OK","Check account settings");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        reset();
    }
    void precisionAndDirectClick() {
        using namespace hug::screen;
        reset();
        const auto oldField=field;
        const auto cleanup=qScopeGuard([&]{ field=oldField; reset(); });
        sample=true;
        displaySize={2560,1440};
        field={1750,990,321,61};
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true,false,1));
        s.ask("Click the empty field");
        respond(R"({"steps":[{"action":"move","x":745,"y":704},{"action":"click","x":745,"y":704}]})","JPEG 1600x900");
        respond("done","Screenshot s2");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(pathPoints.size(),1);
        QCOMPARE(pathPoints.first(),field.center());
        QCOMPARE(events.first().point,field.center());
        s.ask("Click an exact pixel");
        respond(R"({"steps":[{"action":"click","screenshotId":"s3","x":1191,"y":632}]})","Screenshot s3");
        respond("done","Screenshot s4");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),2);
        QCOMPARE(events.last().point,QPoint(qRound(1191.*2559/1599),qRound(632.*1439/899)));
    }
    void liveDetailBeforeMovement() {
        using namespace hug::screen;
        reset();
        const auto oldField=field;
        const auto cleanup=qScopeGuard([&]{ field=oldField; reset(); });
        sample=true;
        displaySize={2560,1440};
        field={1750,990,321,61};
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true,true));
        s.ask("Click the field");
        // The first estimate is 99 px above the field. Don't move there.
        respond(R"({"steps":[{"action":"click","x":746,"y":640}]})","Screenshot s1");
        QTRY_VERIFY(server.hasPendingConnections());
        QVERIFY(events.isEmpty() && pathPoints.isEmpty());
        respond(R"({"steps":[{"action":"click","screenshotId":"s2","x":642,"y":598}]})","magnified detail");
        respond("done","Screenshot s3");
        QTRY_VERIFY(!s.active());
        QCOMPARE(events.size(),1);
        QCOMPARE(pathPoints.size(),1);
        QCOMPARE(events.first().point,field.center());
    }
    void motionAndInterruption() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false,false,0));
        s.ask("Move to the field");
        respond(R"({"action":"observe"})","latest_user_request",false);
        divertPointer=true;
        respond(R"({"space":"pixels","actions":[{"action":"move","x":1020,"y":680},{"action":"click","x":1020,"y":680}]})","primary display");
        QTRY_VERIFY(s.paused());
        QCOMPARE(pathPoints.size(),1);
        QVERIFY(pathPoints.first()!=QPoint(1020,680));
        QVERIFY(events.isEmpty());
        divertPointer=false;
        s.resume();
        QTest::qWait(120);
        s.setProperty("simulateTakeover",true);
        QTest::qWait(155);
        QVERIFY(!server.hasPendingConnections());
        respond(R"({"action":"answer","text":"ok"})",QStringLiteral("继续后").toUtf8());
        QTRY_VERIFY(!s.active());
        QVERIFY(events.isEmpty());
        reset();
    }
    void freshPictureBeforeNextIntent() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        s.ask("Fill the field");
        respond(R"({"action":"observe"})","latest_user_request",false);
        QTRY_VERIFY(server.hasPendingConnections());
        const auto original=active;
        active={hug::second,hug::second,2};
        QTest::qWait(260);
        active=original;
        respond(R"({"action":"type","text":"old"})","primary display");
        respond(R"({"actions":[{"action":"type","text":"Hi"},{"action":"press","text":"enter"}]})",QStringLiteral("已丢弃旧回复").toUtf8());
        respond(R"({"action":"answer","text":"ok"})",QStringLiteral("已读回新增文字").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(value,"Hi");
        for (const auto &event:events) QCOMPARE(event.kind,hug::Kind::Type);
        reset();
    }
    void liveChangesAndStaleResponse() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,false,true));
        QVERIFY(Preferences().profile().liveScreen);
        s.ask("Check the screen");
        respond(R"({"action":"observe"})","latest_user_request",false);
        QTRY_VERIFY(server.hasPendingConnections());
        QVERIFY(s.screenStatus().contains(QStringLiteral("实时")));
        darkScene=true;
        QTRY_VERIFY_WITH_TIMEOUT(shots.load()>=3,1600);
        respond(R"({"action":"type","text":"stale"})","primary display");
        respond(R"({"action":"wait"})",QStringLiteral("已丢弃旧回复").toUtf8());
        QVERIFY(events.isEmpty());
        QTest::qWait(550);
        QVERIFY(!server.hasPendingConnections());
        darkScene=false;
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),1500);
        respond(R"({"action":"scroll","x":200,"y":300,"dy":2})",QStringLiteral("已等待").toUtf8());
        QTRY_COMPARE(events.size(),1);
        darkScene=true;
        respond(R"({"action":"answer","text":"fresh"})",QStringLiteral("已提交").toUtf8());
        QTRY_VERIFY(!s.active());
        QCOMPARE(s.status(),"fresh");
        QCOMPARE(events.first().kind,hug::Kind::Scroll);
        QVERIFY(value.isEmpty());
        reset();
    }
    void livePauseResumeAndProtectedFocus() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,false,false,false,false,true,false,true));
        s.ask("Use the screen");
        respond(R"({"action":"observe"})","latest_user_request",false);
        QTRY_VERIFY(server.hasPendingConnections());
        auto pending=server.nextPendingConnection();
        QTRY_VERIFY(pending->bytesAvailable()>0);
        s.setProperty("simulateTakeover",true);
        QTRY_VERIFY(s.paused());
        QVERIFY(!s.canPause());
        QTRY_COMPARE(pending->state(),QAbstractSocket::UnconnectedState);
        const auto count=shots.load();
        QTest::qWait(450);
        QCOMPARE(shots.load(),count);
        QVERIFY(!server.hasPendingConnections());
        s.resume();
        respond(R"({"action":"type","text":"discard"})",QStringLiteral("继续后").toUtf8());
        QTRY_VERIFY(s.awaitingApproval());
        s.pause();
        s.confirm();
        QVERIFY(s.paused() && !s.awaitingApproval() && events.isEmpty());
        s.resume();
        QTRY_VERIFY(server.hasPendingConnections());
        auto next=server.nextPendingConnection();
        QTRY_VERIFY(next->bytesAvailable()>0);
        secret=true;
        QTRY_VERIFY_WITH_TIMEOUT(s.paused(),1600);
        QVERIFY(s.status().contains(QStringLiteral("受保护")));
        s.cancel();
        QVERIFY(!s.active() && s.screenStatus().isEmpty() && events.isEmpty());
        reset();
    }
    void liveTimeoutAndCancel() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true,true,true));
        s.ask("Review when ready");
        respond(R"({"steps":[{"action":"wait"}]})","Review when ready");
        QTest::qWait(700);
        QVERIFY(!server.hasPendingConnections());
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),3000);
        QVERIFY(shots.load()>=4);
        respond(R"({"steps":[{"action":"wait"}]})","Updated screen");
        QTest::qWait(275);
        s.cancel();
        QTest::qWait(250);
        const auto n=shots.load();
        QTest::qWait(2350);
        QCOMPARE(shots.load(),n);
        QVERIFY(!server.hasPendingConnections() && !s.active() && events.isEmpty());
        reset();
    }
    void snapshotDoesNotPoll() {
        using namespace hug::screen;
        reset();
        Preview preview;
        Session s(&preview);
        s.preferences()->choose(0);
        QVERIFY(s.preferences()->save(url,"test",true,true,false,false,false,true));
        QVERIFY(!Preferences().profile().liveScreen);
        s.ask("Just look");
        respond(R"({"action":"observe"})","latest_user_request",false);
        QTRY_VERIFY(server.hasPendingConnections());
        QTest::qWait(500);
        QCOMPARE(shots.load(),1);
        respond(R"({"action":"answer","text":"snapshot"})","primary display");
        QTRY_VERIFY(!s.active());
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
