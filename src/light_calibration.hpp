#pragma once
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <QSet>
#include <QVariantMap>
#include <QRectF>
#include "trichrome_image_provider.hpp"

namespace softloaf::trichrome::desktop {
class LightCalibration final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap config READ config NOTIFY changed)
    Q_PROPERTY(QVariantMap paths READ paths NOTIFY changed)
    Q_PROPERTY(QVariantMap readings READ readings NOTIFY changed)
    Q_PROPERTY(QString frameWarning READ groupWarning NOTIFY changed)
    Q_PROPERTY(QVariantMap referenceCapture READ referenceCapture NOTIFY changed)
    Q_PROPERTY(QVariantMap advice READ advice NOTIFY changed)
    Q_PROPERTY(QStringList roles READ roles NOTIFY changed)
    Q_PROPERTY(QStringList candidates READ candidates NOTIFY changed)
    Q_PROPERTY(QStringList saved READ saved NOTIFY changed)
    Q_PROPERTY(QStringList lampNames READ lampNames NOTIFY changed)
    Q_PROPERTY(QString savedLamp MEMBER savedLamp NOTIFY changed)
    Q_PROPERTY(bool hasWork READ hasWork NOTIFY changed)
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString folder READ folder NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool verifying READ verifying NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QString shown READ shown NOTIFY changed)
    Q_PROPERTY(bool draftAvailable READ draftAvailable NOTIFY changed)
    using Map=QVariantMap;
public:
    LightCalibration(TrichromeImageProvider*,const QString& dir);
    ~LightCalibration();
    Map config() const{return cfg;}
    Map paths() const{return files;}
    Map readings()const{return stats;}
    QVariantMap referenceCapture()const;
    Map advice()const{return report;}
    QStringList roles()const;
    QStringList candidates()const{return inbox;}
    QStringList saved()const{return names;}
    QStringList lampNames()const{return lamps.keys();}
    bool hasWork()const{return working||!files.empty()||!stats.empty()||verifying();}
    QString phase()const{return state;}
    QString message()const{return status;}
    QString folder()const{return directory;}
    QString shown()const{return current;}
    int revision()const{return rev;}
    bool busy()const{return working;}
    bool verifying()const{return first.value("advice").toMap().value("ok").toBool()&&!first.value("readings").toMap().isEmpty();}
    bool draftAvailable()const;
    Q_INVOKABLE QVariantMap lampPreset(QString name) const;
    Q_INVOKABLE bool saveLamp(QString name,bool overwrite);
    Q_INVOKABLE bool removeLamp(QString name);
    Q_INVOKABLE bool useLamp(QString name);
    Q_INVOKABLE QVariantList lampDefaults() const;
    Q_INVOKABLE void resetLampLevels();
    Q_INVOKABLE void updateLampLevels(QVariantList levels);
    Q_INVOKABLE void updateAirLevels(QVariantList levels,QVariantMap device);
    Q_INVOKABLE bool lockReference();
    Q_INVOKABLE void unlockReference();
    Q_INVOKABLE QVariantMap exposureGuide(QString role) const;
    Q_INVOKABLE bool finishMix(QString name);
    Q_INVOKABLE bool finishLights(QString name,bool confirmed);
    QString groupWarning() const;
    Q_INVOKABLE void sampleFilm(QVariantList area);
    Q_INVOKABLE void pickFilmPoint(double x,double y);
    Q_INVOKABLE void refreshSamples();
    Q_INVOKABLE void change(QString field,QVariant value);
    Q_INVOKABLE void assign(QString role,QString path);
    Q_INVOKABLE QString fileRole(QString path)const;
    Q_INVOKABLE void assignSet(QStringList paths);
    Q_INVOKABLE void watch(QString folder);
    Q_INVOKABLE void showRole(QString role);
    Q_INVOKABLE void measure(bool confirmed);
    Q_INVOKABLE void startCheck();
    Q_INVOKABLE void reset();
    Q_INVOKABLE void saveDraft();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void archive(QString name);
    Q_INVOKABLE void recall(int index);
    Q_INVOKABLE QVariantMap profile(int index)const;
    Q_INVOKABLE QVariantMap balance(int index)const;
signals:
    void changed();
    void inputFailed(QString reason);
    void inboxScanned(QStringList pending);
private:
    Map cfg,files,stats,report,first,records;
    bool saveRecord(QString name);
    Map lamps;
    // Keep the current panel and film-base settings separate for each lamp.
    QMap<QString,QVariantList> chosenLevels;
    void rememberLampLevels();
    void setLiveLevels(const QVariantList& levels,const QVariantMap& device);
    bool storeReference(bool automatic);
    void clearReference();
    QString savedLamp;
    bool updateLamp(QString name,bool overwrite,bool remove,const Map& snapshot={});
    QMap<QString,QImage> images;
    QStringList names,inbox,keys;
    // Per-slot content hash and lamp state survive a change of sample area.
    Map shotInfo;
    QString base,directory,current,status,state="draft";
    QMap<QString,QString> previous;
    QSet<QString> consumed;
    QTimer ticker;
    QThreadPool workers;
    TrichromeImageProvider *provider;
    int rev=0,serial=0;
    bool working=false;
    void invalidate(bool clear);
    void discardRole(const QString& role);
    void rejectInput(const QStringList& affected,const QString& error,const QImage& preview={});
    void scanInbox();
    void notify(QString s);
    void fail(QString message);
    void clearSample();
    void applySample(const QRect& pixels,const QSize& size,bool point);
    void input(Map selection, bool analyze, bool confirm,bool refresh=false);
    Map record()const;
};
}
