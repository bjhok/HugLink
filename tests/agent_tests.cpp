#include <QtTest>
#include "core/agent/frame_gate.h"
#include "core/agent/pointer_motion.h"
#include "core/agent/progress.h"
#include "core/agent/desktop_agent.h"
#include "core/policy/screen_actions.h"
#include "core/agent/tree.h"
#include "core/policy/web.h"
#ifdef Q_OS_WIN
#include "platform/windows/input.h"
#include "platform/windows/apps.h"
#endif
#include "core/agent/office.h"
#include "core/policy/patch.h"
#include "core/policy/delegation.h"
#include "core/agent/task.h"
#include "core/policy/action.h"
#include "core/agent/provider.h"
using namespace hug;
class AgentTests : public QObject {
    Q_OBJECT
private slots:
    void recoveryBudget() {
        Task task;
        task.start();
        task.selected();
        for (int i=0;i<12;++i) {
            QVERIFY(!task.recoveryExhausted());
            QVERIFY(task.observe());
            QVERIFY(task.repair(task.ticket(),true));
        }
        QVERIFY(task.recoveryExhausted());
        task.pauseDisplay();
        QVERIFY(task.resumeDisplay());
        QVERIFY(!task.recoveryExhausted());
        QVERIFY(task.observe());
        QVERIFY(task.repair(task.ticket(),true));
        QVERIFY(task.observe());
        QVERIFY(task.propose(task.ticket(),Action{Kind::Click,{1,2}}));
        QVERIFY(task.consume(task.ticket()));
        task.inputSubmitted(task.ticket());
        QCOMPARE(task.repairCount(),0);
    }
    void roleAndFocusEvidence() {
        Node a{1,"private-A","edit","","","",{300,15,100,20},true,true};
        Node b{2,"private-B","edit","","","",{3,240,150,30},true,true};
        Node c{1,"private-C","button","Label","","",{40,50,25,25},true,true};
        a.reference=101; b.reference=102; c.reference=103;
        const auto context=Tree::relationships({a,b,c},b.runtime);
        QVERIFY(context.contains("focus: current id 102") && context.contains("[101,103]"));
        QVERIFY(!context.contains("private") && !context.contains("Label"));
        QVERIFY(Tree::relationships({a},"unlisted").isEmpty());
        Progress progress;
        Control top{a.runtime,"edit"},bottom{b.runtime,"edit"};
        const Action type{Kind::Type,{},"abc"};
        for (int swap=0;swap<2;++swap) {
            QVERIFY(progress.checkTarget({Kind::Click},top).isEmpty());
            progress.clicked({Kind::Click},top);
            QVERIFY(!progress.checkTarget(type,bottom).isEmpty());
            QVERIFY(progress.checkTarget(type,top).isEmpty());
            std::swap(top,bottom);
        }
        progress.resetView();
        QVERIFY(progress.checkTarget(type,bottom).isEmpty());
    }
    void editorHover() {
        Control before{"text-1","text"},after{"field-2","control"};
        before.label="Arbitrary UI text";
        before.screenBounds={80,48,70,16};
        after.screenBounds={60,40,160,32};
        before.ancestors={"parent"}; after.ancestors={"parent"};
        const QPoint p(91,52);
        before.parentBounds={60,30,180,72};
        QVERIFY(!before.revealsEditor(after,p));
        after.keyboardFocusable=true;
        QVERIFY(before.revealsEditor(after,p));
        before.parentBounds={0,0,1920,1080};
        QVERIFY(!before.revealsEditor(after,p));
        after.ancestors={"different"};
        QVERIFY(!before.revealsEditor(after,p));
        before.ancestors={after.id};
        after.role="edit";
        QVERIFY(before.revealsEditor(after,p));
        after.role="button";
        QVERIFY(!before.revealsEditor(after,p));
        after.role="edit"; after.blocked=true;
        QVERIFY(!before.revealsEditor(after,p));
    }
    void alternatingControls() {
        Progress p;
        QImage page(160,90,QImage::Format_RGB32);
        Control a{"view1","tab"},b{"view2","tab"};
        for (int i=0;i<4;++i) {
            page.fill(i*50*0x10101);
            const Action action{Kind::Click,{i%2?20:100,50}};
            p.observed(page,{},Evidence::Unknown);
            const auto &control=i%2?b:a;
            QVERIFY(p.checkTarget(action,control).isEmpty());
            p.clicked(action,control);
            p.observed(page,action,Evidence::Selected);
        }
        QVERIFY(!p.checkTarget({Kind::Click,{100,50}},a).isEmpty());
        QVERIFY(p.checkTarget({Kind::Click,{100,50}},Control{"unrelated","tab"}).isEmpty());
    }
    void interruptedCycle() {
        Progress p;
        QImage page(160,90,QImage::Format_RGB32);
        page.fill(Qt::white);
        p.observed(page,{},Evidence::Unknown);
        Action a{Kind::Click,{1037,111}};
        Control edit{"search","edit"};
        for (int i=0;i<3;++i) {
            QVERIFY(p.checkTarget(a,edit).isEmpty());
            p.clicked(a,edit);
            p.observed(page,a,Evidence::Focused);
            p.observed(page,Action{Kind::Click,{100+i*90,400}},Evidence::Unknown);
        }
        QVERIFY(!p.checkTarget(a,edit).isEmpty());
        QVERIFY(p.checkTarget(a,Control{"other","edit"}).isEmpty());
        p.observed(page,Action{Kind::Type},Evidence::Inserted);
        QVERIFY(p.checkTarget(a,edit).isEmpty());
    }
    void cycleAndCheckpoints() {
        Progress p;
        QImage light(160,90,QImage::Format_RGB32),dark=light;
        light.fill(Qt::white); dark.fill(Qt::black);
        Action a{Kind::Click,{607,345}}, b{Kind::Click,{1245,715}};
        p.observed(light,{},Evidence::Unknown);
        for (int i=0;i<2;++i) {
            QVERIFY(!p.cycleLength(a));
            p.observed(dark,a,Evidence::ViewChanged);
            p.observed(light,b,Evidence::ViewChanged);
            a.point+=QPoint(8,3);
        }
        QCOMPARE(p.cycleLength(a),2);
        QVERIFY(!p.cycleLength(b));
        p.observed(dark,{},Evidence::Unknown);
        QVERIFY(!p.cycleLength(a));
        p.updatePlan({{"completed","items 1-4"},{"remaining","items 5-9"}});
        p.updatePlan({{"current","item 5"}});
        p.updatePlan({{"current","bad"},{"action","open"}});
        a.targetLabel="Alpha";
        p.observed(light,a,Evidence::Selected);
        p.resetView();
        QVERIFY(!p.cycleLength(a));
        const auto summary=p.summary();
        QVERIFY(summary.contains("Alpha") && summary.contains("items 1-4") && summary.contains("item 5") && !summary.contains("bad"));
        QVERIFY(!p.review("review","Please confirm"));
        QVERIFY(p.review("review","completed"));
        QVERIFY(!p.review("review","completed"));
        Progress noisy;
        noisy.observed(light,{},Evidence::Unknown);
        for (int i=0;i<3;++i) {
            QVERIFY(!noisy.cycleLength(a));
            noisy.observed(dark,a,Evidence::ViewChanged);
            { QPainter paint(&light); paint.fillRect(i*10,0,8,8,Qt::black); }
            noisy.observed(light,b,Evidence::ViewChanged);
        }
        QCOMPARE(noisy.cycleLength(a),2);
    }
    void downloadMetadata() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadWatch watch;
        watch.initialized=true;
        watch.begin(dir.path(),"test");
        for (const auto name:{"ticket.pdf","ticket (1).pdf","unfinished.crdownload"}) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write("ok"),2);
        }
        watch.observe("ticket.pdf",{});
        QVERIFY(watch.feedback.contains(QStringLiteral("未稳定 2")));
        watch.observe("ticket.pdf",{});
        QVERIFY(watch.feedback.contains(QStringLiteral("相符 2")));
        QVERIFY(watch.feedback.contains(QStringLiteral("重名副本 1")));
        QVERIFY(!watch.feedback.contains("ticket.pdf"));
    }
    void coveredRow() {
        Control child{"text","text"};
        child.screenBounds={910,100,85,19};
        const QRect row(146,80,1613,48);
        const QPoint point(952,103);
        child.label="option";
        QVERIFY(!child.childOf("row","B option",row,point));
        child.ancestors={"row"};
        QVERIFY(child.childOf("row","B option",row,point));
        child.label=QStringLiteral("快速智能练习");
        QVERIFY(!child.childOf("row","B option",row,point));
        QVERIFY(hugLinkEntry("HugLink"));
        QVERIFY(!hugLinkEntry("HugLinker"));
    }
    void shortcutForms() {
        const QSize size{1920,1080};
        for (const auto &form:QStringList{"ctrl+a","Control_L+a","control_r+A","alt+shift+x","CTRL+L","ctrl++"}) {
            const auto json=QJsonDocument(QJsonObject{{"action","press"},{"keys",QJsonArray{form}}}).toJson();
            const auto action=parseAction(json,size);
            QVERIFY(action && action->text==normalizeChord(form));
        }
        QCOMPARE(normalizeChord("Control_L+a"),"ctrl+a");
        QCOMPARE(normalizeChord("Shift_R+Control_L+X"),"ctrl+shift+x");
        QVERIFY(!parseAction(R"({"action":"press","keys":["ctrl+a","b"]})",size));
        QVERIFY(!parseAction(R"({"action":"press","keys":["Control_L+Alt_R+Delete"]})",size));
        QVERIFY(!parseAction(R"({"action":"press","keys":["Alt_L+tab"]})",size));
        QVERIFY(!parseAction(R"({"action":"press","keys":["Ctrl+F9"]})",size));
        QVERIFY(!parseAction(R"({"action":"press","keys":["win+r"]})",size));
        auto keys=parseAction(R"({"action":"press","keys":["j","ctrl"]})",size);
        QVERIFY(keys && keys->text=="ctrl+j");
        QVERIFY(!parseAction(R"({"action":"press","keys":["j","ctrl","z"]})",size));
        QVERIFY(!parseAction(R"({"action":"press","keys":["tab","alt"]})",size));
        QVERIFY(!parseAction(R"({"action":"press","keys":["f9"]})",size));
        const auto view=Screenshot::view(3,size,1600);
        QCOMPARE(parseScreenActions(R"({"action":"type","screenshotId":"s3","text":"ok"})",size,view.image,{},view).size(),1);
        QVERIFY(parseScreenActions(R"({"action":"type","screenshotId":"s2","text":"ok"})",size,view.image,{},view).isEmpty());
        QVERIFY(parseScreenActions(R"({"action":"type","screenshotId":"s3","text":"ok","x":1})",size,view.image,{},view).isEmpty());
        const auto crop=Screenshot::view(3,size,1600,QPoint(400,400));
        QVERIFY(parseScreenActions(R"({"action":"type","screenshotId":"s3","text":"ok"})",size,crop.image,{},crop).isEmpty());
        auto zoom=parseScreenActions(R"({"action":"press","screenshotId":"s3","text":"ctrl+-"})",size,view.image,{},view);
        QCOMPARE(zoom.size(),1);
        QVERIFY(parseScreenActions(R"({"action":"press","screenshotId":"s2","text":"ctrl+-"})",size,view.image,{},view).isEmpty());
        QCOMPARE(normalizeChord("ctrl++"),"ctrl+=");
#ifdef Q_OS_WIN
        const QRect area(QPoint{},size);
        const auto seq=inputSequence(zoom.first(),area,area);
        QCOMPARE(seq.size(),size_t(4));
        QCOMPARE(seq[1].ki.wVk,WORD(VK_OEM_MINUS));
#endif
    }
    void frameChangeGate() {
        QImage image(160,90,QImage::Format_RGB32);
        image.fill(Qt::white);
        FrameGate gate;
        gate.reset(image);
        QVERIFY(!gate.accept(image).settled);
        image.setPixelColor(1,1,Qt::black);
        QVERIFY(!gate.accept(image).settled);
        { QPainter p(&image); p.fillRect(0,0,10,10,Qt::black); }
        QVERIFY(!gate.accept(image).settled);
        const auto changed=gate.accept(image);
        QVERIFY(changed.settled && !changed.major);
        image.fill(Qt::black);
        const auto jump=gate.accept(image);
        QVERIFY(jump.major && !jump.settled);
        gate.reset(image);
        QVERIFY(!gate.accept(image).major);
    }
    void precisePointer() {
        Control c{"field","edit",false,false,QString{}};
        c.screenBounds=QRect(1650,801,321,61);
        const QSize size(2560,1440);
        QVERIFY(c.clickCenter({1815,847},size)==QPoint(1810,831));
        QVERIFY(!c.clickCenter({1810,800},size));
        QVERIFY(!c.clickCenter({1651,840},size));
        c.value="text";
        QVERIFY(!c.clickCenter({1815,847},size));
        c.role="button"; c.label="OK";
        QVERIFY(c.clickCenter({1815,847},size)==QPoint(1810,831));
        c.blocked=true;
        QVERIFY(!c.clickCenter({1815,847},size));
#ifdef Q_OS_WIN
        for (int width : {1366,1920,2560,3840,5120,6400}) {
            const QRect desktop(-1280,-200,width,1440);
            for (int x=0;x<width;++x) {
                const auto input=inputSequence({Kind::Move,{x,x%1440}},desktop,desktop);
                QCOMPARE(input.size(),size_t(1));
                QCOMPARE(int(input.front().mi.dx*width/65536),x);
                QCOMPARE(int(input.front().mi.dy*1440/65536),x%1440);
            }
        }
#endif
    }
    void timedPointerPath() {
        const auto slow=PointerMotion::plan({0,0},{600,0},PointerMotion::Deliberate,1);
        const auto normal=PointerMotion::plan({0,0},{600,0},PointerMotion::Balanced,1);
        QCOMPARE(slow.durationMs,231);
        QCOMPARE(normal.durationMs,115);
        QCOMPARE(PointerMotion::plan({0,0},{900,0},PointerMotion::Balanced,1.5).durationMs,115);
        QCOMPARE(PointerMotion::plan({0,0},{99,0},PointerMotion::Instant,1).position(0),QPoint(99,0));
        const auto diagonal=PointerMotion::plan({900,0},{0,450},PointerMotion::Balanced,1);
        QCOMPARE(diagonal.position(0),diagonal.from);
        QCOMPARE(diagonal.position(1000),diagonal.to);
        auto p=diagonal.from;
        for (int i=1;i<=diagonal.durationMs;++i) {
            const auto q=diagonal.position(i);
            QVERIFY(q.x()<=p.x() && q.y()>=p.y() && q.x()>=0 && q.y()<=450);
            QVERIFY(qAbs(900-q.x()-2*q.y())<=1);
            p=q;
        }
    }
    void localizedFrameChanges() {
        QImage image(160,90,QImage::Format_RGB32);
        image.fill(Qt::white);
        FrameGate gate;
        gate.reset(image);
        { QPainter p(&image); p.fillRect(0,0,5,4,Qt::black); }
        QVERIFY(!gate.accept(image).settled);
        QVERIFY(gate.accept(image).settled);
        gate.beginWindow();
        QVERIFY(!gate.accept(image).settled);
        { QPainter p(&image); p.fillRect(16,15,48,15,Qt::black); }
        QVERIFY(gate.accept(image).major);
        QVERIFY(!gate.accept({}).settled);
        QVERIFY(!gate.accept(image).settled);
    }
    void actionBoundaries() {
        const Action type{Kind::Type,{},"ok"};
        const Action enter{Kind::Press,{},"enter"};
        QVERIFY(!canChain(type,enter));
        QVERIFY(!canChain({Kind::Click},enter));
        QVERIFY(canChain({Kind::Click},type));
        QVERIFY(canChain({Kind::Press,{},"ctrl+a"},type));
        QVERIFY(!canChain({Kind::Scroll},type));
        QVERIFY(!validScreenActions(Actions(13,type),{400,300}));
    }
    void scrollAndCompletionGuard() {
        Progress p;
        QImage a(160,90,QImage::Format_RGB32),b=a;
        a.fill(Qt::white); b.fill(Qt::black);
        const Action down{Kind::Scroll,{50,50},{},{},3},up{Kind::Scroll,{50,50},{},{},-1};
        p.observed(a,{},Evidence::Unknown);
        p.observed(b,down,Evidence::ViewChanged);
        QVERIFY(!p.repeatedScroll(down));
        p.observed(a,up,Evidence::ViewChanged);
        QVERIFY(p.repeatedScroll(down) && !p.repeatedScroll(up));
        QVERIFY(!p.review("all entries","Please confirm"));
        QVERIFY(!p.review("read only","done"));
        QVERIFY(p.review("all entries","done"));
        QVERIFY(!p.review("all entries","done"));
        p.observed(b,Action{Kind::Click},Evidence::Selected);
        QVERIFY(!p.repeatedScroll(down));
        QCOMPARE(p.selections,1);
        Progress key;
        key.observed(a,Action{Kind::Press,{},"ctrl+f"},Evidence::Unknown);
        QVERIFY(!key.review(QStringLiteral("查看当前屏幕，然后移动光标"),"done"));
        Progress single;
        single.observed(a,Action{Kind::Click},Evidence::Unknown);
        QVERIFY(!single.review("Select both options","Please confirm"));
        QVERIFY(single.review("Select both options","Selected"));
    }
    void visibleReferences() {
        Tree tree;
        for (int i=0;i<60;++i) tree.nodes<<Node{0,"toolbar","button","Open","","",{10,10,19,19},true,true};
        tree.nodes<<Node{0,"privateA","radio","Alpha","","",{10,70,19,19},true,true,false}
                  <<Node{0,"privateB","checkbox","Beta","","",{10,100,19,19},true,true,true};
        QList<Node> listed;
        const QSize size{400,400};
        const auto hints=tree.screenHints({},size,[](QPoint){return true;},&listed,3);
        QVERIFY(hints.contains("Alpha") && !hints.contains("privateA"));
        QCOMPARE(listed.size(),48);
        auto parse=[&](QByteArray json){return parseScreenActions(json,size,size,listed);};
        QCOMPARE(parse(R"({"action":"choose","id":301})").first().point,QPoint(19,79));
        QVERIFY(parse(R"({"action":"choose","id":302})").isEmpty());
        QVERIFY(parse(R"({"action":"choose","id":201})").isEmpty());
        QVERIFY(parse(R"({"action":"choose","id":301,"x":5})").isEmpty());
        QVERIFY(parse(R"({"action":"click","id":301})").isEmpty());
        QCOMPARE(parse(R"({"action":"click","id":303})").first().point,QPoint(19,19));
    }
    void screenshotCoordinates() {
        const QSize size(3840,2160);
        const auto full=Screenshot::view(7,size,1600);
        QCOMPARE(full.image,QSize(1600,900));
        auto drag=full.pixelAction({{"action","drag"},{"screenshotId","s7"},{"x",0},{"y",0},{"toX",1599},{"toY",899}});
        QVERIFY(drag);
        QCOMPARE(drag->end,QPoint(3839,2159));
        const auto detail=Screenshot::view(8,size,1600,QPoint(3839,2159));
        QCOMPARE(detail.bounds,QRect(3200,1760,640,400));
        QJsonObject click{{"action","click"},{"x",0},{"y",0},{"screenshotId","s8"}};
        QVERIFY(!full.pixelAction(click));
        QVERIFY(detail.pixelAction(click));
        QCOMPARE(detail.pixelAction(click)->point,detail.bounds.topLeft());
        click["x"]=1280;
        QVERIFY(!detail.pixelAction(click));
        QVERIFY(parseScreenActions(R"({"action":"click","x":1,"y":1})",size,detail.image,{},detail).isEmpty());
        QVERIFY(parseScreenActions(R"({"action":"click","screenshotId":"s7","x":1,"y":1})",size,detail.image,{},detail).isEmpty());
        // inspect works in both views: local pixels or normalized within the crop.
        auto topLeft=detail.inspection(QJsonObject{{"action","inspect"},{"screenshotId","s8"},{"x",0},{"y",0}});
        QVERIFY(topLeft && *topLeft==detail.bounds.topLeft());
        auto middle=detail.inspection(QJsonObject{{"action","inspect"},{"screenshotId","s8"},{"x",640},{"y",400}});
        QVERIFY(middle && middle->x()==detail.bounds.left()+320 && middle->y()==detail.bounds.top()+200);
        auto normalized=detail.inspection(QJsonObject{{"action","inspect"},{"x",500},{"y",500}});
        QVERIFY(normalized && detail.bounds.contains(*normalized));
        QVERIFY(!detail.inspection(QJsonObject{{"action","inspect"},{"screenshotId","s7"},{"x",0},{"y",0}}));
        QVERIFY(!detail.inspection(QJsonObject{{"action","inspect"},{"x",0},{"y",0},{"text","extra"}}));
    }
    void labeledScreenshotClicks() {
        const QSize size{2560,1440};
        const auto full=Screenshot::view(20,size,1600);
        const auto detail=Screenshot::view(21,size,1600,QPoint(800,600));
        QJsonObject click{{"action","click"},{"x",229},{"y",71},{"target","搜索"},{"screenshotId","s20"}};
        auto action=parseScreenStep(click,size,false,{},full);
        QVERIFY(action && !action->normalizedPoint);
        QCOMPARE(action->point,QPoint(366,114));
        QCOMPARE(action->targetLabel,QStringLiteral("搜索"));
        QVERIFY(!parseScreenStep(click,size,false,{},detail));
        click["screenshotId"]="s21";
        action=parseScreenStep(click,size,false,{},detail);
        QVERIFY(action && !action->normalizedPoint);
        QCOMPARE(action->point,detail.localToSource({229,71}));
        QCOMPARE(action->targetLabel,QStringLiteral("搜索"));
        click["action"]="move";
        QVERIFY(!parseScreenStep(click,size,false,{},detail));
        click["action"]="click";
        click["target"]=" ";
        QVERIFY(!parseScreenStep(click,size,false,{},detail));
        Tree tree;
        tree.nodes<<Node{0,"runtime","button","Back","","",{700,500,90,30},true,true};
        QList<Node> listed;
        tree.screenHints({},size,[](QPoint){return true;},&listed,21,detail.bounds,detail.image);
        QJsonObject byId{{"action","click"},{"id",2101},{"screenshotId","s21"},{"target","Back"}};
        action=parseScreenStep(byId,size,false,listed,detail);
        QVERIFY(action && action->reference==2101);
        QCOMPARE(action->point,listed.first().bounds.center());
        byId["target"]="Other";
        QVERIFY(!parseScreenStep(byId,size,false,listed,detail));
        byId.remove("target");
        byId["screenshotId"]="s20";
        QVERIFY(!parseScreenStep(byId,size,false,listed,detail));
        byId["screenshotId"]="s21";
        byId["x"]=1;
        QVERIFY(!parseScreenStep(byId,size,false,listed,detail));
    }
    void desktopProtocol() {
        DesktopAgent agent("帮我打开记事本",{});
        const auto deep=Provider::deepSeek();
        const auto first=QJsonDocument::fromJson(agent.request(deep,"frame one","cursor")).object();
        QVERIFY(first["stream"].toBool());
        QVERIFY(!first.contains("response_format"));
        QCOMPARE(first["tools"].toArray().first().toObject()["function"].toObject()["name"].toString(),"desktop");
        const auto invoke=[](const QString &args,const QString &id="abc",const QString &name="desktop") {
            const QJsonObject fn{{"name",name},{"arguments",args}};
            const QJsonObject call{{"type","function"},{"id",id},{"function",fn}};
            const QJsonObject msg{{"role","assistant"},{"tool_calls",QJsonArray{call}}};
            const QJsonObject out{{"message",msg},{"finish_reason","tool_calls"}};
            return QJsonDocument(QJsonObject{{"choices",QJsonArray{out}}}).toJson();
        };
        const auto open=invoke(R"({"steps":[{"action":"open","text":"记事本"},{"action":"wait"}]})");
        const QSize size(1200,800);
        auto turn=agent.receive(deep.api,open,size);
        QCOMPARE(turn.type,DesktopTurn::Open);
        QVERIFY(turn.app && *turn.app==OfficeTool::Notepad);
        QVERIFY(agent.request(deep,"image","role").isEmpty());
        agent.complete("requested");
        const auto next=agent.request(deep,"frame two","role");
        QCOMPARE(next.count("data:image/jpeg;base64,"),1);
        QVERIFY(!next.contains(QByteArray("frame one").toBase64()));
        const auto messages=QJsonDocument::fromJson(next).object()["messages"].toArray();
        QCOMPARE(messages.size(),5);
        QCOMPARE(messages[2].toObject()["role"].toString(),"assistant");
        QCOMPARE(messages[3].toObject()["tool_call_id"].toString(),"abc");
        QCOMPARE(messages[3].toObject()["content"].toString(),"requested");
        QCOMPARE(agent.receive(deep.api,open,size).type,DesktopTurn::Error);
        QCOMPARE(agent.receive(deep.api,invoke("{}","x","shell"),size).type,DesktopTurn::Error);
        const auto invalid=invoke(R"({"steps":[{"action":"move","x":20,"y":30},{"action":"click","x":1001,"y":200}]})","invalid");
        auto refused=agent.receive(deep.api,invalid,size);
        QCOMPARE(refused.type,DesktopTurn::Retry);
        QVERIFY(refused.actions.isEmpty());
        agent.complete("invalid");
        for (int i=0;i<20;++i) {
            const auto wait=invoke(R"({"steps":[{"action":"wait"}]})",QString::number(i));
            QCOMPARE(agent.receive(deep.api,wait,size).type,DesktopTurn::Wait);
            QVERIFY(agent.complete("waited"));
        }
        QVERIFY(!agent.complete("stale"));
        const auto recent=QJsonDocument::fromJson(agent.request(deep,"latest","current")).object()["messages"].toArray();
        QCOMPARE(recent.size(),2+16*3);
        QCOMPARE(recent[3].toObject()["tool_call_id"].toString(),"4");
        QCOMPARE(agent.receive(deep.api,open,size).type,DesktopTurn::Error);
        DesktopAgent mixed(QStringLiteral("打开ａｂ星图，查看一条记录"),{});
        const auto generic=invoke(R"({"steps":[{"action":"open","app":" AB 星图 "}]})","generic");
        const auto result=mixed.receive(deep.api,generic,size);
        QCOMPARE(result.type,DesktopTurn::Open);
        QCOMPARE(result.text,QStringLiteral("ab星图"));
        QCOMPARE(*result.app,OfficeTool::OpenApplication);
        const auto forbidden=invoke(R"({"steps":[{"action":"open","text":"Edge"}]})","no");
        QCOMPARE(agent.receive(deep.api,forbidden,size).type,DesktopTurn::Retry);
        agent.complete("not requested");
        const auto key=invoke(R"({"steps":[{"action":"press","text":"primary+f"}]})","key");
        const auto keyboard=agent.receive(deep.api,key,size);
        QCOMPARE(keyboard.type,DesktopTurn::Input);
        QCOMPARE(keyboard.actions.first().text,"ctrl+f");
        QVERIFY(agent.complete("typed"));
        // Detail view: inspect is allowed, missing screenshotId gets a specific reason.
        const auto detail=Screenshot::view(5,size,1600,QPoint(600,400));
        const auto detailInspect=invoke(R"({"steps":[{"action":"inspect","screenshotId":"s5","x":640,"y":400}]})","detailInspect");
        const auto inspected=agent.receive(deep.api,detailInspect,size,{},detail);
        QCOMPARE(inspected.type,DesktopTurn::Inspect);
        QVERIFY(detail.bounds.contains(inspected.inspection));
        QVERIFY(agent.complete("inspected"));
        const auto detailMissing=invoke(R"({"steps":[{"action":"click","x":10,"y":10}]})","detailMissing");
        const auto refusedDetail=agent.receive(deep.api,detailMissing,size,{},detail);
        QCOMPARE(refusedDetail.type,DesktopTurn::Retry);
        QVERIFY(refusedDetail.text.contains(QStringLiteral("局部放大图")) && refusedDetail.text.contains("s5"));
        QVERIFY(agent.complete("refused"));
        const auto wrongId=invoke(R"({"steps":[{"action":"click","screenshotId":"s9","x":10,"y":10}]})","wrongId");
        const auto refusedId=agent.receive(deep.api,wrongId,size,{},detail);
        QCOMPARE(refusedId.type,DesktopTurn::Retry);
        QVERIFY(refusedId.text.contains(QStringLiteral("screenshotId 无效")));
    }
    void fragmentedToolCall() {
        CompletionStream stream;
        const auto frame=[](QString part, bool first) {
            const QJsonObject fn{{"name",first?"desk":"top"},{"arguments",part}};
            QJsonObject call{{"index",0},{"function",fn}};
            if (first) call["id"]="t1";
            const QJsonObject delta{{"tool_calls",QJsonArray{call}}};
            const QJsonObject obj{{"choices",QJsonArray{QJsonObject{{"delta",delta}}}}};
            return "data: "+QJsonDocument(obj).toJson(QJsonDocument::Compact)+"\r\n\r\n";
        };
        const auto wire=frame("{\"steps\":[{\"action\":\"type\",",true)+frame("\"text\":\"春天\"}]}",false);
        for (char c:wire) QVERIFY(stream.feed(QByteArray(1,c)));
        QVERIFY(stream.result().isEmpty());
        auto cut=stream;
        QVERIFY(!cut.feed("data: [DONE]\n\n"));
        QVERIFY(cut.result().isEmpty());
        auto wrong=stream;
        QVERIFY(!wrong.feed("data: {\"choices\":[{\"finish_reason\":\"stop\"}]}\n\n"));
        QVERIFY(stream.feed("data: {\"choices\":[{\"finish_reason\":\"tool_calls\"}]}\n\ndata: [DONE]\n\n"));
        DesktopAgent agent("写",{});
        const auto turn=agent.receive(Api::DeepSeek,stream.result(),{100,100});
        QCOMPARE(turn.type,DesktopTurn::Input);
        QCOMPARE(turn.actions.first().text,QStringLiteral("春天"));
        CompletionStream mixed;
        QVERIFY(mixed.feed("data: {\"id\":\"a\",\"choices\":[{\"delta\":{\"content\":\"hello\"}}]}\n\n"));
        QCOMPARE(mixed.partial(),"hello");
        QVERIFY(!mixed.feed("data: {\"id\":\"b\",\"choices\":[{\"finish_reason\":\"stop\"}]}\n\n"));
        QVERIFY(mixed.result().isEmpty());
    }
    void primaryActions() {
        const QSize size(1921,1081);
        auto actions=parseScreenActions(R"({"actions":[{"action":"move","x":500,"y":500},{"action":"press","text":"Ctrl+F"}]})",size);
        QCOMPARE(actions.size(),2);
        QCOMPARE(actions[0].point,QPoint(960,540));
        QVERIFY(parseScreenActions(R"({"actions":[{"action":"click","x":500,"y":0},{"action":"press","text":"win+r"}]})",size).isEmpty());
        QVERIFY(parseScreenActions(R"({"action":"node","id":1})",size).isEmpty());
        QVERIFY(parseScreenActions(R"({"action":"click","x":1,"y":1,"confirmed":true})",size).isEmpty());
        QVERIFY(!validScreenActions({{Kind::Click,{100,100}},{Kind::Click,{1921,200}}},size));
        QVERIFY(validScreenActions(Actions(9,Action{Kind::Move,{2,2}}),size));
    }
    void modelPermissions() {
        Control safe{"id","edit",false,true,QString{}};
        QVERIFY(automaticInput({Kind::Press,{},"ctrl+f"},safe));
        QVERIFY(automaticInput({Kind::Click,{10,10}},safe));
        QVERIFY(!automaticInput({Kind::Press,{},"enter"},safe));
        QVERIFY(!automaticInput({Kind::Press,{},"ctrl+v"},safe));
        safe.blocked=true;
        QVERIFY(!automaticInput({Kind::Press,{},"ctrl+f"},safe));
    }
    void pixelBatch() {
        const QSize size(2560,1440);
        auto actions=parseScreenActions(R"({"space":"pixels","actions":[{"action":"click","x":2432,"y":1250},{"action":"type","text":"ok"}]})",size);
        QCOMPARE(actions.size(),2);
        QCOMPARE(actions.first().point,QPoint(2432,1250));
        const QSize thumbnail(1600,900);
        auto physical=parseScreenActions(R"({"space":"pixels","actions":[{"action":"click","x":800,"y":450},{"action":"click","x":2432,"y":1250}]})",size,thumbnail);
        QCOMPARE(physical.size(),2);
        QCOMPARE(physical.first().point,QPoint(800,450));
        QCOMPARE(physical.last().point,QPoint(2432,1250));
        auto image=parseScreenActions(R"({"space":"image_pixels","actions":[{"action":"drag","x":0,"y":0,"toX":1599,"toY":899}]})",size,thumbnail);
        QCOMPARE(image.size(),1);
        QCOMPARE(image.first().end,QPoint(2559,1439));
        QVERIFY(parseScreenActions(R"({"space":"image_pixels","actions":[{"action":"click","x":1600,"y":200}]})",size,thumbnail).isEmpty());
        auto named=parseScreenActions(R"({"action":"click","x":500,"y":500,"target":"Play"})",size,thumbnail);
        QCOMPARE(named.size(),1);
        QCOMPARE(named.first().targetLabel,"Play");
        QVERIFY(parseScreenActions(R"({"action":"move","x":1,"y":1,"target":"Play"})",size).isEmpty());
        QVERIFY(parseScreenActions(R"({"space":"pixels","actions":[{"action":"click","x":2560,"y":0}]})",size).isEmpty());
        QVERIFY(parseScreenActions(R"({"space":"pixels","action":"click","x":1,"y":2})",size).isEmpty());
    }
    void visibleControlHints() {
        Tree tree;
        tree.nodes << Node{0,"privateId","button","Open","privateAutomationId","",{0,0,11,11},true,true}
                   << Node{0,"b","button","covered","","",{200,0,10,10},true,true}
                   << Node{0,"c","link","www.example.com","","",{10,0,10,10},true,true}
                   << Node{0,"d","button","验证码 112233","","",{20,0,10,10},true,true}
                   << Node{0,"e","document","secret document","","",{30,0,10,10},true,true};
        const auto result=tree.screenHints({95,45},{1001,501},[](QPoint p){return p.x()<200;});
        QVERIFY(result.contains("Open"));
        QVERIFY(result.contains("100,100"));
        QVERIFY(!result.contains("private") && !result.contains("covered") && !result.contains("www.") && !result.contains("112233"));
    }
    void treeQueries() {
        Tree tree;
        tree.nodes << Node{0,"r","window","Example"} << Node{1,"i","button","Search results","btn", "", {0,0,10,10}, true,true}
                   << Node{1,"j","link","Search","news","",{10,10,40,40},true,true} << Node{2,"k","text","private"};
        QCOMPARE(tree.search("SEARCH"), QList<int>({3,2}));
        QCOMPARE(tree.search("btn"), QList<int>({2}));
        QVERIFY(!tree.at(0) && !tree.at(5) && !tree.at(4)->clickable());
        QVERIFY(!tree.summary().contains("private"));
        QCOMPARE(QJsonDocument::fromJson(tree.summary("news").toUtf8()).object().value("nodes").toArray().size(),1);
    }
    void repairAndSwitch() {
        Task task;
        task.start(); task.selected(); QVERIFY(task.observe());
        const auto id = task.ticket();
        QVERIFY(!task.propose(id, {Kind::Switch}));
        QVERIFY(task.redirect(id));
        QVERIFY(!task.thinking(id) && !task.redirect(id));
        task.selected(); QVERIFY(task.observe());
        const auto old = task.ticket();
        QVERIFY(task.propose(old, {Kind::Press, {}, "ctrl+c"}));
        QVERIFY(task.repair(old));
        QVERIFY(!task.repair(old));
        QVERIFY(task.observe() && task.repair(task.ticket()));
        QVERIFY(task.observe() && !task.repair(task.ticket()));
        task.stop();
        QVERIFY(!task.repair(task.ticket()));
    }
    void automaticRecovery() {
        Task task;
        task.start(); task.selected();
        for (int i=1;i<=12;++i) {
            QVERIFY(task.observe());
            const auto id=task.ticket();
            QVERIFY(task.propose(id,{Kind::Click,{20,30}}));
            QVERIFY(task.repair(id,true));
            QVERIFY(!task.consume(id));
            QCOMPARE(task.repairCount(),i);
            QVERIFY(task.recoveryDelayMs()>=350 && task.recoveryDelayMs()<=2000);
        }
        QVERIFY(task.observe());
        const auto fresh=task.ticket();
        QVERIFY(task.propose(fresh,{Kind::Click,{100,100}}));
        QVERIFY(task.consume(fresh));
        task.inputSubmitted(fresh);
        QCOMPARE(task.repairCount(),0);
        QCOMPARE(task.recoveryDelayMs(),350);
    }
    void applicationsAndWeb() {
        QVERIFY(parseOfficePlan(R"({"steps":[{"action":"open","app":"微信"}]})",QStringLiteral("我想用微信")));
        const auto product=authorizedApp("星空Studio","打开星空 Studio 看一看");
        QVERIFY(product);
        QCOMPARE(product->name,QStringLiteral("星空 Studio"));
        QVERIFY(!authorizedApp("studio","open studiobox"));
        QVERIFY(!authorizedApp("alfa","打开其他程序"));
        QVERIFY(!authorizedApp("ＡＢ．ｅｘｅ","打开AB.exe"));
        QVERIFY(!authorizedApp("cmd","打开cmd"));
        QVERIFY(!authorizedApp("test.exe","打开test.exe"));
        QVERIFY(!authorizedApp("Edge","EdgeCase"));
#ifdef Q_OS_WIN
        QVERIFY(matchesExecutable("Weixin.exe",OfficeTool::OpenApplication,"微信"));
        QVERIFY(!matchesExecutable("chrome.exe",OfficeTool::OpenApplication,"微信"));
        QVERIFY(matchesExecutable("Code.exe",OfficeTool::Code));
        QVERIFY(matchesExecutable("CalculatorApp.exe",OfficeTool::Calculator));
        QVERIFY(matchesExecutable("mspaint.exe",OfficeTool::Paint));
        QVERIFY(matchesExecutable("firefox.exe",OfficeTool::Browser));
#endif
        QVERIFY(!authorizedApp("Chrome","Firefox"));
        QVERIFY(!authorizedApp("D:/app.exe","D:/app.exe"));
        QVERIFY(!website("file:///C:/windows") && !website("https://user@site.com") && !website("javascript:alert(1)"));
        const QByteArray web = R"({"steps":[{"action":"web","url":"https://www.example.org"}]})";
        QVERIFY(parseOfficePlan(web,"open https://www.example.org"));
        QVERIFY(!parseOfficePlan(web,"open https://www.example.org.bad"));
        QVERIFY(!parseWindowExport(web));
        QVERIFY(!parseWindowExport(R"({"steps":[{"action":"open","app":"word"}]})"));
        QVERIFY(parseWindowExport(R"({"steps":[{"action":"word","title":"title","text":"test"}]})"));
    }
    void extendedActions() {
        const QSize size(1001,501);
        QVERIFY(!parseAction(R"({"action":"press","text":"win+r"})",size));
        QVERIFY(!parseAction(R"({"action":"scroll","x":1,"y":1,"dy":11})",size));
        QVERIFY(!parseAction(R"({"action":"drag","x":1,"y":1,"toX":1001,"toY":1})",size));
        QVERIFY(!parseAction(R"({"action":"switch","id":3})",size));
        auto sw = parseAction(R"({"action":"switch","id":2,"note":"cost: 73"})",size);
        QVERIFY(sw && sw->amount == 2 && sw->text == "cost: 73");
        auto drag = parseAction(R"({"action":"drag","x":0,"y":0,"toX":1000,"toY":1000})",size);
        QVERIFY(drag && drag->end == QPoint(1000,500));
#ifdef Q_OS_WIN
        const QRect area(-500,0,1001,501), desktop(-500,0,1920,1080);
        const auto events = inputSequence(*drag, area, desktop);
        QVERIFY(events.size()>5);
        QCOMPARE(events[1].mi.dwFlags,DWORD(MOUSEEVENTF_LEFTDOWN));
        QCOMPARE(events.back().mi.dwFlags,DWORD(MOUSEEVENTF_LEFTUP));
        auto wheel = inputSequence({Kind::Scroll,{0,0},{},{},3},area,desktop);
        QCOMPARE(wheel.size(),size_t(2));
        QCOMPARE(int(wheel[1].mi.mouseData),-3*WHEEL_DELTA);
        for (const auto &key : QStringList{"ctrl+f","shift+ctrl+p","alt+left","F12","space","shift+delete","ctrl+alt+7"}) {
            const auto chord = inputSequence({Kind::Press,{},key},area,desktop);
            QVERIFY(!chord.empty());
            for (size_t n=0; n<chord.size()/2; ++n) {
                QCOMPARE(chord[n].ki.wVk,chord[chord.size()-1-n].ki.wVk);
                QVERIFY(chord[chord.size()-1-n].ki.dwFlags & KEYEVENTF_KEYUP);
            }
        }
#endif
    }
    void unicodeKeyboard() {
        const auto input=QString(180,QChar('x'))+QStringLiteral("你好🙂");
        const auto cmd=parseAction(QJsonDocument(QJsonObject{{"action","type"},{"text",input}}).toJson(),{300,200});
        QVERIFY(cmd && cmd->kind==Kind::Type && cmd->text==input);
        QVERIFY(!validInputText(QStringLiteral("abc\nEnter")));
        QVERIFY(!validInputText(QString(1,QChar(0xd800))));
#ifdef Q_OS_WIN
        const auto keys=inputSequence(*cmd,{0,0,300,200},{0,0,800,600});
        QCOMPARE(keys.size(),size_t(2*input.size()));
        for (qsizetype i=0;i<input.size();++i) {
            QCOMPARE(keys[2*i].ki.wScan,input[i].unicode());
            QCOMPARE(keys[2*i+1].ki.dwFlags,DWORD(KEYEVENTF_UNICODE|KEYEVENTF_KEYUP));
        }
#endif
    }
    void genericDesktopInput() {
        Control editor{"field","document",false,true,QString{}};
        Action type{Kind::Type,{},"hello"};
        QVERIFY(automaticInput(type,editor));
        editor.value="existing";
        QVERIFY(!automaticInput(type,editor));
        editor.blocked=true;
        QVERIFY(!automaticInput(type,editor));
        QCOMPARE(normalizeChord("Shift + Ctrl + P"),QString("ctrl+shift+p"));
        for (const auto invalid:{"ctrl+ctrl+f","alt+tab","F8","f9","ctrl+alt+delete","x+y","win+r","ctrl++x","F25"})
            QVERIFY(normalizeChord(invalid).isEmpty());
        auto move=parseAction(R"({"action":"move","x":100,"y":80})",{1001,1001});
        auto twice=parseAction(R"({"action":"double_click","x":25,"y":40})",{1001,1001});
        auto right=parseAction(R"({"action":"right_click","x":25,"y":40})",{1001,1001});
        QVERIFY(move && twice && right);
        const auto model=parseAction(R"({"action":"move","x":500,"y":1000})",{301,101});
        QVERIFY(model && model->kind==Kind::Move && model->point==QPoint(150,100));
#ifdef Q_OS_WIN
        const QRect client(20,30,300,200), desktop(0,0,1920,1080);
        const auto events=inputSequence(*move,client,desktop);
        QCOMPARE(events.size(),size_t(1));
        QVERIFY(events[0].mi.dwFlags&MOUSEEVENTF_MOVE);
        const auto r=inputSequence(*right,client,desktop);
        QCOMPARE(r.size(),size_t(3));
        QCOMPARE(r[1].mi.dwFlags,DWORD(MOUSEEVENTF_RIGHTDOWN));
        QCOMPARE(r[2].mi.dwFlags,DWORD(MOUSEEVENTF_RIGHTUP));
        const auto d=inputSequence(*twice,client,desktop);
        QCOMPARE(d.size(),size_t(5));
        for (int i:{1,3}) {
            QCOMPARE(d[i].mi.dwFlags,DWORD(MOUSEEVENTF_LEFTDOWN));
            QCOMPARE(d[i+1].mi.dwFlags,DWORD(MOUSEEVENTF_LEFTUP));
        }
#endif
    }
    void plannerEnvelope() {
        const auto request=Provider::deepSeek().planRequest(QStringLiteral("点击 300,200"),"history",true,true);
        const auto messages=QJsonDocument::fromJson(request).object()["messages"].toArray();
        QCOMPARE(messages.size(),2);
        QVERIFY(messages.first().toObject()["content"].toString().contains("observe"));
        const auto user=QJsonDocument::fromJson(messages.last().toObject()["content"].toString().toUtf8()).object();
        QCOMPARE(user["latest_user_request"].toString(),QStringLiteral("点击 300,200"));
        QCOMPARE(user["context"].toString(),QString("history"));
    }
    void officeFormats() {
        auto plan = parseOfficePlan(R"({"steps":[{"action":"word","title":"会议 & <测试>","text":"第一段\n第二段：A&B <C>"},{"action":"excel","title":"进度","rows":[["编号","金额","备注"],["001",125.5,"=1+2"]]}]})");
        QVERIFY(plan && plan->size() == 2);
        QTemporaryDir scope;
        QVERIFY(scope.isValid());
        const auto dir = qEnvironmentVariable("HUGLINK_TEST_SAMPLES", scope.path());
        for (const auto &step : *plan) {
            const auto path = saveNewDocument(dir, step);
            QVERIFY(!path.isEmpty());
            QVERIFY(path.endsWith(step.extension()));
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto data = file.readAll();
            QVERIFY(data.startsWith("PK"));
            QVERIFY(data.contains("[Content_Types].xml"));
            QVERIFY(data.contains(step.tool == OfficeTool::Word ? "word/document.xml" : "xl/worksheets/sheet1.xml"));
        }
        QVERIFY(!parseOfficePlan(R"({"steps":[{"action":"word","title":"a","text":"a\u0001b"}]})"));
        QVERIFY(!parseOfficePlan(R"({"steps":[{"action":"excel","title":"a","rows":[["x"],[null]]}]})"));
        QVERIFY(!parseOfficePlan(R"({"steps":[{"action":"excel","title":"a","rows":[[1,2],[1]]}]})"));
    }
    void officePlans() {
        QVERIFY(!parseOfficePlan(R"({"steps":[{"action":"open","app":"calculator"},{"action":"shell"}]})"));
        QVERIFY(!parseOfficePlan(R"({"steps":[{"action":"open","app":"cmd"}]})"));
        QVERIFY(!parseOfficePlan(R"({"steps":[{"action":"text","title":"a","text":"b","path":"file"}]})"));
        QVERIFY(!parseOfficePlan(R"({"steps":[{"action":"table","title":"a","rows":[[1],[1,2]]}]})"));
        auto plan = parseOfficePlan(R"({"steps":[{"action":"text","title":"../../test","text":"ok"},{"action":"table","title":"a","rows":[["=1+2",2]]}]})");
        QVERIFY(plan && plan->size() == 2);
        QVERIFY(plan->last().bytes.contains("'=1+2"));
        QTemporaryDir dir;
        const auto first = saveNewDocument(dir.path(), plan->first());
        QVERIFY(!first.isEmpty());
        QCOMPARE(QFileInfo(first).absolutePath(), dir.path());
        const auto second = saveNewDocument(dir.path(), plan->first());
        QVERIFY(!second.isEmpty() && first != second);
        QFile stored(first);
        QVERIFY(stored.open(QIODevice::ReadOnly));
        QCOMPARE(stored.readAll(), QByteArray("ok"));
    }
    void officeCancel() {
        Task task;
        task.plan();
        auto id = task.ticket();
        task.stop();
        QVERIFY(!task.beginRun(id));
        task.plan();
        QVERIFY(!task.beginRun(id));
        id = task.ticket();
        QVERIFY(task.beginRun(id));
        QVERIFY(!task.beginRun(id));
        task.stop();
        QVERIFY(!task.running(id));
        auto body = Provider::deepSeek().planRequest(QStringLiteral("测试"),{},true,false);
        QVERIFY(!body.contains("image_url"));
        QVERIFY(!body.contains("base64"));
    }
    void textReadback() {
        Control old{"editor:1", "edit", false, true, QStringLiteral("甲乙")};
        auto now = old;
        const Action type{Kind::Type, {}, QStringLiteral("标题")};
        now.value = QStringLiteral("甲标题乙");
        QVERIFY(verify(type, old, now) == Evidence::Inserted);
        QVERIFY(!old.stable(now));
        now.id = "editor:2";
        QVERIFY(verify(type, old, now) == Evidence::Unknown);
        now.id = old.id;
        now.blocked = true;
        QVERIFY(verify(type, old, now) == Evidence::Unknown);
        now.blocked = false;
        now.value = QStringLiteral("甲标题丙");
        QVERIFY(verify(type, old, now) == Evidence::Unknown);
        now.value.reset();
        QVERIFY(verify(type, old, now) == Evidence::Unknown);
    }
    void controlEffects() {
        const Action click{Kind::Click, {10,10}, {}};
        Control before{"1", "button"};
        auto after = before;
        after.focused = true;
        QVERIFY(verify(click, before, after) == Evidence::Unknown);
        before.role = after.role = "edit";
        QVERIFY(verify(click, before, after) == Evidence::Focused);
        before.role = after.role = "checkbox";
        before.toggle = 0;
        after.toggle = 1;
        QVERIFY(verify(click, before, after) == Evidence::Toggled);
        before.toggle = 1;
        before.selected = false;
        after.selected = true;
        QVERIFY(verify(click, before, after) == Evidence::Selected);
    }
    void continuousBudget() {
        struct Driver {
            bool current() const { return true; }
            bool submit(const Action &) { return true; }
        } driver;
        Task task;
        task.start();
        task.selected();
        for (int i=1; i<=20; ++i) {
            QVERIFY(task.observe());
            QCOMPARE(task.round(), i);
            const auto id = task.ticket();
            QVERIFY(task.propose(id, {Kind::Click, {i,1}, {}}));
            QVERIFY(task.approve(id, driver));
            QVERIFY(!task.review(id-1, Evidence::Focused, true));
            QVERIFY(!task.observe());
            QCOMPARE(task.review(id, Evidence::Focused, i > 1), i > 1);
            QVERIFY(!task.review(id, Evidence::Focused, true));
        }
        QVERIFY(task.observe());
        QCOMPARE(task.round(),21);
        task.stop();
        QVERIFY(!task.observe());
        QVERIFY(task.phase() == Task::Idle);
    }
    void displayPatch() {
        QImage frame(300,200,QImage::Format_RGB32);
        frame.fill(Qt::white);
        const auto p=Patch::around(frame,{150,100});
        auto crop=p.pixels;
        QVERIFY(!p.matchesDisplay({}));
        for (int y=10;y<32;++y) crop.setPixelColor(20,y,Qt::black);
        QVERIFY(p.matchesDisplay(crop));
        crop.setPixelColor(p.center,Qt::black);
        QVERIFY(!p.matchesDisplay(crop));
        crop=p.pixels;
        for (int y=0;y<10;++y) for (int x=0;x<40;++x) crop.setPixelColor(x,y,Qt::black);
        QVERIFY(!p.matchesDisplay(crop));
        const auto edge=Patch::around(frame,{0,0});
        crop=edge.pixels;
        crop.setPixelColor(0,0,Qt::black);
        QVERIFY(!edge.matchesDisplay(crop));
    }
    void staleClick() {
        QImage screen(800, 600, QImage::Format_RGB32);
        screen.fill(Qt::white);
        auto area = Patch::around(screen, {799, 599});
        QVERIFY(area.matches(screen));
        QVERIFY(!area.matches({}));
        QVERIFY(area.marked() != area.pixels);
        screen.setPixelColor(799, 599, Qt::black);
        QVERIFY(!area.matches(screen));
    }
    void execution() {
        struct Fake {
            bool same = true;
            int inputs = 0;
            bool current() const { return same; }
            bool submit(const Action &) { ++inputs; return true; }
        } driver;
        Task task;
        task.start();
        task.selected();
        QVERIFY(task.observe());
        const auto old = task.ticket();
        const Action action{Kind::Type, {}, "a"};
        task.stop();
        QVERIFY(!task.propose(old, action));
        task.start();
        task.selected();
        QVERIFY(task.observe());
        QVERIFY(!task.propose(old, action));
        QVERIFY(task.propose(task.ticket(), action));
        driver.same = false;
        QVERIFY(!task.approve(task.ticket(), driver));
        QCOMPARE(driver.inputs, 0);
        driver.same = true;
        task.start();
        task.selected();
        QVERIFY(task.observe());
        QVERIFY(task.propose(task.ticket(), action));
        QVERIFY(!task.approve(old, driver));
        QVERIFY(task.approve(task.ticket(), driver));
        QVERIFY(!task.approve(task.ticket(), driver));
        QCOMPARE(driver.inputs, 1);
        QVERIFY(!task.observe());
        QVERIFY(!task.review(task.ticket(), Evidence::Unknown, true));
        QVERIFY(task.observe());
        QVERIFY(task.propose(task.ticket(), action));
        task.stop();
        QVERIFY(!task.approve(task.ticket(), driver));
        QCOMPARE(driver.inputs, 1);
    }
    void rejectInvalid() {
        for (auto raw : {R"([{"action":"done"}])", R"({"action":"shell"})", R"({"action":"done","text":"x"})",
                         R"({"action":"click","x":0.1,"y":500})", R"({"action":"click","x":1001,"y":0})",
                         R"({"action":"type","text":"a\nb"})", R"({"action":"type","text":"a\u202eb"})"})
            QVERIFY(!parseAction(raw, {800,600}));
    }
    void mapping() {
        const auto click = parseAction(R"({"action":"click","x":500,"y":1000})", {801,600});
        QVERIFY(click);
        QCOMPARE(click->point, QPoint(400,599));
        QVERIFY(parseAction(R"({"action":"type","text":"你好"})", {801,600}));
    }
    void destination() {
        Provider local{Api::Ollama, QUrl("http://127.0.0.1:11434/api/chat"), "model"};
        QVERIFY(local.valid());
        local.endpoint = QUrl("https://example.org/chat");
        QVERIFY(!local.valid());
        local.api = Api::OpenAI;
        QVERIFY(local.valid());
        local.endpoint.setScheme("http");
        QVERIFY(!local.valid());
    }
    void deepSeekVision() {
        auto p = Provider::deepSeek();
        QVERIFY(p.valid());
        const auto body = QJsonDocument::fromJson(p.request("task", {}, "image")).object();
        QCOMPARE(body["model"].toString(), QString("deepseek-flash"));
        QCOMPARE(body["thinking"].toObject()["type"].toString(), QString("disabled"));
        QCOMPARE(body["response_format"].toObject()["type"].toString(), QString("json_object"));
        const auto blocks = body["messages"].toArray().last().toObject()["content"].toArray();
        QCOMPARE(blocks.size(), 2);
        QCOMPARE(blocks.last().toObject()["image_url"].toObject()["url"].toString(),
                 QString("data:image/jpeg;base64,aW1hZ2U="));
        QJsonObject message{{"content", R"({"action":"done"})"}};
        QJsonObject choice{{"finish_reason", "stop"}, {"message", message}};
        const auto response = QJsonDocument(QJsonObject{{"choices", QJsonArray{choice}}}).toJson();
        auto action = parseAction(p.content(response), {640, 480});
        QVERIFY(action && action->kind == Kind::Done);
        QVERIFY(p.content(R"({"error":{"message":"invalid key"}})").isEmpty());
        p.model = "deepseek-v4-pro";
        QVERIFY(!p.valid());
        p = Provider::deepSeek();
        p.endpoint.setHost("example.com");
        QVERIFY(!p.valid());
    }
    void deepSeekModelList() {
        QVERIFY(Provider::hasDeepSeekVision(R"({"data":[{"id":"deepseek-flash","input_modalities":["text","image"]}]})"));
        QVERIFY(Provider::hasDeepSeekVision(R"({"data":[{"id":"deepseek-flash"}]})"));
        QVERIFY(!Provider::hasDeepSeekVision(R"({"data":[{"id":"deepseek-flash","input_modalities":["text"]}]})"));
        QVERIFY(!Provider::hasDeepSeekVision(R"({"data":[{"id":"deepseek-v4-pro"}]})"));
        QVERIFY(!Provider::hasDeepSeekVision("invalid"));
    }
    void qwenVision() {
        auto p = Provider::qwen();
        QVERIFY(p.valid());
        QCOMPARE(p.endpoint.toString(), QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions"));
        QCOMPARE(p.model, QStringLiteral("qwen3-vl-plus"));
        const auto body = QJsonDocument::fromJson(p.request("task", {}, "image")).object();
        QCOMPARE(body["model"].toString(), QStringLiteral("qwen3-vl-plus"));
        QCOMPARE(body["max_tokens"].toInt(), 4096);
        QVERIFY(!body.contains("thinking"));
        QVERIFY(!body.contains("response_format"));
        const auto blocks = body["messages"].toArray().last().toObject()["content"].toArray();
        QCOMPARE(blocks.size(), 2);
        QCOMPARE(blocks.first().toObject()["type"].toString(), QStringLiteral("text"));
        QCOMPARE(blocks.last().toObject()["type"].toString(), QStringLiteral("image_url"));
        QCOMPARE(blocks.last().toObject()["image_url"].toObject()["url"].toString(),
                 QStringLiteral("data:image/jpeg;base64,aW1hZ2U="));
        const auto plan = QJsonDocument::fromJson(p.planRequest("测试", {}, true, false)).object();
        QCOMPARE(plan["model"].toString(), QStringLiteral("qwen3-vl-plus"));
        QCOMPARE(plan["max_tokens"].toInt(), 4096);
        QVERIFY(!plan.contains("thinking"));
        QJsonObject message{{"content", R"({"action":"done"})"}};
        QJsonObject choice{{"finish_reason", "stop"}, {"message", message}};
        const auto response = QJsonDocument(QJsonObject{{"choices", QJsonArray{choice}}}).toJson();
        auto action = parseAction(p.content(response), {640, 480});
        QVERIFY(action && action->kind == Kind::Done);
        DesktopAgent agent("帮我打开记事本", {});
        const auto tools = QJsonDocument::fromJson(agent.request(p, "frame", "role")).object();
        QVERIFY(tools["tools"].toArray().size() > 0);
        QVERIFY(!tools["stream"].toBool());
        QVERIFY(!tools.contains("thinking"));
        const QJsonObject fn{{"name", "desktop"}, {"arguments", R"({"steps":[{"action":"wait"}]})"}};
        const QJsonObject call{{"type", "function"}, {"id", "q1"}, {"function", fn}};
        const QJsonObject callMsg{{"role", "assistant"}, {"tool_calls", QJsonArray{call}}};
        const QJsonObject toolChoice{{"message", callMsg}, {"finish_reason", "tool_calls"}};
        const auto toolResponse = QJsonDocument(QJsonObject{{"choices", QJsonArray{toolChoice}}}).toJson();
        QCOMPARE(agent.receive(p.api, toolResponse, {1200, 800}).type, DesktopTurn::Wait);
        p.model.clear();
        QVERIFY(!p.valid());
        p = Provider::qwen();
        p.endpoint.setScheme("http");
        QVERIFY(!p.valid());
    }
    void protocol() {
        Provider p{Api::Ollama, {}, "vision"};
        QVERIFY(p.request("a", {}, "image").contains("\"images\""));
        QCOMPARE(p.content(R"({"done":true,"message":{"content":"ok"}})"), QByteArray("ok"));
        p.api = Api::OpenAI;
        QVERIFY(p.request("a", {}, "image").contains("data:image/jpeg;base64,aW1hZ2U="));
        QCOMPARE(p.content(R"({"choices":[{"finish_reason":"stop","message":{"content":"ok"}}]})"), QByteArray("ok"));
        QVERIFY(p.content(R"({"choices":[{"finish_reason":"length","message":{"content":"ok"}}]})").isEmpty());
    }
};
QTEST_GUILESS_MAIN(AgentTests)
#include "agent_tests.moc"
