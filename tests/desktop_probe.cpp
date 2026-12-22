// Opt-in interactive end-to-end probe. The test controller accepts ONLY its own child process.
// No third-party window, API key, external network service, clipboard or user file is used.
#include "apps/desktop/session.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QSettings>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QElapsedTimer>
#include <QThread>
#include <cstdio>

// Exercise a modern Windows edit control with built-in Ctrl+A support.
#ifdef _MSC_VER
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace {
HWND editor{};
WNDPROC editProcedure{};
LRESULT CALLBACK verifyMouse(HWND hwnd,UINT message, WPARAM w,LPARAM l) {
    if (message==WM_LBUTTONDOWN) { puts("verified-click"); fflush(stdout); }
    if (message==WM_KEYDOWN && w=='A' && (GetKeyState(VK_CONTROL)&0x8000)) {
        puts("verified-ctrl-a"); fflush(stdout);
    }
    return CallWindowProcW(editProcedure,hwnd,message,w,l);
}
LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg==WM_SETFOCUS && editor) { SetFocus(editor); return 0; }
    if (msg==WM_CLOSE || msg==WM_TIMER) { DestroyWindow(hwnd); return 0; }
    if (msg==WM_DESTROY) { PostQuitMessage(0); return 0; }
    if (msg==WM_COMMAND && HIWORD(w)==EN_CHANGE) {
        wchar_t str[64]{};
        GetWindowTextW(editor,str,64);
        if (!wcscmp(str,L"HugLink 42")) { puts("verified-input"); fflush(stdout); }
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
int fixture() {
    auto instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance=instance;
    wc.lpfnWndProc=proc;
    wc.lpszClassName=L"HugLinkEditFixture";
    RegisterClassW(&wc);
    HWND frame=CreateWindowW(wc.lpszClassName,L"HugLink isolated editor",WS_OVERLAPPEDWINDOW,
                      40,150,400,160,nullptr,nullptr,instance,nullptr);
    editor=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_BORDER|ES_AUTOHSCROLL,10,12,300,32,frame,nullptr,instance,nullptr);
    if (!editor) return 2;
    editProcedure=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(editor,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(verifyMouse)));
    if (!editProcedure) return 2;
    ShowWindow(frame,SW_SHOW);
    SetForegroundWindow(frame);
    SetFocus(editor);
    SetTimer(frame,1,25000,nullptr);
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
template<class Check> bool wait(Check ready, int timeout=3000) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!ready() && elapsed.elapsed()<timeout) { QCoreApplication::processEvents(); QThread::msleep(10); }
    return ready();
}
}
int main(int argc,char **argv) {
    if (argc==2 && !strcmp(argv[1],"--fixture")) return fixture();
    QGuiApplication app(argc,argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    QCoreApplication::setOrganizationName("HugLinkProbe");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    QTcpServer model;
    if (!model.listen(QHostAddress::LocalHost)) return 2;
    int round=0;
    auto images=new Preview;
    Session session(images,temp.path());
    QQmlApplicationEngine qml;
    qml.addImageProvider("click",images);
    qml.rootContext()->setContextProperty("session",&session);
    qml.load(QUrl("qrc:/Main.qml"));
    if (qml.rootObjects().isEmpty()) return 4;
    auto root=qobject_cast<QQuickWindow*>(qml.rootObjects().first());
    auto input=root->findChild<QObject*>("intent");
    if (!input) return 5;
    input->installEventFilter(&session);
    session.setBar(reinterpret_cast<HWND>(root->winId()));
    root->setPosition(480,80);
    QObject::connect(&session,&Session::changed,&app,[&] { printf("%s\n",qPrintable(session.status())); fflush(stdout); });
    wait([&]{return root->isExposed();});
    auto render=[&](const QString &name){
        QElapsedTimer timer; timer.start();
        wait([&]{return timer.elapsed()>180;});
        auto im=root->grabWindow();
        printf("%s %dx%d\n",qPrintable(name),im.width(),im.height());
        if (app.arguments().contains("--render")) im.save("build/"+name+".png");
    };
    if (app.arguments().contains("--render")) {
        render("bar");
        QMetaObject::invokeMethod(root,"setup");
        render("preferences");
        QMetaObject::invokeMethod(root,"back");
        return 0;
    }
    if (MessageBoxW(reinterpret_cast<HWND>(root->winId()),
        L"点击确定后，将打开测试编辑框，移动鼠标、单击、输入 HugLink 42，再按 Ctrl+A 并回读。主屏画面只发送至本进程内的本机模拟服务。请暂时不要切换窗口。不会调用真实模型。",
        L"HugLink · 电脑操作测试", MB_OKCANCEL | MB_ICONINFORMATION)!=IDOK) return 0;
    session.preferences()->choose(0);
    if (!session.preferences()->save(QStringLiteral("http://127.0.0.1:%1/api/chat").arg(model.serverPort()),"fixture",true,true,false,false,false,app.arguments().contains("--primary"),app.arguments().contains("--primary"))) return 3;
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(),{"--fixture"});
    if (!child.waitForStarted()) return 6;
    auto fixtureWindow=[&]()->HWND {
        HWND hwnd=FindWindowW(L"HugLinkEditFixture",nullptr);
        DWORD pid{};
        if (!hwnd || !GetWindowThreadProcessId(hwnd,&pid) || pid!=child.processId()) return nullptr;
        return hwnd;
    };
    if (!wait([&]{return fixtureWindow()!=nullptr;})) { puts("no fixture"); return 7; }
    SetForegroundWindow(fixtureWindow());
    if (!wait([&]{ return fixtureWindow() && GetForegroundWindow()==fixtureWindow(); })) {
        puts("foreground denied"); return 7;
    }
    const auto fixtureHandle=fixtureWindow();
    const auto field=FindWindowExW(fixtureHandle,nullptr,L"EDIT",nullptr);
    if (!field) return 10;
    // Only this fixture may receive the probe. Keep the same production focus and occlusion checks.
    auto submit=[&](const hug::Action &action){
        if (fixtureWindow()!=fixtureHandle) return false;
        auto t=hug::Target::bind(fixtureHandle);
        if (!t) return false;
        const bool ok=t->pid==child.processId() && t->focus==field && t->submit(action);
        t->release();
        return ok;
    };
    RECT rect{};
    if (!GetWindowRect(field,&rect)) return 10;
    POINT center{(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
    const POINT screen=center;
    const bool primary=app.arguments().contains("--primary");
    const QPoint pt(center.x,center.y);
    if (primary && (!QRect(QPoint{},hug::screen::size()).contains(pt) || WindowFromPoint(center)!=field)) return 10;
    QObject::connect(&model,&QTcpServer::newConnection,&app,[&]{
        auto sock=model.nextPendingConnection();
        QObject::connect(sock,&QTcpSocket::readyRead,sock,[&,sock]{
            const auto bytes=sock->peek(8*1024*1024);
            const auto offset=bytes.indexOf("\r\n\r\n");
            if (offset<0) return;
            const auto obj=QJsonDocument::fromJson(bytes.mid(offset+4)).object();
            if (obj.isEmpty()) return;
            sock->readAll();
            const bool visual=obj["messages"].toArray().last().toObject().contains("images");
            if (fixtureWindow()!=fixtureHandle || (visual && GetForegroundWindow()!=fixtureHandle) ||
                (primary && WindowFromPoint(center)!=field)) { session.cancel(); return; }
            ++round;
            QJsonObject response;
            if (primary && visual && obj["messages"].toArray().first().toObject()["content"].toString().contains("on_target")) {
                --round;
                response["content"]=R"({"on_target":true})";
            } else if (primary) {
                if (!visual || obj["tools"].toArray().isEmpty()) { session.cancel(); return; }
                const auto turns=obj["messages"].toArray();
                if (round>1 && (turns.size()<2 || turns[turns.size()-2].toObject()["tool_name"].toString()!="desktop")) {
                    session.cancel(); return;
                }
                const auto size=hug::screen::size();
                const int x=qRound(pt.x()*1000.0/(size.width()-1)), y=qRound(pt.y()*1000.0/(size.height()-1));
                QJsonArray actions;
                if (round==1) {
                    actions.append(QJsonObject{{"action","click"},{"x",x},{"y",y}});
                } else if (round==2) {
                    actions.append(QJsonObject{{"action","type"},{"text","HugLink 42"}});
                } else if (round==3) actions.append(QJsonObject{{"action","press"},{"text","primary+a"}});
                else if (round==4) response["content"]="verified";
                else { session.cancel(); return; }
                if (!actions.isEmpty()) {
                    const QJsonObject fn{{"name","desktop"},{"arguments",QJsonObject{{"steps",actions}}}};
                    response["tool_calls"]=QJsonArray{QJsonObject{{"function",fn}}};
                }
            } else if (!visual && round==1) response["content"]=R"({"action":"observe"})";
            else if (visual && round==2) response["content"]=R"({"action":"type","text":"HugLink 42"})";
            else if (visual && round==3) response["content"]=R"({"action":"answer","text":"verified"})";
            else { session.cancel(); return; }
            const auto body=QJsonDocument(QJsonObject{{"done",true},{"message",response}}).toJson();
            sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);
            sock->disconnectFromHost();
        });
    });
    if (primary) {
        const auto controller=reinterpret_cast<HWND>(root->winId());
        QCoreApplication::processEvents();
        root->requestActivate();
        if (!wait([&]{return GetForegroundWindow()==controller;})) return 8;
        input->setProperty("text",QStringLiteral("请点测试编辑框，填写 HugLink 42，最后选中全文"));
        QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QCoreApplication::sendEvent(input,&enter);
        const auto done=wait([&]{
            if (fixtureWindow()!=fixtureHandle || WindowFromPoint(center)!=field ||
                (GetForegroundWindow()!=controller && GetForegroundWindow()!=fixtureHandle)) session.cancel();
            return !session.active();
        },12000);
        session.cancel();
        const auto actual=hug::screen::cursor();
        const auto atTarget=actual && (pt-*actual).manhattanLength()<=8 && WindowFromPoint({actual->x(),actual->y()})==field;
        DWORD_PTR range{};
        const bool read=SendMessageTimeoutW(field,EM_GETSEL,0,0,SMTO_ABORTIFHUNG,200,&range)!=0;
        const bool selected=done && round==4 && session.status()=="verified" &&
            read && LOWORD(range)==0 && HIWORD(range)==10;
        printf("rounds=%d done=%d selection=%u..%u\n",round,int(done),unsigned(LOWORD(range)),unsigned(HIWORD(range)));
        if (fixtureWindow()==fixtureHandle) PostMessageW(fixtureHandle,WM_CLOSE,0,0);
        child.waitForFinished(2000);
        const auto log=child.readAllStandardOutput();
        const bool clicked=log.contains("verified-click"), written=log.contains("verified-input");
        const bool chord=log.contains("verified-ctrl-a");
        printf("primary: moved=%d clicked=%d typed=%d ctrl-a=%d selected=%d\n",int(atTarget),clicked,written,chord,selected);
        return atTarget && clicked && written && chord && selected ? 0 : 13;
    }
    if (!ScreenToClient(fixtureHandle,&center)) return 10;
    const QPoint point(center.x,center.y);
    if (!submit({hug::Kind::Move,point}) || !wait([&]{
        POINT cursor{};
        return GetCursorPos(&cursor) && cursor.x==screen.x && cursor.y==screen.y;
    })) return 11;
    if (!submit({hug::Kind::Click,point}) || !wait([&]{return child.bytesAvailable() || child.waitForReadyRead(10);})) return 12;
    if (!child.readAllStandardOutput().contains("verified-click")) return 12;
    puts("verified physical cursor and WM_LBUTTONDOWN");
    // Exercise the real focus handoff: fixture -> bar -> fixture.
    QCoreApplication::processEvents();
    root->requestActivate();
    SetForegroundWindow(reinterpret_cast<HWND>(root->winId()));
    if (!wait([&]{return GetForegroundWindow()==reinterpret_cast<HWND>(root->winId());})) return 8;
    input->setProperty("text",QStringLiteral("在当前窗口输入 HugLink 42，然后检查结果"));
    QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
    QCoreApplication::sendEvent(input,&enter);
    const bool complete=wait([&]{return !session.active();},8500);
    session.cancel();
    const bool selected=complete && submit({hug::Kind::Press,{},"ctrl+a"}) && wait([&]{
        DWORD_PTR range{};
        return SendMessageTimeoutW(field,EM_GETSEL,0,0,SMTO_ABORTIFHUNG,200,&range) &&
               LOWORD(range)==0 && HIWORD(range)==10;
    });
    printf("verified Ctrl+A selection: %d\n",selected);
    if (fixtureWindow()==fixtureHandle) PostMessageW(fixtureHandle,WM_CLOSE,0,0);
    child.waitForFinished(2000);
    const auto verified=child.readAllStandardOutput().contains("verified-input");
    printf("rounds=%d child_verified=%d finished=%d\n",round,verified,complete);
    return selected && complete && verified && round==3 && session.status()=="verified" ? 0 : 9;
}
