#include "light_calibration.hpp"
#include "light_meter.hpp"
#include "light_delivery.hpp"
#include "light_advice.hpp"
#include "light_exposure_guide.hpp"
#include "light_balance.hpp"
#include <QFile>
#include <QJsonDocument>
#include <QJsonValue>
#include <QLockFile>
#include <QJSValue>
#include <algorithm>
#include <cmath>
#include "desktop_decoder.hpp"
#include "source_metadata.hpp"
#include <QDateTime>
#include <QDir>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QUuid>
#include <opencv2/imgproc.hpp>

namespace softloaf::trichrome::desktop {
ImageBuf StudioTri(const QStringList&, const QString&, DecodeMode, QString*, CompositeMetadata*);
namespace {
using Map=QVariantMap;
using List=QVariantList;
QString local(QString p){QUrl u(p);return u.isLocalFile()?u.toLocalFile():p;}
Map read(const QString& path){
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly)||f.size()>32*1024*1024)return {};
    return QJsonDocument::fromJson(f.readAll()).toVariant().toMap();
}
bool write(const QString& path,const Map& m){
    QSaveFile f(path);
    auto data=QJsonDocument::fromVariant(m).toJson();
    return f.open(QIODevice::WriteOnly)&&f.write(data)==data.size()&&f.commit();
}
// A lamp preset records only the physical dial positions. It is not a
// calibration, a hardware command or evidence of an actual light output.
const QString lampSchema=QStringLiteral("trichrome.lamp-presets/1");
const QString lampFile=QStringLiteral("/lamp-presets.json");
bool lampNameValid(const QString& name){
    return !name.isEmpty()&&name==name.trimmed()&&name.toUcs4().size()<=40;
}
bool lampModelValid(const QVariant& model){
    return model.metaType().id()==QMetaType::QString&&(model=="PRO"||model=="AIR");
}
List lampLevels(const QVariant& value){
    const auto raw=value.toList();
    if(raw.size()!=3)return {};
    List result;
    for(const auto& v:raw){
        // QML supplies doubles; JSON may supply qint64. Do not convert
        // booleans, strings, fractions or missing values into a zero dial.
        const auto n=QJsonValue::fromVariant(v);
        if(!n.isDouble())return {};
        const double x=n.toDouble();
        if(!std::isfinite(x)||x<0||x>100||std::floor(x)!=x)return {};
        result.append(int(x));
    }
    return result;
}
Map lampValues(const Map& m){
    auto levels=lampLevels(m.value("knobs"));
    if(levels.empty()||!lampModelValid(m.value("model")))return {};
    return {{"model",m.value("model")},{"knobs",levels}};
}
QString lampMemoryKey(const Map& cfg){
    QString key=cfg.value("model").toString();
    if(cfg.value("ref")=="base")key+="/base";
    return key;
}
QString referenceRole(const Map& cfg){
    if(cfg.value("mode")!="tri")return "MIX";
    return cfg.value("ref")=="base"?"B":"G";
}
Map shotSettings(const Map& cfg,const Map& reading){
    Map shot{{"hash",reading.value("hash")}};
    const auto& source=reading.contains("knobs")?reading:cfg;
    shot["knobs"]=source.value("knobs");
    if(source.contains("device"))shot["device"]=source.value("device");
    return shot;
}
Map recordedConfig(Map cfg,const Map& shots){
    // A MIX records all three levels at once. For separated exposures only
    // the active dial of each exposure belongs to the resulting recipe.
    const auto reference=shots.value(referenceRole(cfg)).toMap();
    if(reference.contains("knobs")){
        cfg["knobs"]=reference.value("knobs");
        if(reference.contains("device"))cfg["device"]=reference.value("device");
        else cfg.remove("device");
    }
    if(cfg.value("mode")=="tri"){
        const QStringList roles{"R","G","B"};
        auto levels=lampLevels(cfg.value("knobs"));
        for(int i=0;i<levels.size();++i){
            const auto shot=lampLevels(shots.value(roles[i]).toMap().value("knobs"));
            if(!shot.isEmpty())levels[i]=shot[i];
        }
        cfg["knobs"]=levels;
    }
    return cfg;
}
void warnBalanceChange(Map& result,const Map& cfg,const Map& reading,bool guide){
    if(cfg.value("mode")!="quick")return;
    const auto saved=cfg.value("lockedBalanceGains").toList();
    if(saved.size()!=3)return;
    const auto current=reading.value("balanceGains").toList();
    bool changed=current.size()!=3;
    for(int i=0;!changed&&i<3;++i){
        const double factor=saved[i].toDouble(),value=current[i].toDouble();
        changed=!std::isfinite(value)||factor<=0||std::abs(value-factor)>.01*factor;
    }
    if(!changed)return;
    result["whiteBalanceWarning"]=true;
    const QString field=guide?"detail":"message";
    result[field]="White balance changed. Restore the reference WB and disable auto WB before retaking MIX. "+result.value(field).toString();
    result[field+"Zh"]="白平衡与基准不一致。请关闭自动白平衡，恢复基准白平衡后再拍混光。"+result.value(field+"Zh").toString();
}
bool readLamps(const QString& path,Map& values){
    const QFileInfo file(path);
    if(file.isSymLink())return false;
    if(!file.exists()){values.clear();return true;}
    const auto root=read(path);
    if(root.size()!=2||root.value("schema")!=lampSchema||
       root.value("presets").metaType().id()!=QMetaType::QVariantMap)return false;
    const auto entries=root.value("presets").toMap();
    Map checked;
    for(auto i=entries.cbegin();i!=entries.cend();++i){
        const auto item=i.value().toMap();
        auto validated=lampValues(item);
        if(!lampNameValid(i.key())||item.size()!=2||validated.empty())return false;
        checked.insert(i.key(),validated);
    }
    values=checked;
    return true;
}
QString signature(const QString& p){
    QFileInfo f(p);
    return f.canonicalFilePath()+"|"+QString::number(f.size())+"|"+QString::number(f.lastModified().toMSecsSinceEpoch());
}
QString checksum(const QString& p){
    QCryptographicHash h(QCryptographicHash::Sha256);
    QFile f(p);
    if(!f.open(QIODevice::ReadOnly)||!h.addData(&f))return {};
    return h.result().toHex();
}
QRectF box(const QVariant& value){
    auto a=value.toList();
    return {a.value(0).toDouble(),a.value(1).toDouble(),a.value(2).toDouble(),a.value(3).toDouble()};
}
// Region coordinates are relative to the visible sensor, never the scaled QML image.
QSize visibleSize(const Map& data){
    const auto a=data.value("activeArea").toList();
    return {a.value(2).toInt(),a.value(3).toInt()};
}
bool needsSample(const Map& cfg){
    return cfg.value("ref")=="base"&&(cfg.value("mode")=="quick"||cfg.value("mode")=="tri");
}
void applyFilmSample(const Map& cfg,Map& data){
    if(!needsSample(cfg)||!cfg.contains("baseArea")||!data.value("error").toString().isEmpty())return;
    const auto size=visibleSize(data);
    if(cfg.value("baseSize").toList()!=List{size.width(),size.height()}){
        data["error"]="Different frame size. Start a new set / 画幅与片基选区不符，请重新采集";
        return;
    }
    if(cfg.value("mode")!="quick")return;
    const auto planes=data.value("planes").toList(),gains=data.value("balanceGains").toList();
    if(planes.size()!=4||gains.size()!=3)return;
    // Weight both green phases by the actual number of valid photosites.
    double sums[3]{},counts[3]{};
    for(int p=0;p<4;++p){
        const auto plane=planes[p].toMap();
        const int i=p==0?0:p==3?2:1;
        double n=plane.value("count").toDouble();
        sums[i]+=plane.value("mean").toDouble()*n;
        counts[i]+=n;
    }
    List means;
    for(int i=0;i<3;++i){
        if(!(counts[i]>0))return;
        means.append(std::max(0.,sums[i]/counts[i])*gains[i].toDouble());
    }
    data["balancePeaks"]=means;
    data["balanceStatistic"]="film-base-mean";
}
QStringList slotsFor(const Map& cfg,bool check){
    const auto mode=cfg["mode"].toString();
    if(mode=="delivery"){
        QStringList r{"wbMix","chartMix","flatMix"};
        if(cfg["model"]=="PRO")r<<"wbWhite"<<"chartWhite"<<"flatWhite";
        return r;
    }
    if(mode=="tri")return {"R","G","B"};
    if(check||mode=="quick")return {"MIX"};
    return {"R","G","B","MIX","ambient"};
}
// Accept one unambiguous named set. Strip exposure counters only for
// explicit R/G/B sequences; "roll_1" and "roll_2" must not be combined.
struct Tag {QString id,role;bool compact=false;};
Tag tagOf(const QString& path){
    // Industrial scanners write e.g. scan_..._1R.tiff, _2G.tiff, _3B.tiff.
    // The letter is authoritative; only strip a counter adjacent to a single lamp.
    static const QRegularExpression suffix("(?i)[_ -](?:[1-3]([RGB])|(R|G|B|RGB|MIX|AMBIENT))(?:\\(\\d+\\))?$");
    QFileInfo f(path);auto name=f.completeBaseName();
    auto match=suffix.match(name);if(!match.hasMatch())return {};
    QString role=match.captured(match.capturedStart(1)>=0?1:2).toUpper();
    if(role=="RGB")role="MIX";
    if(role=="AMBIENT")role="ambient";
    return {f.absolutePath()+"/"+name.left(match.capturedStart()),role,match.capturedStart(1)>=0};
}
bool oneGroup(const Map& selection,const Map& cfg){
    QSet<QString> ids,bases;
    QMap<QString,int> numbers;
    // A bare 1_G has no group prefix. Keep its directory as the group ID.
    static const QRegularExpression counter("(?:[_ -]|(?<=/))([1-5])$");
    for(auto i=selection.cbegin();i!=selection.cend();++i){
        if(i.key()=="ambient")continue;
        auto tag=tagOf(i.value().toString());if(tag.id.isEmpty())continue;
        ids<<tag.id;
        // The compact suffix already held its counter. A preceding number
        // belongs to the frame (e.g. scan_1_1R and scan_2_2G differ).
        if(tag.compact){bases<<tag.id;continue;}
        auto match=counter.match(tag.id);
        if(!match.hasMatch()){bases<<tag.id;continue;}
        numbers[i.key()]=match.captured(1).toInt();
        bases<<tag.id.left(match.capturedStart());
    }
    if(ids.size()<=1)return true;
    if(bases.size()!=1)return false;
    if(cfg.value("mode")=="tri"&&numbers.size()==3){
        if(referenceRole(cfg)=="B"&&numbers["B"]==1&&numbers["G"]==2&&numbers["R"]==3)return true;
        if(referenceRole(cfg)=="G"&&numbers["G"]==1&&numbers["R"]==2&&numbers["B"]==3)return true;
    }
    return (numbers["R"]==1&&numbers["G"]==2&&numbers["B"]==3&&
            (!numbers.contains("MIX")||numbers["MIX"]==4))||
           (numbers["R"]==3&&numbers["G"]==4&&numbers["B"]==5&&
            (!numbers.contains("MIX")||numbers["MIX"]==2));
}
bool stillCurrent(const Map& all){
    if(all.empty())return false;
    for(auto entry:all){
        auto m=entry.toMap();
        if(m.value("stamp")!=signature(m.value("path").toString()))return false;
    }
    return true;
}
bool matchesLamp(const Map& cfg,const Map& mix){
    const auto device=mix.value("device").toMap();
    const QString serial=device.value("serial").toString();
    const auto current=cfg.value("device").toMap();
    return lampLevels(cfg.value("knobs"))==lampLevels(mix.value("knobs"))&&
           device.value("off").toString().isEmpty()&&current.value("off").toString().isEmpty()&&
           (serial.isEmpty()||current.value("serial")==serial);
}

// Display only: the guides continue to measure the three original sensor planes.
void composePlates(QMap<QString,QImage>& photos){
    auto plane=[&](const QString& key){return photos.value(key).convertToFormat(QImage::Format_RGB888);};
    auto rgb=plane("R");
    const auto green=plane("G"),blue=plane("B");
    if(rgb.isNull()||rgb.size()!=green.size()||rgb.size()!=blue.size())return;
    for(int y=0;y<rgb.height();++y){
        auto* row=rgb.scanLine(y);
        const auto* g=green.constScanLine(y);
        const auto* b=blue.constScanLine(y);
        for(int x=0;x<rgb.width()*3;x+=3){
            row[x+1]=g[x+1];row[x+2]=b[x+2];
        }
    }
    photos["RGB"]=rgb;
}
struct Batch {
    Map data,advice;
    QMap<QString,QImage> photos;
    QString error;
};
QString fileError(const QString& role,const QString& path,QString message){
    const auto prefix=role+" · "+QFileInfo(path).fileName()+"\n";
    const auto split=message.lastIndexOf(" / ");
    if(split>=0)message.insert(split+3,prefix);
    return prefix+message;
}
Map captureForLight(const QString& path,const Map& reading){
    if(reading.value("format")=="mono_tiff"){
        // A TIFF plane carries its own geometry and integer scale but may have
        // no camera identity or EXIF. Never invent these for verifiedBalance().
        return {{"available",false},{"format","mono_tiff"},{"sensor_roi",reading.value("activeArea")},
                {"rawBits",reading.value("rawBits")}};
    }
    return ReadCaptureJson(std::filesystem::path(path.toStdU16String())).toVariantMap();
}
bool compatibleTiff(const Map& a,const Map& b){
    return (a.value("format")!="mono_tiff"&&b.value("format")!="mono_tiff")||
           (a.value("format")==b.value("format")&&a.value("rawBits")==b.value("rawBits")&&
            a.value("sensor_roi")==b.value("sensor_roi"));
}
bool same(const Map& a,const Map& b){
    if(!compatibleTiff(a,b))return false;
    for(auto k:{"make","model","body_serial","lens_model","sensor_roi"})
        if(a.value(k)!=b.value(k))return false;
    for(auto k:{"iso","exposure_seconds","f_number","focal_length_mm"}){
        double x=a.value(k).toDouble(),y=b.value(k).toDouble();
        if(std::abs(x-y)>x*.01)return false;
    }
    return true;
}
void analyze(Batch& batch,const Map& files,const Map& cfg,const Map& first,const Map& shots,bool confirmed){
    const bool mono=cfg["mono"].toBool(),checking=first.value("advice").toMap()["ok"].toBool();
    const auto mode=cfg["mode"].toString();
    const QRectF roi=box(cfg["roi"]),scan=box(cfg["scan"]);
    Map reference=first["camera"].toMap();
    const auto locked=cfg.value("lockedCapture").toMap();
    QSet<QString> hashes;
    for(auto entry:first["readings"].toMap())hashes.insert(entry.toMap()["hash"].toString());
    if(mode!="delivery"&&!oneGroup(files,cfg)){batch.error="Different capture groups / 混入不同拍摄组，请重新选择";return;}
    for(auto role:slotsFor(cfg,checking)){
        auto path=files[role].toString();
        if(path.isEmpty())continue;
        QString stamp=signature(path);
        auto m=MeasureLightRaw(path,mono,roi,scan);
        applyFilmSample(cfg,m.data);
        if(!m.preview.isNull())batch.photos[role]=m.preview;
        auto& data=m.data;
        data["path"]=path;
        data["orderConfirmed"]=confirmed;
        batch.data[role]=data;
        if(!data["error"].toString().isEmpty()){
            batch.error=fileError(role,path,data["error"].toString());return;
        }
        auto hash=checksum(path);
        auto meta=captureForLight(path,data);
        const bool monoTiff=mono&&mode=="tri"&&meta.value("format")=="mono_tiff";
        if(hash.isEmpty()||signature(path)!=stamp||(!monoTiff&&!meta["available"].toBool())){
            batch.error="Wait for the complete RAW / 文件未写完或无法读取，请重试";return;
        }
        const auto shot=shots.value(role).toMap();
        if(!shot.value("hash").toString().isEmpty()&&shot.value("hash")!=hash){
            batch.error="RAW changed. Import the new shot / 原片已被替换，请重新导入并核对拍摄灯值";return;
        }
        if(hashes.contains(hash)){batch.error="Use a new exposure, not a copy / 照片重复，请重新拍摄";return;}
        hashes.insert(hash);
        data.insert(shot);
        data["hash"]=hash;data["capture"]=meta;data["stamp"]=stamp;
        batch.data[role]=data;
        if(mode=="delivery")continue;
        if(reference.empty())reference=meta;
        if(!same(reference,meta)||(!locked.isEmpty()&&!same(locked,meta))||
           (!monoTiff&&(meta["iso"].toDouble()<=0||meta["exposure_seconds"].toDouble()<=0))){
            batch.error="Check camera, exposure and active area / 请核对机身、镜头、曝光与有效画幅";return;
        }
    }
    if(mode=="delivery"){
        batch.advice=CheckLightDelivery(cfg["model"].toString(),batch.data);return;
    }
    if(checking&&mode=="tri"&&first["advice"].toMap()["gains"].toList().size()!=3){
        batch.error="No valid initial gains / 请重新测量首组";return;
    }
    List extracted;
    if(mode=="tri"&&reference.value("format")=="mono_tiff"){
        // The plates already are the three mono channels. Extract from the
        // exact integer samples, not from a second camera-RAW decode or preview.
        for(auto role:{"R","G","B"}){
            const auto plane=batch.data.value(role).toMap().value("planes").toList().value(0).toMap();
            extracted<<plane.value("mean");
        }
        composePlates(batch.photos);
    }else if(mode=="tri"){
        QStringList rgb;for(auto s:{"R","G","B"})rgb<<files[s].toString();
        CompositeMetadata unused;
        auto native=StudioTri(rgb,mono?"mono":"bayer",DecodeMode::kExport,&batch.error,&unused);
        if(native.empty()){if(batch.error.isEmpty())batch.error="Cannot compose / 无法合成";return;}
        const auto w=native.width(),h=native.height();
        auto area=cv::Rect(int(roi.x()*w),int(roi.y()*h),std::max(1,int(roi.width()*w)),std::max(1,int(roi.height()*h))) & cv::Rect(0,0,w,h);
        if(area.empty()){batch.error="Invalid sample / 取样区无效";return;}
        auto avg=cv::mean(native.data(area));
        extracted={avg[0],avg[1],avg[2]};
        cv::Mat small;
        cv::resize(native.data,small,{},1024./w,1024./w,cv::INTER_AREA);
        cv::max(small,0,small);cv::sqrt(small,small);
        small.convertTo(small,CV_8U,255.);
        batch.photos["RGB"]=QImage(small.data,small.cols,small.rows,small.step,QImage::Format_RGB888).copy();
    }
    const auto levels=recordedConfig(cfg,shots).value("knobs").toList();
    const int target=cfg.value("lockedTarget",first.value("advice").toMap().value("pointTarget")).toInt();
    batch.advice=AdviseLight(checking&&mode!="tri"?"quick":mode,mono,batch.data,extracted,
                             levels,first["advice"].toMap()["gains"].toList(),
                             cfg["ref"]=="base",mode=="tri"||mode=="quick",target);
    batch.advice["knobs"]=levels;
    warnBalanceChange(batch.advice,cfg,batch.data.value("MIX").toMap(),false);
    batch.advice["camera"]=reference;
    batch.advice["extracted"]=extracted;
}
}

LightCalibration::LightCalibration(TrichromeImageProvider* p,const QString& dir):base(dir+"/LightCalibration"),provider(p){
    QDir().mkpath(base);
    workers.setMaxThreadCount(1);workers.setStackSize(16*1024*1024);
    connect(&ticker,&QTimer::timeout,this,&LightCalibration::scanInbox);
    for(auto path:QDir(base).entryInfoList({"*.light.json"},QDir::Files,QDir::Time)){
        auto m=read(path.absoluteFilePath());
        if(m["state"]!="saved"||m["schema"]!="trichrome.light-calibration/1")continue;
        names<<m["name"].toString();records[path.fileName()]=m;
        keys<<path.fileName();
    }
    cfg={{"mode","quick"},{"capture","single"},{"model","PRO"},{"mono",false},{"ref","panel"},{"roll",""},{"rig",""},
         {"roi",List{.4,.4,.2,.2}},{"scan",List{0.,0.,1.,1.}}};
    cfg["knobs"]=lampDefaults();
    if(!readLamps(base+lampFile,lamps))
        notify("Cannot read lamp-presets.json. Existing file preserved / 灯值预设文件无法读取，原文件已保留");
}
LightCalibration::~LightCalibration(){workers.waitForDone();}
QStringList LightCalibration::roles()const{return slotsFor(cfg,verifying());}
QVariantMap LightCalibration::referenceCapture()const{
    const auto locked=cfg.value("lockedCapture").toMap();
    if(!locked.isEmpty())return locked;
    if(!verifying())return {};
    const auto reading=first.value("readings").toMap().value(referenceRole(cfg)).toMap();
    const auto capture=reading.value("capture").toMap();
    return capture.isEmpty()?first.value("camera").toMap():capture;
}
QVariantMap LightCalibration::exposureGuide(QString role)const{
    if(needsSample(cfg)&&!cfg.contains("baseArea"))return {};
    const auto reading=stats.value(role).toMap();
    if(reading.value("planes").toList().isEmpty()||!roles().contains(role))return {};
    Map reference;
    const auto anchor=referenceRole(cfg);
    if(verifying())reference=first.value("readings").toMap().value(anchor).toMap();
    else if(cfg.value("mode")=="tri"&&role!=anchor)reference=stats.value(anchor).toMap();
    if(cfg.contains("lockedTarget")){
        reference={{"capture",referenceCapture()},{"knobs",cfg.value("lockedKnobs")}};
    }
    auto settings=cfg;
    if(cfg.value("mode")=="tri")settings["guideReadings"]=stats;
    settings["knobs"]=reading.value("knobs",cfg.value("knobs"));
    auto guide=GuideExposure(settings,role,reading,reference,verifying());
    warnBalanceChange(guide,cfg,reading,true);
    return guide;
}
bool LightCalibration::storeReference(bool automatic){
    if(working||verifying()||cfg.contains("lockedTarget"))return false;
    const auto role=referenceRole(cfg);
    const auto guide=exposureGuide(role);
    const int code=guide.value("anchorCode").toInt();
    if(!guide.value("canLock").toBool()||(automatic&&!guide.value("autoLock").toBool())||
       code<=0||code>255)return false;
    const auto reading=stats.value(role).toMap();
    const auto levels=lampLevels(reading.value("knobs"));
    if(levels.isEmpty())return false;
    cfg["lockedTarget"]=code;
    cfg["lockedCapture"]=reading.value("capture");
    cfg["lockedKnobs"]=levels;
    cfg["lockedLevel"]=levels[cfg.value("ref")=="base"?2:1];
    if(role=="MIX"&&reading.contains("balanceGains"))cfg["lockedBalanceGains"]=reading.value("balanceGains");
    return true;
}
bool LightCalibration::lockReference(){
    if(!storeReference(false))return false;
    status.clear();emit changed();
    return true;
}
void LightCalibration::clearReference(){
    for(auto key:{"lockedTarget","lockedCapture","lockedKnobs","lockedLevel","lockedBalanceGains"})cfg.remove(key);
}
void LightCalibration::unlockReference(){
    if(working||verifying()||!cfg.contains("lockedTarget"))return;
    clearReference();
    state="draft";report.clear();status.clear();emit changed();
}
void LightCalibration::notify(QString s){status=s;emit changed();}
void LightCalibration::fail(QString message){
    notify(message);
    emit inputFailed(message);
}
void LightCalibration::clearSample(){
    cfg.remove("baseArea");cfg.remove("baseSize");
    cfg["roi"]=List{.4,.4,.2,.2};cfg["scan"]=List{0.,0.,1.,1.};
}
void LightCalibration::applySample(const QRect& pixels,const QSize& size,bool point){
    if(working||verifying()||state=="saved"||!needsSample(cfg)||files.isEmpty())return;
    if(pixels.width()<8||pixels.height()<8||!QRect(QPoint(),size).contains(pixels)){
        fail("Select at least 8 × 8 pixels / 请框选至少 8 × 8 个原图像素");return;
    }
    const List area{double(pixels.x())/size.width(),double(pixels.y())/size.height(),
                    double(pixels.width())/size.width(),double(pixels.height())/size.height()};
    if(!point)cfg["baseArea"]=area;
    cfg["baseSize"]=List{size.width(),size.height()};
    cfg["roi"]=area;cfg["scan"]=area;
    clearReference();
    refreshSamples();
}
void LightCalibration::sampleFilm(QVariantList area){
    const auto size=visibleSize(stats.value(current=="RGB"?"R":current).toMap());
    auto r=box(area);
    if(!size.isValid()||!r.isValid()||!QRectF(0,0,1,1).contains(r))return;
    const int x=qRound(r.left()*size.width()),y=qRound(r.top()*size.height());
    applySample({x,y,qRound(r.right()*size.width())-x,qRound(r.bottom()*size.height())-y},size,false);
}
void LightCalibration::pickFilmPoint(double x,double y){
    const auto size=visibleSize(stats.value(current=="RGB"?"R":current).toMap());
    const auto b=box(cfg.value("baseArea"));
    if(!size.isValid()||!b.isValid()||!std::isfinite(x)||!std::isfinite(y)||!b.contains(x,y))return;
    const int x0=qRound(b.left()*size.width()),x1=qRound(b.right()*size.width());
    const int y0=qRound(b.top()*size.height()),y1=qRound(b.bottom()*size.height());
    if(x1-x0<8||y1-y0<8)return;
    applySample({std::clamp(qRound(x*size.width())-4,x0,x1-8),
                 std::clamp(qRound(y*size.height())-4,y0,y1-8),8,8},size,true);
}
QVariantMap LightCalibration::lampPreset(QString name)const{
    return lamps.value(name.trimmed()).toMap();
}
QVariantList LightCalibration::lampDefaults()const{
    const auto mode=cfg.value("mode");
    if(mode=="quick"||mode=="fine"||mode=="tri"){
        if(cfg.value("ref")=="base")return {50,50,100};
        if(cfg.value("model")=="PRO")return {50,100,50};
        if(cfg.value("model")=="AIR")return {50,100,10};
    }
    return {50,50,50};
}
void LightCalibration::rememberLampLevels(){
    const auto values=lampValues(cfg);
    if(!values.isEmpty())
        chosenLevels.insert(lampMemoryKey(cfg),values.value("knobs").toList());
}
void LightCalibration::setLiveLevels(const QVariantList& levels,const QVariantMap& device){
    const auto checked=lampLevels(levels);
    if(checked.isEmpty())return;
    chosenLevels.insert(lampMemoryKey(cfg),checked);
    if(checked==lampLevels(cfg.value("knobs"))&&device==cfg.value("device").toMap())return;
    cfg["knobs"]=checked;
    if(device.isEmpty())cfg.remove("device");
    else cfg["device"]=device;
    emit changed();
}
void LightCalibration::updateLampLevels(QVariantList levels){
    setLiveLevels(levels,{});
}
void LightCalibration::updateAirLevels(QVariantList levels,QVariantMap device){
    if(cfg.value("model")=="AIR")setLiveLevels(levels,device);
}
void LightCalibration::resetLampLevels(){
    if(working)return;
    chosenLevels.remove(lampMemoryKey(cfg));
    const auto defaults=lampDefaults();
    if(defaults==lampLevels(cfg.value("knobs")))return;
    cfg["knobs"]=defaults;
    cfg.remove("device");
    clearReference();
    first.clear();
    invalidate(true);
    emit changed();
}
bool LightCalibration::saveLamp(QString name,bool overwrite){
    return updateLamp(name.trimmed(),overwrite,false);
}
bool LightCalibration::removeLamp(QString name){
    return updateLamp(name.trimmed(),false,true);
}
bool LightCalibration::updateLamp(QString name,bool overwrite,bool remove,const Map& snapshot){
    auto fail=[this](const QString& error){notify(error);return false;};
    if(working)return fail("Wait for measurement / 请等待测量完成");
    if(!lampNameValid(name))return fail("Enter a name of 1–40 characters / 名称请填写 1 至 40 个字符");
    const auto item=lampValues(snapshot.isEmpty()?cfg:snapshot);
    if(!remove&&item.empty())return fail("Invalid model or RGB values / 型号或 RGB 灯值无效");
    const auto path=base+lampFile;
    QLockFile lock(path+".lock");
    if(!lock.tryLock(0))return fail("Cannot lock lamp preset file / 无法锁定灯值预设文件");
    // Read again under the lock: a second window might have changed the
    // library or a damaged file might have replaced it since startup.
    Map next;
    if(!readLamps(path,next))
        return fail("Invalid lamp-presets.json. File preserved / 灯值预设文件异常，未覆盖原文件");
    if(remove){
        if(!next.remove(name))return fail("Lamp preset not found / 未找到灯值预设");
    }else{
        if(!snapshot.isEmpty()){
            // Never replace an unrelated manual preset, including concurrent saves.
            const auto stem=name.toStdU32String();
            for(int n=2;next.contains(name)&&next.value(name).toMap()!=item;++n){
                const auto suffix=QString(" (%1)").arg(n);
                name=QString::fromUcs4(stem.data(),std::min<qsizetype>(stem.size(),40-suffix.size())).trimmed()+suffix;
            }
        }else if(!overwrite&&next.contains(name))return fail("Confirm overwrite / 同名灯值预设已存在，请确认覆盖");
        next[name]=item;
    }
    if(!write(path,{{"schema",lampSchema},{"presets",next}}))
        return fail("Lamp preset file could not be saved / 无法保存灯值预设文件");
    lock.unlock();
    lamps=next;
    if(!snapshot.isEmpty()){savedLamp=name;return true;}
    notify(remove?"Lamp preset removed / 灯值预设已删除":"Lamp preset saved locally / 灯值预设已保存到本机");
    return true;
}
bool LightCalibration::useLamp(QString name){
    if(working){notify("Wait for measurement / 请等待测量完成");return false;}
    const auto item=lampPreset(name);
    if(item.empty()){notify("Lamp preset not found / 未找到灯值预设");return false;}
    if(item!=lampValues(cfg)){
        // Update both fields in one notification; no transient old/new pair.
        cfg.insert(item);
        cfg.remove("device");
        clearReference();
        first.clear();
        invalidate(true);
    }
    rememberLampLevels();
    notify("Lamp preset loaded. Device unchanged / 已载入灯值预设，未写入设备");
    return true;
}
void LightCalibration::invalidate(bool clear){
    if(clear){files.clear();shotInfo.clear();images.clear();current.clear();rev=0;}
    stats.clear();report.clear();state=verifying()?"adjusted":"draft";status.clear();
}
void LightCalibration::discardRole(const QString& role){
    files.remove(role);shotInfo.remove(role);stats.remove(role);images.remove(role);
    if(!verifying()&&role==referenceRole(cfg))clearReference();
    if(!verifying()&&files.isEmpty())clearSample();
    images.remove("RGB");images.remove("Preview");
    report.clear();state=verifying()?"adjusted":"draft";status.clear();
    if(!images.contains(current))showRole(files.empty()?QString():files.firstKey());
    else emit changed();
}
void LightCalibration::rejectInput(const QStringList& affected,const QString& error,const QImage& preview){
    // Keep previously assigned paths available for recovery, but never present
    // their old exposure advice as a successful reading of a failed retake.
    for(const auto& role:affected)stats.remove(role);
    report.clear();state=verifying()?"adjusted":"draft";status=error;
    images.remove("RGB");images.remove("Preview");
    if(!preview.isNull()){images["Preview"]=preview;showRole("Preview");}
    else if(!images.contains(current))showRole({});
    else emit changed();
    emit inputFailed(error);
}
void LightCalibration::change(QString key,QVariant value){
    if(value.metaType()==QMetaType::fromType<QJSValue>())value=value.value<QJSValue>().toVariant();
    if(working||key.startsWith("locked")||key.startsWith("base"))return;
    if(key=="capture"&&value!="single"&&value!="tri")return;
    if(key=="model"&&!lampModelValid(value)){
        notify("Choose RGB PRO or RGB AIR / 请选择 RGB PRO 或 RGB AIR");return;
    }
    if(key=="knobs"){
        auto levels=lampLevels(value);
        if(levels.empty()){
            notify("Enter three integers from 0 to 100 / RGB 灯值须为三个 0 至 100 的整数");return;
        }
        // Readback may match the starting values; it is still explicit input.
        chosenLevels.insert(lampMemoryKey(cfg),levels);
        if(levels==lampLevels(cfg.value(key)))return;
        value=levels;
    }
    if(cfg.value(key)==value)return;
    // A base shot may be dropped before its roll ID is first entered.
    // Once set, changing the roll still invalidates the capture as usual.
    if(key=="roll"&&cfg["ref"]=="base"&&cfg["roll"].toString().isEmpty()&&!verifying()){
        cfg[key]=value.toString().trimmed();
        notify({});
        return;
    }
    if(key=="mode"&&!QStringList{"quick","fine","tri","delivery"}.contains(value.toString()))return;
    if(key=="roi"||key=="scan"){
        if(verifying()||needsSample(cfg))return;
        auto b=box(value);
        if(!b.isValid()||b.width()<.02||b.height()<.02||!QRectF(0,0,1,1).contains(b))return;
    }
    const bool geometry=key=="roi"||key=="scan";
    clearReference();
    if(!geometry){
        first.clear();
        clearSample();
        if(key=="mono"&&value.toBool())cfg["mode"]="tri";
        if(key=="mode"&&value!="tri")cfg["mono"]=false;
        if(key=="mode"&&value=="delivery")cfg["ref"]="panel";
        if(key=="model"||key=="knobs")cfg.remove("device");
    }
    cfg[key]=value;
    if(key=="model"||key=="mode"||key=="mono"||key=="ref"){
        // A mode change may also happen implicitly when selecting mono.
        const auto levels=chosenLevels.value(lampMemoryKey(cfg),lampDefaults());
        if(levels!=lampLevels(cfg.value("knobs")))cfg.remove("device");
        cfg["knobs"]=levels;
    }
    invalidate(!geometry);
    emit changed();
}
void LightCalibration::reset(){
    if(working)return;
    clearSample();clearReference();first.clear();invalidate(true);emit changed();
}
void LightCalibration::showRole(QString role){
    if(cfg.value("mono").toBool()&&needsSample(cfg)&&images.contains("RGB")&&roles().contains(role))
        role="RGB";
    current=role;
    rev=0;
    if(images.contains(role)){provider->setPreview(images[role],images[role]);rev=++serial;}
    emit changed();
}
QString LightCalibration::fileRole(QString path)const{return tagOf(local(path)).role;}
void LightCalibration::assign(QString role,QString file){
    if(working||!roles().contains(role))return;
    if(file.isEmpty()){discardRole(role);return;}
    QString p=local(file);
    for(auto i=files.cbegin();i!=files.cend();++i){
        if(i.key()!=role&&i.value()==p){fail("This RAW is already assigned / 不能重复使用同一张 RAW");return;}
    }
    if(!QFileInfo(p).isFile()){rejectInput({role},"Select a RAW file / 请选择原片");return;}
    input({{role,p}},false,false);
}
void LightCalibration::assignSet(QStringList paths){
    if(working||cfg["mode"]=="delivery")return;
    Map selection;
    for(auto file:paths){
        auto p=local(file);auto tag=tagOf(p);
        if(!roles().contains(tag.role)||selection.contains(tag.role)){
            fail("Use named R G B / MIX files or assign manually / 文件标记不清或重复，请手动分配");return;
        }
        selection[tag.role]=p;
    }
    for(auto role:roles())if(role!="ambient"&&!selection.contains(role)){
        fail("Missing / 缺少 "+role);return;
    }
    if(!oneGroup(selection,cfg)){fail("Different capture groups / 不同组，请分开导入");return;}
    input(selection,false,false);
}
void LightCalibration::refreshSamples(){
    if(working||files.isEmpty())return;
    invalidate(false);
    input(files,false,false,true);
}
void LightCalibration::measure(bool confirmed){
    if(working)return;
    if(needsSample(cfg)&&!cfg.contains("baseArea")){
        fail("Select the film base first / 请先在原片上框选片基");return;
    }
    for(auto role:roles())if(role!="ambient"&&!files.contains(role)){
        fail("Missing / 缺少 "+role);return;
    }
    if((cfg["mono"].toBool()||files.size()>1)&&!confirmed){
        fail("Confirm frame roles and order / 请先确认文件角色及顺序");return;
    }
    if(cfg["mode"]!="quick"&&cfg["ref"]=="base"&&cfg["roll"].toString().trimmed().isEmpty()){
        fail("Enter roll ID / 请输入胶卷编号");return;
    }
    input(files,true,confirmed);
}
void LightCalibration::input(Map selection,bool analyzeAll,bool confirm,bool refresh){
    const auto settings=cfg,prior=first,shots=shotInfo;
    working=true;notify({});
    const QString role=selection.firstKey();
    const QString focus=selection.contains(current)?current:(selection.contains("R")?QStringLiteral("R"):role);
    workers.start([=,this]{
        Batch b;
        QString pendingRole;
        try{
            if(analyzeAll){
                analyze(b,selection,settings,prior,shots,confirm);
                if(b.error.isEmpty()&&!stillCurrent(b.data)){
                    b.advice.clear();b.error="Source changed during analysis / 原片有更新，请重测";
                }
            }
            else for(const auto& role:selection.keys()){
                if(!b.error.isEmpty())break;
                pendingRole=role;
                auto p=selection[role].toString();
                auto stamp=signature(p);
                auto r=MeasureLightRaw(p,settings["mono"].toBool(),box(settings["roi"]),box(settings["scan"]));
                applyFilmSample(settings,r.data);
                if(stamp!=signature(p))b.error="Incomplete RAW / 文件还在写入";
                else if(!r.data["error"].toString().isEmpty())b.error=fileError(role,p,r.data["error"].toString());
                else {
                    auto hash=checksum(p);
                    r.data["capture"]=captureForLight(p,r.data);
                    if(hash.isEmpty()||signature(p)!=stamp)b.error="File changed / 原片已改变";
                    const auto previousShot=shots.value(role).toMap();
                    const auto previousHash=previousShot.value("hash").toString();
                    if(refresh&&!previousHash.isEmpty()&&previousHash!=hash)
                        b.error="RAW changed. Import the new shot / 原片已被替换，请重新导入并核对拍摄灯值";
                    // Never attach the newest live readings to an old exposure.
                    if(hash==previousHash)r.data.insert(previousShot);
                    else r.data.insert(shotSettings(settings,{}));
                    r.data["hash"]=hash;
                    r.data["path"]=p;
                    r.data["stamp"]=stamp;
                    b.data[role]=r.data;
                }
                if(!r.preview.isNull())b.photos[role]=r.preview;
            }
        }catch(const std::exception& e){b.error=QString::fromUtf8(e.what());}
        catch(...){b.error="RAW processing failed / 处理失败";}
        QMetaObject::invokeMethod(this,[=,this]()mutable{
            working=false;
            if(!analyzeAll){
                if(b.error.isEmpty()&&!stillCurrent(b.data))b.error="File changed / 原片已改变，请重新导入";
                if(!b.error.isEmpty()){
                    rejectInput(selection.keys(),b.error,b.photos.value(pendingRole));return;
                }
                auto history=first.value("readings").toMap();
                // Do this even before the final measurement: the direct lamp
                // guide must not compare unlike dimensions or mix RAW and TIFF.
                Map reference=first.value("camera").toMap();
                for(const auto& k:stats.keys())
                    if(!selection.contains(k))reference=stats.value(k).toMap().value("capture").toMap();
                for(const auto& datum:b.data){
                    const auto capture=datum.toMap().value("capture").toMap();
                    if(reference.isEmpty())reference=capture;
                    if(!compatibleTiff(reference,capture)){
                        rejectInput(selection.keys(),"Use three grayscale TIFFs with the same dimensions and bit depth / 请使用尺寸和位深一致的三张灰度 TIFF，不要混入相机 RAW");return;
                    }
                }
                QSet<QString> used;
                for(auto r:history)used<<r.toMap().value("hash").toString();
                // A refresh may reread any subset of the current group. Compare
                // against the retained slots, then against the just-read RAWs.
                for(auto k:files.keys())if(!selection.contains(k))used<<shots.value(k).toMap().value("hash").toString();
                for(auto k:selection.keys()){
                    auto hash=b.data.value(k).toMap().value("hash").toString();
                    if(!refresh&&selection.size()==1&&hash==shots.value(k).toMap().value("hash")&&stats.contains(k)){
                        consumed<<b.data.value(k).toMap().value("stamp").toString();
                        inbox.removeAll(selection.value(k).toString());
                        fail("This RAW is already assigned / 不能重复使用同一张 RAW");return;
                    }
                    if(used.contains(hash)){
                        rejectInput(selection.keys(),verifying()?"Verification requires new exposures / 复测必须使用新拍的照片":"Duplicate RAW / 此原片已分配");return;
                    }
                    used<<hash;
                }
                if(selection.size()>1)invalidate(true);
                images.remove("RGB");images.remove("Preview");
                for(auto k:selection.keys()){
                    auto path=selection[k].toString();
                    files[k]=path;shotInfo[k]=shotSettings(settings,b.data.value(k).toMap());
                    images.remove(k);consumed<<b.data.value(k).toMap().value("stamp").toString();inbox.removeAll(path);
                }
                images.insert(b.photos);
                report.clear();state=verifying()?"adjusted":"draft";
                stats.insert(b.data);status.clear();
                if(settings["mono"].toBool()&&needsSample(settings)&&stats.size()==3)
                    composePlates(images);
                if(selection.contains(referenceRole(cfg)))storeReference(true);
                showRole(focus);
                return;
            }
            report=b.advice;stats=b.data;images=b.photos;
            state=verifying()?"adjusted":"measured";
            if(!b.error.isEmpty()||!report.value("ok").toBool())state=verifying()?"adjusted":"draft";
            else if(verifying())state="verified";
            status=b.error;
            if(!b.error.isEmpty())emit inputFailed(b.error);
            if(images.contains("RGB"))showRole("RGB");
            else if(images.contains("MIX"))showRole("MIX");
            else showRole(images.isEmpty()?QString():images.firstKey());
        },Qt::QueuedConnection);
    });
}
void LightCalibration::startCheck(){
    if(working||state!="measured"||!report["ok"].toBool()||cfg["mode"]=="delivery"||cfg["mode"]=="quick")return;
    storeReference(false);
    first={{"readings",stats},{"advice",report},{"camera",report["camera"]}};
    invalidate(true);emit changed();
}
void LightCalibration::watch(QString folder){
    ticker.stop();directory=local(folder);previous.clear();inbox.clear();consumed.clear();
    emit inboxScanned({});
    if(!directory.isEmpty()&&QDir(directory).exists()){
        for(auto p:files)consumed.insert(signature(p.toString()));
        // Start from new arrivals; existing files are still available by manual import.
        for(const auto& f:QDir(directory).entryInfoList(QDir::Files))consumed.insert(signature(f.absoluteFilePath()));
        ticker.start(2000);
    }else directory.clear();
    emit changed();
}
void LightCalibration::scanInbox(){
    if(working)return;
    QMap<QString,QString> next;
    QStringList ready;
    static const auto extensions=QString("arw nef cr2 cr3 dng raf iiQ 3fr raw rw2 orf pef srw fff").toLower().split(' ');
    for(auto f:QDir(directory).entryInfoList(QDir::Files|QDir::NoSymLinks,QDir::Name)){
        const auto suffix=f.suffix().toLower();
        const bool monoTiff=cfg.value("mono").toBool()&&(suffix=="tif"||suffix=="tiff");
        if((!monoTiff&&!extensions.contains(suffix))||!f.size())continue;
        auto p=f.absoluteFilePath(),s=signature(p);
        if(consumed.contains(s))continue;
        next[p]=s;
        if(previous.value(p)==s)ready<<p;
    }
    if(next!=previous)emit inboxScanned(next.keys());
    previous=next;
    if(ready!=inbox){inbox=ready;emit changed();}
}

LightCalibration::Map LightCalibration::record()const{
    auto savedReadings=stats;
    // Drafts may be saved while the geometry has invalidated the raw readings.
    // Preserve the association between each file and its original dial values.
    for(auto i=shotInfo.cbegin();i!=shotInfo.cend();++i){
        auto reading=savedReadings.value(i.key()).toMap();
        reading.insert(i.value().toMap());
        savedReadings[i.key()]=reading;
    }
    const auto mix=stats.value("MIX").toMap();
    const bool peaks=cfg["mode"]=="quick"&&mix.contains("balancePeaks");
    const bool asShot=peaks&&mix.value("balanceAsShot").toBool();
    return {{"schema","trichrome.light-calibration/1"},{"created",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"pipeline","sensor-linear-extract-v1"},{"state",state},{"config",recordedConfig(cfg,shotInfo)},{"files",files},
        {"camera",report["camera"]},{"readings",savedReadings},{"advice",report},{"initial",first},
        {"balanceStage",cfg["mode"]=="tri"&&!report.value("lightsOnly").toBool()?"linear_after_extraction":"none"},
        {"sensorReadings","linear RAW without white balance"},
        {"whiteBalance",peaks&&needsSample(cfg)?(asShot?"as-shot relative to green for film base means":"unit gains for film base means"):
            asShot?"as-shot relative to green for MIX histogram peaks and preview":
            peaks?"unit gains for MIX histogram peaks":"metadata only"}};
}
bool LightCalibration::draftAvailable()const{return QFile::exists(base+"/session.json");}
void LightCalibration::saveDraft(){
    if(working)return;
    auto m=record();m["state"]="draft";
    notify(write(base+"/session.json",m)?"Draft saved / 草稿已保存":"Cannot save draft / 草稿保存失败");
}
void LightCalibration::resume(){
    if(working)return;
    auto m=read(base+"/session.json");
    if(m["schema"]!="trichrome.light-calibration/1"||m["pipeline"]!="sensor-linear-extract-v1")return;
    reset();cfg=m["config"].toMap();first=m["initial"].toMap();files=m["files"].toMap();
    if(cfg.value("mode")=="quick"){first.clear();clearReference();}
    rememberLampLevels();
    for(auto k:files.keys())shotInfo[k]=shotSettings(cfg,m["readings"].toMap().value(k).toMap());
    state=verifying()?"adjusted":"draft";
    notify("Check roles, then measure / 请确认角色，重新测量");
}
QString LightCalibration::groupWarning()const{
    if(cfg.value("mode")!="tri"||stats.size()!=3)return "Missing frames / 请导入 R、G、B 三张原片";
    if(!oneGroup(files,cfg))return "Different sets / 三张原片不属于同一拍摄组";
    const auto levels=lampLevels(cfg.value("knobs"));
    if(levels.size()!=3)return "Check levels / 请核对三路灯值";
    const auto ref=stats.value("G").toMap();
    const auto capture=ref.value("capture").toMap();
    const auto serial=cfg.value("device").toMap().value("serial").toString();
    const QStringList rgb{"R","G","B"};
    for(int i=0;i<3;++i){
        const auto shot=stats.value(rgb[i]).toMap();
        const auto meta=shot.value("capture").toMap();
        const auto device=shot.value("device").toMap();
        const auto dials=lampLevels(shot.value("knobs"));
        if(dials.size()!=3||levels[i]!=dials[i]||levels[i].toInt()<=0||
           (!device.value("serial").toString().isEmpty()&&
             (device.value("serial")!=serial||device.value("off").toString().split(' ').contains(rgb[i]))))
            return rgb[i]+": restore the captured level or retake / 请恢复 "+rgb[i]+" 灯拍摄时的亮度或重拍";
        if(shot.value("format")!=ref.value("format")||shot.value("activeArea")!=ref.value("activeArea")||
           !same(capture,meta)||(shot.value("format")!="mono_tiff"&&
           (!meta.value("available").toBool()||meta.value("iso").toDouble()<=0||meta.value("exposure_seconds").toDouble()<=0)))
            return "Check camera, exposure and size / 请核对机身、曝光和画幅是否一致";
    }
    return {};
}
// A dial record can be saved as soon as all three exposures agree. It has
// no extraction gains and cannot be used as an independently verified profile.
bool LightCalibration::finishLights(QString name,bool confirmed){
    if(working||verifying()||state=="saved"||!confirmed||cfg.value("mode")!="tri")return false;
    const auto problem=groupWarning();
    if(!problem.isEmpty()){fail(problem);return false;}
    if(!stillCurrent(stats)){fail("Files changed / 原片已修改，请重新导入");return false;}
    const auto guide=exposureGuide(referenceRole(cfg));
    if(!guide.value("allReady").toBool())return false;
    const auto previous=report;
    report={{"ok",true},{"lightsOnly",true},{"pointAligned",true},{"pointTarget",guide.value("target")},
            {"codes",guide.value("codes")},{"knobs",cfg.value("knobs")},
            {"camera",stats.value(referenceRole(cfg)).toMap().value("capture")}};
    name=name.trimmed();
    if(name.isEmpty())name=cfg.value("model").toString()+" · RGB · "+QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    if(!saveRecord(name)){report=previous;return false;}
    if(!directory.isEmpty())watch({});
    return true;
}
// MIX has already been sampled on import. Save the measured frame and
// its dial snapshot without a second decode or an artificial verification.
bool LightCalibration::finishMix(QString name){
    if(working||state=="saved"||cfg.value("mode")!="quick"||cfg.value("mono").toBool()||
       stats.size()!=1||!stats.contains("MIX"))return false;
    const auto mix=stats.value("MIX").toMap();
    if(!stillCurrent(stats)){
        invalidate(true);fail("RAW changed. Import it again / 原片已变更，请重新导入");return false;
    }
    if(!matchesLamp(cfg,mix)){
        fail("Lights changed. Restore them or retake MIX / 灯值已变，请恢复拍摄时的灯值或重拍混光");return false;
    }
    const auto capture=mix.value("capture").toMap();
    if(!capture.value("available").toBool()||capture.value("iso").toDouble()<=0||
       capture.value("exposure_seconds").toDouble()<=0){
        fail("Check camera ISO and shutter metadata / 未读到有效的 ISO 或快门，请核对原片");return false;
    }
    const bool baseRef=cfg.value("ref")=="base";
    const auto levels=mix.value("knobs").toList();
    auto result=AdviseLight("quick",false,stats,{},levels,{},baseRef,true);
    if(!result.value("ok").toBool()||!result.value("pointAligned").toBool()||
       !result.value("exposureOk").toBool()||exposureGuide("MIX").value("state")!="ready"){
        fail("Check exposure and balance / 请先核对曝光和三路读数");return false;
    }
    result["knobs"]=levels;
    result["camera"]=capture;
    result["referenceKelvin"]=5500; // Setup instruction, not an EXIF measurement.
    name=name.trimmed();
    if(name.isEmpty()){
        auto label=baseRef?cfg.value("roll").toString().trimmed():QStringLiteral("MIX");
        if(label.isEmpty())label="BASE";
        name=cfg.value("model").toString()+" · "+label+" · "+QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    }
    report=result;
    if(!saveRecord(name))return false;
    if(!directory.isEmpty())watch({});
    return true;
}
void LightCalibration::archive(QString name){
    name=name.trimmed();
    if(working||cfg["mode"]=="quick"||name.isEmpty()||!report.value("ok").toBool())return;
    if(!stillCurrent(stats)){invalidate(true);fail("Files changed, measure again / 文件已变更，请重新测量");return;}
    const bool manifest=cfg["mode"]=="delivery";
    if(!manifest&&(state!="verified"||!verifying()))return;
    if(!manifest&&cfg["mode"]=="tri"&&(!report.contains("spread")||report["spread"].toDouble()>.02))return;
    saveRecord(name);
}
bool LightCalibration::saveRecord(QString name){
    auto m=record();
    m["state"]="saved";m["name"]=name;
    auto id=QUuid::createUuid().toString(QUuid::WithoutBraces)+".light.json";
    if(!write(base+"/"+id,m)){fail("Save failed / 保存失败");return false;}
    records[id]=m;keys.prepend(id);names.prepend(name);
    state="saved";
    savedLamp.clear();
    if(cfg.value("mode")!="delivery"){
        const auto stem=name.toStdU32String();
        const auto label=QString::fromUcs4(stem.data(),std::min<qsizetype>(40,stem.size())).trimmed();
        if(!updateLamp(label,false,false,m.value("config").toMap())){
            notify("Record saved but lamp preset not saved / 校准记录已保存，灯光预设保存失败");
            return true;
        }
    }
    notify("Saved locally / 已保存到本机");
    return true;
}
LightCalibration::Map LightCalibration::profile(int index)const{
    return records.value(keys.value(index)).toMap();
}
QVariantMap LightCalibration::balance(int index)const{return verifiedBalance(profile(index));}
void LightCalibration::recall(int index){
    auto m=profile(index);if(working||m.isEmpty())return;
    reset();cfg=m["config"].toMap();first=m["initial"].toMap();
    rememberLampLevels();
    files=m["files"].toMap();stats=m["readings"].toMap();report=m["advice"].toMap();
    for(auto k:files.keys())shotInfo[k]=shotSettings(cfg,stats.value(k).toMap());
    state="saved";notify("Saved record · remeasure to view / 已保存记录，重新测量可查看原图");
}
}
