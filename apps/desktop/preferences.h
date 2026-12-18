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
    Q_PROPERTY(bool firstFrame READ firstFrame NOTIFY edited)
    Q_PROPERTY(bool primary READ primary NOTIFY edited)
    Q_PROPERTY(bool desktop READ desktop NOTIFY edited)
    Q_PROPERTY(bool automatic READ automatic NOTIFY edited)
    Q_PROPERTY(int accessMode READ accessMode NOTIFY edited)
    Q_PROPERTY(bool openFiles READ openFiles NOTIFY edited)
    Q_PROPERTY(bool gpu READ gpu NOTIFY edited)
    Q_PROPERTY(bool selection READ selection NOTIFY edited)
    Q_PROPERTY(QString label READ label NOTIFY saved)
    Q_PROPERTY(QString feedback READ feedback NOTIFY edited)
public:
    struct Profile {
        hug::Provider provider;
        int index = 2;
        bool firstFrame = false, primary = false, desktop = false, automatic = true, openFiles = true, gpu = false, selection = false;
    };
    Preferences();
    const Profile &profile() const { return current; }
    int index() const { return draft.index; }
    QString endpoint() const { return draft.provider.endpoint.toString(); }
    QString model() const { return draft.provider.model; }
    bool remote() const { return index()!=0; }
    bool custom() const { return index()!=2; }
    bool firstFrame() const { return draft.firstFrame; }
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
                          bool openFiles, bool gpu, bool selection, bool primary=false, bool firstFrame=false);
signals:
    void edited();
    void saved();
private:
    void notify(const QString &status = {});
    Profile current, draft;
    QString message;
};
