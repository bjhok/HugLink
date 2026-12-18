#pragma once
#include <QElapsedTimer>
#include "preferences.h"
#include "overlay.h"
#include "core/agent/desktop_agent.h"
#include "core/policy/screen_actions.h"
#include "platform/windows/screen.h"
#include "platform/windows/foreground.h"
#include <functional>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QQuickImageProvider>
#include "core/policy/patch.h"
#include "core/agent/task.h"
#include "core/agent/office.h"
#include "core/agent/provider.h"
#include "platform/windows/automation.h"
#include "platform/windows/frames.h"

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
    void setBar(HWND handle) { bar=handle; }
    bool controlling() const { return active() && !officeMode; }
    bool nativeFeatures() const { return hug::WindowFrames::nativeAvailable(); }
    Q_INVOKABLE void ask(const QString &text);
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void clearChat();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void confirm();
    bool awaitingApproval() const { return active() && task.phase()==hug::Task::Approval; }
signals:
    void submitted();
    void changed();
    void accepted();
    void setupNeeded();
private:
    bool office() const { return officeMode; }
    bool deepSeek() const { return provider.api == hug::Api::DeepSeek; }
    HWND bar{};
    bool parked=false;
    void parkBar();
    void restoreBar();
    struct ScreenRun {
        bool active=false, watching=false, waitAfter=false;
        std::optional<hug::DesktopAgent> agent;
        std::unique_ptr<ScreenOverlay> overlay;
        QSize size;
        QSize imageSize;
        QPoint cursor;
        hug::screen::Identity origin, destination, end, clicked;
        hug::Actions actions;
        int index=0, offset=0, submitted=0, waits=0;
        hug::Control snapshot;
        QString lastBatch;
        QByteArray lastFrameHash, frameHash;
    } display;
    void startDisplay();
    void readyDisplay(int retries);
    void observeDisplay();
    void captureDisplay();
    void toolReply(const QByteArray &response);
    void submitBatch(hug::Actions actions);
    void waitDisplay();
    void displayReply(const QByteArray &content);
    void retryDisplay(const QString &reason);
    void advanceDisplay();
    void reviewDisplay();
    void commitDisplay();
    void injectDisplay();
    void displaySubmitted();
    void desktopTurn(std::optional<hug::OfficeTool> additional = {});
    void launchAndContinue(hug::OfficeTool tool);
    void waitForLaunch(hug::OfficeTool tool, int attempts);
    void planTurn(quint64 id);
    bool handleConversation(const QByteArray &content);
    void rememberTurn(const QString &answer);
    Preferences prefs;
    hug::Foreground foreground;
    std::optional<hug::WindowChoice> previous;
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
    QString query, nodeId;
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
    void checkAfter(quint64 id);
    void nextRound(std::optional<hug::Control> expected = {});
    hug::Control observed, baseline;
    hug::Action proposed{};
    std::shared_ptr<hug::WindowFrames> frames;
    bool continuous = false, gpu = false;
    Preview *images;
    QImage frame;
    hug::Patch patch;
    void send(const QByteArray &payload, quint64 ticket);
    void show(const QString &text);
    void finish(const QString &text);
    bool valid();
    bool installInputGuard();
    void removeInputGuard();
    hug::Task task;
    std::optional<hug::Target> target;
    hug::Provider provider{};
    QString goal, history, preview;
    QString message;
    QNetworkAccessManager network;
    QNetworkReply *reply{};
    QTimer guard;
    QElapsedTimer budget, shown;
    bool capturing = false;
};
