#pragma once
#include "core/agent/provider.h"
#include <QObject>

// The panel edits a draft; a running turn only uses the last saved profile.
class Preferences final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int index READ index NOTIFY edited)
    Q_PROPERTY(QString endpoint READ endpoint NOTIFY edited)
    Q_PROPERTY(QString model READ model NOTIFY edited)
    Q_PROPERTY(bool custom READ custom NOTIFY edited)
    Q_PROPERTY(bool remote READ remote NOTIFY edited)
    Q_PROPERTY(bool keySaved READ keySaved NOTIFY edited)
    Q_PROPERTY(bool firstFrame READ firstFrame NOTIFY optionsChanged)
    Q_PROPERTY(int pointerSpeed READ pointerSpeed NOTIFY optionsChanged)
    Q_PROPERTY(int taskMinutes READ taskMinutes NOTIFY optionsChanged)
    Q_PROPERTY(bool liveScreen READ liveScreen NOTIFY optionsChanged)
    Q_PROPERTY(bool controlHints READ controlHints NOTIFY optionsChanged)
    Q_PROPERTY(bool verifyClicks READ verifyClicks NOTIFY optionsChanged)
    Q_PROPERTY(bool primary READ primary NOTIFY optionsChanged)
    Q_PROPERTY(bool desktop READ desktop NOTIFY optionsChanged)
    Q_PROPERTY(bool automatic READ automatic NOTIFY optionsChanged)
    Q_PROPERTY(int accessMode READ accessMode NOTIFY optionsChanged)
    Q_PROPERTY(bool openFiles READ openFiles NOTIFY optionsChanged)
    Q_PROPERTY(bool gpu READ gpu NOTIFY optionsChanged)
    Q_PROPERTY(bool selection READ selection NOTIFY optionsChanged)
    Q_PROPERTY(QString label READ label NOTIFY saved)
    Q_PROPERTY(QString feedback READ feedback NOTIFY edited)
public:
    struct Profile {
        hug::Provider provider;
        int index = 2;
        int pointerSpeed = 1;
        int taskMinutes = 15;
        bool controlHints = false;
        bool verifyClicks = false;
        bool liveScreen = false, firstFrame = false, primary = false, desktop = false, automatic = true, openFiles = true, gpu = false, selection = false;
    };
    Preferences();
    const Profile &profile() const { return current; }
    int index() const { return draft.index; }
    QString endpoint() const { return draft.provider.endpoint.toString(); }
    QString model() const { return draft.provider.model; }
    bool remote() const { return index()!=0; }
    bool custom() const { return index()!=2; }
    bool firstFrame() const { return draft.firstFrame; }
    int pointerSpeed() const { return draft.pointerSpeed; }
    int taskMinutes() const { return draft.taskMinutes; }
    bool liveScreen() const { return draft.liveScreen; }
    bool controlHints() const { return draft.controlHints; }
    bool verifyClicks() const { return draft.verifyClicks; }
    bool primary() const { return draft.primary; }
    bool desktop() const { return draft.desktop; }
    bool automatic() const { return draft.automatic; }
    int accessMode() const { return draft.automatic ? 1 : 0; }
    bool openFiles() const { return draft.openFiles; }
    bool gpu() const { return draft.gpu; }
    bool selection() const { return draft.selection; }
    bool keySaved() const;
    QString label() const;
    QString feedback() const { return message; }
    Q_INVOKABLE void begin();
    Q_INVOKABLE void choose(int index);
    Q_INVOKABLE void configureKey(const QString &url);
    Q_INVOKABLE bool save(const QString &url, const QString &model, bool desktop, bool automatic,
                          bool openFiles, bool gpu, bool selection, bool primary=false, bool firstFrame=false, bool liveScreen=false, int pointerSpeed=1, bool controlHints=false,
                          bool verifyClicks=false, int taskMinutes=15);
signals:
    void edited();
    void optionsChanged();
    void saved();
    void connectionChanged();
private:
    void notify(const QString &status = {});
    Profile current, draft;
    QString message;
};
