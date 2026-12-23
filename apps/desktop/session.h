#pragma once
#include <QElapsedTimer>
#include "preferences.h"
#include "core/agent/frame_gate.h"
#include "core/agent/pointer_motion.h"
#include "core/agent/progress.h"
#include "overlay.h"
#include "core/agent/desktop_agent.h"
#include "core/policy/screen_actions.h"
#include "platform/windows/screen.h"
#include "platform/windows/foreground.h"
#include <functional>
#include <atomic>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QScreen>
#include <QWindow>
#include <QQuickImageProvider>
#include "core/policy/patch.h"
#include "core/agent/task.h"
#include "core/agent/office.h"
#include "core/agent/provider.h"
#include "platform/windows/automation.h"
#include "platform/windows/frames.h"

class InputGuard;

class Preview final : public QQuickImageProvider {
public:
    Preview() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &, QSize *, const QSize &) override { return image; }
    QImage image;
};

class Session final : public QObject {
    Q_OBJECT
    Q_PROPERTY(Preferences* preferences READ preferences CONSTANT)
    Q_PROPERTY(bool hasResults READ hasResults NOTIFY changed)
    Q_PROPERTY(bool controlling READ controlling NOTIFY changed)
    Q_PROPERTY(bool nativeFeatures READ nativeFeatures CONSTANT)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool canPause READ canPause NOTIFY changed)
    Q_PROPERTY(QString stopHotkey READ stopHotkey NOTIFY changed)
    Q_PROPERTY(QString screenStatus READ screenStatus NOTIFY changed)
    Q_PROPERTY(bool paused READ paused NOTIFY changed)
    Q_PROPERTY(bool awaitingApproval READ awaitingApproval NOTIFY changed)
public:
    Q_PROPERTY(QString previewUrl READ previewUrl NOTIFY changed)
    QString previewUrl() const;
    using Launcher = std::function<bool(hug::OfficeTool, const QString &)>;
    explicit Session(Preview *images, QString output = {}, Launcher launch = {});
    ~Session() override;
    QString status() const { return message; }
    Preferences *preferences() { return &prefs; }
    bool hasResults() const { return !resultPaths.isEmpty(); }
    Q_INVOKABLE void openResults();
    QStringList resultNames() const;
    bool active() const { return task.phase() != hug::Task::Idle; }
    Q_INVOKABLE QScreen *monitor(QWindow *window) const { return window ? window->screen() : nullptr; }
    void setBar(HWND handle) { bar=handle; }
    bool controlling() const { return active() && !officeMode; }
    bool nativeFeatures() const { return hug::WindowFrames::nativeAvailable(); }
    Q_INVOKABLE void ask(const QString &text);
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void clearChat();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void confirm();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void pause();
    bool canPause() const { return display.watching && !paused() && !officeMode; }
    QString stopHotkey() const { return emergencyKey; }
    QString screenStatus() const;
    bool paused() const { return task.phase()==hug::Task::Paused; }
    bool awaitingApproval() const { return active() && needsApproval; }
signals:
    void submitted();
    void changed();
    void accepted();
    void setupNeeded();
private:
    bool office() const { return officeMode; }
    bool deepSeek() const { return provider.api == hug::Api::DeepSeek; }
    bool qwen() const { return provider.api == hug::Api::Qwen; }
    HWND bar{};
    bool clearPointerPath();
    void restoreBar();
    struct ScreenRun {
        bool active=false, watching=false, waitAfter=false, locating=false;
        bool barExcluded=false;
        std::optional<QPoint> savedBar;
        QPoint movedBar;
        std::optional<hug::DesktopAgent> agent;
        std::unique_ptr<ScreenOverlay> overlay;
        QSize size;
        QSize imageSize;
        hug::FrameGate gate;
        int observations=0, staleTurns=0, networkRetries=0;
        bool stale=false, needsRefocus=false;
        QPoint cursor;
        hug::PointerMotion motion;
        QElapsedTimer moving;
        bool resuming=false;
        qint64 quietUntil=0;
        int quietMs=240;
        hug::Patch effectPatch;
        hug::Control effectControl;
        std::optional<hug::Action> effectAction;
        hug::screen::Identity effectFocus;
        hug::screen::Identity origin, destination, end, clicked, lastClickWindow;
        hug::Patch lastClick;
        QList<hug::Node> listed;
        QString expectedControl;
        QRect expectedBounds;
        int targetRetries=0;
        hug::Actions actions;
        int index=0, offset=0, submitted=0, waits=0;
        hug::Control snapshot;
        QString batch, lastBatch, openedApp;
        QByteArray lastFrameHash, frameHash;
    } display;
    hug::Screenshot shotView;
    int shotSerial=0, lookRequests=0;
    std::optional<QPoint> inspectCenter;
    QList<int> shownNodes;
    void lookAgain(std::optional<QPoint> center);
    hug::Progress progress;
    std::optional<hug::Action> windowEffect;
    hug::Evidence windowEvidence=hug::Evidence::Unknown;
    void finishObservation(const QString &answer,bool done=false);
    void startDisplay();
    void readyDisplay(int retries);
    void observeDisplay();
    void captureDisplay();
    void monitorFrames(int settleMs=0);
    void sampleFrame(quint64 epoch, quint64 ticket, bool settling);
    void stopFrames();
    // Worker threads check the shared epoch before taking pixels, without
    // retaining Session or dereferencing it after cancellation.
    std::shared_ptr<std::atomic<quint64>> frameEpoch=std::make_shared<std::atomic<quint64>>(0);
    bool sampling=false;
    void abortRequest();
    void toolReply(const QByteArray &response);
    void submitBatch(hug::Actions actions);
    void waitDisplay();
    void displayReply(const QByteArray &content);
    void retryDisplay(const QString &reason,bool repeatedTarget=false);
    void pauseDisplay(const QString &reason);
    void waitForResume(int attempts);
    void advanceDisplay();
    void reviewDisplay();
    void commitDisplay();
    void verifyPointer(quint64 id, int retries);
    void movePointer(quint64 id);
    void targetChecked(quint64 id,const hug::Control &control,std::optional<QPoint> center);
    void recheckTarget(quint64 id,std::optional<QPoint> center);
    void verifyHoveredClick(quint64 id,int retries=2,QImage prior={},hug::Control candidate={});
    void injectDisplay();
    void displaySubmitted();
    void desktopTurn(std::optional<hug::OfficeTool> additional = {}, bool approvedBrowser=false);
    void launchAndObserve(hug::OfficeTool tool,const QString &name);
    void openDisplay(hug::OfficeTool tool,const QString &name);
    using Opened = std::function<void()>;
    void openApplication(hug::OfficeTool tool, const QString &name, Opened done);
    void waitForSearch(const QString &query, int attempts, Opened submitted);
    void waitForLaunch(hug::OfficeTool tool, const QString &name, int attempts, Opened done);
    void planTurn(quint64 id);
    bool handleConversation(const QByteArray &content);
    void rememberTurn(const QString &answer);
    Preferences prefs;
    hug::Foreground foreground;
    std::optional<hug::WindowChoice> previous;
    std::optional<hug::WindowChoice> browserCandidate;
    std::optional<hug::RequestedApp> pendingApp;
    bool offerPreviousApp(const QString &name);
    void offerBrowser(const hug::WindowChoice &window);
    QJsonArray conversation;
    bool eventFilter(QObject *object, QEvent *event) override;
    bool launch(hug::OfficeTool tool, const QString &argument = {});
    void runPlan(const hug::OfficePlan &steps, quint64 id);
    void runStep(quint64 id, int index);
    QString outputRoot;
    Launcher launcher;
    hug::OfficePlan plan;
    QStringList resultPaths;
    bool officeMode = true;
    bool openCreated = true;
    int unopened = 0;
    QList<hug::WindowChoice> scope;
    int activeWindow = 0;
    hug::Tree tree;
    QString query;
    std::optional<hug::Node> windowNode;
    int lastWindowClick=-1;
    hug::Patch lastWindowPatch;
    QStringList committed;
    hug::Patch endPatch;
    void releaseSource();
    void switchTo(int index);
    void route(hug::Action action, quint64 id);
    void replan(const QString &reason);
    bool selectionAllowed = false, exportFiles = false, autoInput = false;
    void remember(const hug::Action &action);
    void awaitTarget(quint64 id, int attempts);
    bool pointerNeedsFrame() const { return proposed.pointer() && proposed.kind!=hug::Kind::Move; }
    void observe(std::optional<hug::Control> expected = {});
    void execute(quint64 id);
    void prepareAction(const hug::Action &action, quint64 id);
    void checkBefore();
    void waitForClearance(quint64 id,hug::Action point,int attempts=10);
    QString clickedDocument,requiredDocument;
    qint64 navigationUntil=0;
    void refreshDocument(quint64 id);
    void checkAfter(quint64 id);
    void nextRound(std::optional<hug::Control> expected = {});
    hug::Control observed, baseline;
    hug::Action proposed{};
    std::shared_ptr<hug::WindowFrames> frames;
    bool continuous = false, gpu = false;
    Preview *images;
    QImage frame;
    hug::Patch patch;
    void send(const QByteArray &payload, quint64 ticket, bool checkingPoint=false);
    bool needsApproval = false;
    void show(const QString &text, bool approval = false);
    void finish(const QString &text);
    bool valid();
    std::shared_ptr<InputGuard> inputGuard;
    QString emergencyKey;
    bool installInputGuard();
    void syncInput();
    bool externalInput();
    void removeInputGuard();
    hug::Task task;
    std::optional<hug::Target> target;
    hug::Provider provider{};
    QString goal, history, preview;
    QString message;
    QString failureReason;
    int failureStreak=0;
    QNetworkAccessManager network;
    QNetworkReply *reply{};
    QTimer guard;
    QElapsedTimer budget, shown;
    qint64 deadline=0, pauseStart=0;
    int nextPlanStep=-1;
    Q_SLOT void pauseForTimeout();
    bool capturing = false;
};
