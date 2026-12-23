#pragma once
#include <QObject>
#include <QCache>
#include <QRectF>
#include <QTimer>
#include <QVariantMap>
#include <QThreadPool>
#include <QSet>
#include <QUrl>
#include "trichrome_image_provider.hpp"
namespace softloaf::trichrome::desktop {
class Studio : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString uiTone READ uiTone WRITE setUiTone NOTIFY uiToneChanged)
    Q_PROPERTY(QVariantMap cfg READ cfg NOTIFY changed)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(int current READ current NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(int cropRevision READ cropRevision NOTIFY cropSourceChanged)
    Q_PROPERTY(int displayRevision READ displayRevision NOTIFY changed)
    Q_PROPERTY(QString info READ info NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QStringList recipes READ recipes NOTIFY changed)
    Q_PROPERTY(bool watching READ watching NOTIFY changed)
    Q_PROPERTY(bool paused READ paused NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool flatBusy READ flatBusy NOTIFY changed)
    Q_PROPERTY(bool profileBusy READ profileBusy NOTIFY changed)
    Q_PROPERTY(QString profileError READ profileError NOTIFY changed)
    Q_PROPERTY(int remaining READ remaining NOTIFY changed)
    Q_PROPERTY(int batchTotal READ batchTotal NOTIFY changed)
    Q_PROPERTY(int waiting READ waiting NOTIFY changed)
public:
    Studio(TrichromeImageProvider*,QString directory);
    ~Studio();
    QString uiTone() const {return tone;}
    void setUiTone(const QString& value);
    QVariantMap cfg()const{return config;}
    QVariantList rows()const{return items;}
    int current()const{return active;}
    int revision()const{return rev;}
    int cropRevision()const{return cropRev;}
    int displayRevision()const{return displayRev;}
    int remaining()const{return jobs.size();}
    int batchTotal()const{return scheduledCount;}
    int waiting()const{return pending.size();}
    bool watching()const{return timer.isActive();}
    bool paused()const{return pause;}
    bool busy()const{return writing;}
    bool flatBusy()const{return buildingFlat;}
    bool profileBusy()const{return loadingProfile;}
    QString profileError()const{return profileMessage;}
    QString info()const{return note;}
    QString status()const{return msg;}
    QStringList recipes()const{return presets.keys();}
    Q_INVOKABLE void set(QString key,QVariant value);
    Q_INVOKABLE void chooseLens(QString frameId,QString lensId);
    Q_INVOKABLE void loadFlat(QStringList paths,QString order);
    Q_INVOKABLE void clearFlat();
    Q_INVOKABLE void loadInputProfile(QString path);
    Q_INVOKABLE void clearInputProfile();
    Q_INVOKABLE void recipe(QString name,QString action);
    Q_INVOKABLE void add(QStringList paths);
    Q_INVOKABLE void select(int i);
    Q_INVOKABLE bool editFrame(QString action);
    Q_INVOKABLE void prepareCrop();
    Q_INVOKABLE void endCrop();
    Q_INVOKABLE bool applyFrameCrop(const QRectF& rect,double angle);
    Q_INVOKABLE int syncGeometry();
    Q_INVOKABLE int undoGeometrySync();
    Q_INVOKABLE bool cropFrame(double x,double y,double width,double height);
    Q_INVOKABLE void check(int from,int to,bool value);
    Q_INVOKABLE void clear(int index);
    Q_INVOKABLE void enqueue(QString scope);
    Q_INVOKABLE void hold(bool on);
    Q_INVOKABLE void watch(bool on);
    Q_INVOKABLE void startTether(QString url);
    Q_INVOKABLE QString profileKind(QString path);
    Q_PROPERTY(QVariantMap details READ details NOTIFY detailsChanged)
    QVariantMap details() const {return previewDetails;}
signals:
    void uiToneChanged();
    void changed();
    void detailsChanged();
    void cropSourceChanged();
    void flatOrderRequired(QStringList files);
    void flatRejected(QString message);
    // Notices are events: retrying the same action can yield the same error.
    void operationFailed(QString area,QString message);
    void operationResumed(QString area);
private:
    void reportFailure(QString area,QString message);
    void poll();
    bool isFlatSource(const QString& path)const;
    void save();
    void refresh();
    void pump();
    void processPreview();
    bool setFrameGeometry(const QVariantMap& geometry,const QString& action);
    void replaceFrameGeometry(int index,const QVariantMap& geometry);
    void refreshEditedFrames(bool activeChanged);
    QMap<int,QVariantMap> previousGeometry;
    QVariantMap syncedGeometry;
    int cropGeneration=0,cropRev=0;
    void accept(QStringList paths,bool hot);
    void schedule(int i,const QVariantMap& recipe,bool useCurrentLens=false);
    QVariantMap snapshot()const;
    struct Preview {
        QImage after,before;
        QVariantMap details;
        QString note,stamp;
    };
    void showPreview(const Preview& value);
    // Display images only. Limit both the pixel budget (KiB) and number
    // of entries; never cache full-resolution export or sensor buffers.
    QCache<int,Preview> previewCache{128*1024};
    QThreadPool previews,exports;
    TrichromeImageProvider* provider;
    QVariantMap config,presets,completed,previewDetails;
    QVariantList items,jobs;
    int scheduledCount=0;
    QString file,note,msg,stateDirectory,profileMessage;
    QString tone=QStringLiteral("stone");
    bool buildingFlat=false,loadingProfile=false;
    QTimer timer;
    QStringList pending;
    QSet<QString> seen,previous,ignored;
    QList<int> todo;
    int anticipate=-1;
    int active=-1,rev=0,displayRev=0,epoch=0,serial=0,sequence=0;
    bool writing=false,pause=false,loading=false;
    bool queueSaveFailed=false,exportFailureShown=false,watchOffline=false;
};
}
