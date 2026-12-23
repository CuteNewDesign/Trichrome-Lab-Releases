#include "studio.hpp"
#include "frame_geometry.hpp"
#include <QTransform>
#include "light_balance.hpp"
#include "desktop_decoder.hpp"
#include "export_writer.hpp"
#include "qt_path_utils.hpp"
#include "raw_quality_report.hpp"
#include "softloaf_trichrome/composer.hpp"
#include "softloaf_trichrome/trichrome_color_pipeline.hpp"
#include "softloaf_trichrome/color_management.hpp"
#include "source_metadata.hpp"
#include "studio_capture_time.hpp"
#include "studio_optics.hpp"
#include "studio_flat.hpp"
#include "studio_profiles.hpp"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QCollator>
#include <QLocale>
#include <QUuid>
#include <QJSValue>
#include <QFileInfo>
#include <filesystem>
namespace softloaf::trichrome::desktop {
ImageBuf StudioTri(const QStringList&,const QString&,DecodeMode,QString*,CompositeMetadata*);
QImage StudioDisplay(const ImageBuf&);
namespace {
using Map=QVariantMap;
const QString offlineMessage=QStringLiteral("Folder offline / 联机目录不可用");
const QString toneKey=QStringLiteral("appearance/uiTone");
bool validTone(const QString& value){return value=="dark"||value=="gray"||value=="stone";}
QString local(QString p){QUrl u(p);return u.isLocalFile()?u.toLocalFile():p;}
// Canonical paths may both be empty when a volume disappears. Compare the
// actual directories instead so aliases and case variants are handled too.
bool sameDirectory(const QString& a,const QString& b){
    if(a.isEmpty()||b.isEmpty())return false;
    std::error_code error;
    return std::filesystem::equivalent(PathFromQString(a),PathFromQString(b),error);
}
bool readableDirectory(const QString& path){
    const QFileInfo info(path);
    return info.isDir()&&info.isReadable();
}
QByteArray bytes(QString file){
    QFile f(file);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
}
QString digest(QByteArray b){return QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex();}
QString stamp(QString p){
    QFileInfo f(p);return f.absoluteFilePath()+"|"+QString::number(f.size())+"|"+QString::number(f.lastModified().toMSecsSinceEpoch());
}
QString identity(QStringList paths){
    QByteArray data;
    for(auto p:paths)data+=stamp(p).toUtf8()+'\n';
    return digest(data);
}
// Inspect only the next triple, never the pause between two film frames.
QString checkExposureSequence(const QStringList& shots,const QHash<QString,qint64>& times,bool hot){
    constexpr qint64 maxGapMs=30000;
    static const QRegularExpression suffix(QStringLiteral("(\\d+)$"));
    QList<qint64> numbers;
    QString prefix;
    bool numberedStart=false;
    std::optional<qint64> previous;
    for(int i=0;i<3;++i){
        const auto& path=shots.at(i);
        const QFileInfo info(path);
        if(auto it=times.constFind(path);it!=times.cend()){
            if(previous&&*it-*previous>maxGapMs)
                return QStringLiteral("Over 30 seconds before %1. Grouping paused. / %1 与上一张相隔超过 30 秒，已暂停配组。").arg(info.fileName());
            if(previous&&*it<*previous)
                return QStringLiteral("Check capture times near %1. Grouping paused. / %1 附近的拍摄时间异常，已暂停配组。").arg(info.fileName());
            previous=*it;
        }
        const auto name=info.completeBaseName();
        const auto match=suffix.match(name);
        if(!match.hasMatch())continue;
        const auto stem=name.left(match.capturedStart());
        if(i==0)prefix=stem;
        bool ok=false;
        const auto n=match.captured().toLongLong(&ok);
        if(i==0)numberedStart=ok;
        if(ok&&(hot||stem==prefix))numbers<<n;
    }
    if(hot&&numberedStart&&numbers.size()!=3)
        return QStringLiteral("Inconsistent numbering near %1. Grouping paused. / %1 附近编号不一致，已暂停配组。").arg(QFileInfo(shots.first()).fileName());
    if(numbers.size()==3){
        // The camera timestamp sets channel order; numbers only detect gaps.
        std::sort(numbers.begin(),numbers.end());
        if(numbers[1]-numbers[0]!=1||numbers[2]-numbers[1]!=1)
            return QStringLiteral("Numbering gap near %1. Grouping paused. / %1 附近编号不连续，已暂停配组。").arg(QFileInfo(shots.first()).fileName());
    }
    return {};
}
// refresh() invalidates the entire generation on render-setting changes.
// Also detect files edited or removed outside the app between visits.
QString previewStamp(const Map& row,const Map& cfg,const QString& stateDir){
    auto paths=row.value("files").toStringList();
    const auto ccm=cfg.value("ccm").toString();
    if(!ccm.isEmpty())paths<<ccm;
    if(cfg.value("profileEnabled").toBool()){
        const auto profile=cfg.value("inputProfile").toMap();
        paths<<QDir(profiles::folder(stateDir)).filePath(profile.value("id").toString()+"."+profile.value("type").toString());
    }
    if(cfg.value("flatEnabled").toBool()){
        const auto id=cfg.value("flatProfile").toMap().value("id").toString();
        paths<<QDir(stateDir).filePath("flat-fields/"+id+".json");
    }
    const auto geometry=row.value("geometry").toMap();
    return geometry.isEmpty()?identity(paths):identity(paths)+digest(QJsonDocument::fromVariant(geometry).toJson());
}
// Preview RGB and display-referred relative luminance share the same
// sRGB axis. Never count screen overlays, bars or the split divider.
QVariantList previewHistogram(const QImage& source) {
    if(source.isNull()) return {};
    const QImage image=source.convertToFormat(QImage::Format_RGB888);
    static const auto toLinear=[]{
        std::array<double,256> a{};
        for(int i=0;i<256;++i){
            const double s=i/255.;
            a[i]=color::DecodeSrgb(s);
        }
        return a;
    }();
    static const auto weights=color::RgbToXyzMatrix(color::kSrgb);
    static const auto encode=[]{
        std::array<int,65536> a{};
        for(int i=0;i<65536;++i)a[i]=std::lround(255*color::EncodeTransfer(i/65535.,color::kSrgb));
        return a;
    }();
    std::array<std::array<int,256>,4> bins{};
    for(int y=0;y<image.height();++y){
        auto p=image.constScanLine(y);
        for(int x=0;x<image.width();++x,p+=3){
            ++bins[0][p[0]]; ++bins[1][p[1]]; ++bins[2][p[2]];
            const double luminance=weights[3]*toLinear[p[0]]+weights[4]*toLinear[p[1]]+weights[5]*toLinear[p[2]];
            ++bins[3][encode[std::clamp(int(luminance*65535.+.5),0,65535)]];
        }
    }
    QVariantList list;
    list.reserve(1024);
    for(const auto& band:bins)for(int n:band)list.append(n);
    return list;
}

Map captureInfo(const SourceCaptureMetadata& m){
    QString make=QString::fromStdString(m.make).trimmed();
    QString model=QString::fromStdString(m.model).trimmed();
    if(!model.startsWith(make,Qt::CaseInsensitive))model=(make+" "+model).trimmed();
    auto decimal=[](double v){return QString::number(v,'g',3);};
    QStringList settings;
    if(m.focal_length>0)settings<<decimal(m.focal_length)+" mm";
    if(m.aperture>0)settings<<"f/"+decimal(m.aperture);
    if(m.shutter>0){
        const auto d=std::round(1./m.shutter);
        settings<<(m.shutter<=.5 && std::abs(m.shutter*d-1)<.01?
            "1/"+QString::number(d,'f',0):decimal(m.shutter))+" s";
    }
    if(m.iso)settings<<"ISO "+QString::number(m.iso);
    return {{"camera",model},{"lens",QString::fromStdString(m.lens_model).trimmed()},
            {"exposure",settings.join("   ·   ")}};
}
QString rangeText(const ImageBuf& image,const color::RgbColorSpace* target,bool preview){
    if(!target||image.empty())return {};
    auto matrix=color::ColorSpaceToColorSpaceMatrix(color::kRec2020Linear,*target);
    quint64 low=0,high=0;
    int step=preview?4:1;
    for(int y=0;y<image.height();y+=step){
        auto* row=image.data.ptr<cv::Vec3f>(y);
        for(int x=0;x<image.width();x+=step){
            const auto& v=row[x];auto a=color::Mul(matrix,color::Vec3{v[0],v[1],v[2]});
            low+=a[0]<0||a[1]<0||a[2]<0;
            high+=a[0]>1||a[1]>1||a[2]>1;
        }
    }
    double factor=100./(((image.height()+step-1)/step)*((image.width()+step-1)/step));
    return QString("%1<0  %2%    >1  %3%").arg(preview?"≈  ":"").arg(low*factor,0,'f',2).arg(high*factor,0,'f',2);
}
struct Result { QImage after,before;QString note,error,path;Map details; };
Result render(Map item,Map cfg,bool preview,const QString& stateDir){
    Result r;
    auto get=[&](QString k){return cfg.value(k).toString();};
    QStringList files=item["files"].toStringList();
    QString kind=get("kind"),sensor=get("sensor"),format=get("format");
    const bool embed=format=="dng_profile";
    auto fail=[&](QString s){r.error=s;return r;};
    if(embed&&!profiles::canEmbed(cfg))return fail("An embeddable DCP is required / 请载入可嵌入的 DCP");
    bool tri=kind=="tri",native=IsNativeLinearExportFormat(format)||embed;
    bool calibrated=!native&&!get("ccm").isEmpty();
    const bool external=(!native||embed)&&cfg.value("profileEnabled").toBool();
    const bool independent=!native&&cfg.value("flatEnabled").toBool();
    if(files.size()!=(tri?3:1)||kind!=item["kind"]||sensor!=item["sensor"])
        return fail("Input mode changed / 输入模式已改变");
    if(item["id"]!=identity(files))return fail("Source changed / 原片已改变");
    DcpSettings dcp;
    QByteArray icc;
    if(external){
        if(calibrated||!cfg.value("light").toMap().isEmpty())
            return fail("Select one input calibration / 请选择一种输入校准方式");
        const auto info=cfg.value("inputProfile").toMap();
        const auto data=profiles::resolve(info,stateDir);
        if(data.isEmpty())return fail("Input profile missing or damaged / 输入配置丢失或损坏，请重新载入");
        if(info.value("type")=="dcp"){
            if(!ParseDcpSettings(data,&dcp,&r.error))return r;
        }else icc=data;
    }
    CalibrationTransform profile;
    QJsonArray captures;
    if(calibrated||independent){
        const auto single=tri?QJsonObject{}:ReadCaptureJson(PathFromQString(files.front()));
        for(int i=0;i<3;i++){
            auto obj=tri?ReadCaptureJson(PathFromQString(files[i])):single;
            obj["role"]=QStringList{"red","green","blue"}[i];
            captures.append(obj);
        }
    }
    if(calibrated){
        auto b=bytes(get("ccm"));
        if(b.isEmpty()||digest(b)!=get("hash"))return fail("CCM missing or changed / 预设已变更");
        profile.context=QJsonDocument::fromJson(b).object();
        if(profile.context["input_kind"].toString("tri")!=kind)return fail("Wrong light / 光源模式不匹配");
        if(!ReadCalibrationMatrix(profile.context,&profile.matrix,&r.error,&profile.flat,&profile.roots))return r;
        if(!ValidateCalibrationCaptures(profile.context,captures,sensor,&r.error))return r;
    }
    // Resolve only the immutable ID captured when the frame was queued. An
    // explicit flat replaces the preset's spatial gain, not its colour matrix.
    if(independent){
        const auto flatDir=QDir(stateDir).filePath("flat-fields");
        const auto id=cfg.value("flatProfile").toMap().value("id").toString();
        static const QRegularExpression validId("^[a-f0-9]{64}$");
        if(stateDir.isEmpty()||!validId.match(id).hasMatch())
            return fail("Invalid flat reference / 独立平场引用无效，请重新载入");
        QFile archive(QDir(flatDir).filePath(id+".json"));
        if(!archive.open(QIODevice::ReadOnly)||archive.size()>2*1024*1024)
            return fail("Flat missing, reload it / 独立平场不可用，请重新载入");
        const auto data=archive.readAll();
        const auto flat=QJsonDocument::fromJson(data).object();
        if(digest(data)!=id||!UnpackFilmFlat(flat,profile.flat))
            return fail("Flat damaged, reload it / 独立平场损坏，请重新载入");
        QString reason;
        if(flat["input_kind"].toString()!=kind)
            return fail("Flat capture mode mismatch / 独立平场的拍摄模式不匹配");
        if(!ValidateCalibrationCaptures(flat,captures,sensor,&reason))
            return fail("Flat mismatch: check camera, crop, lens, aperture and ISO / 独立平场："+reason);
    }
    CompositeMetadata meta;
    auto mode=preview?DecodeMode::kPreview:DecodeMode::kExport;
    bool factory=!tri&&!calibrated&&!external;
    ImageBuf image;
    color::Mat3 camera{};
    double cameraViewScale=1.;
    if(tri)image=StudioTri(files,sensor,mode,&r.error,&meta);
    else {
        if(format!="tiff")return fail("Single RAW requires TIFF");
        auto p=PathFromQString(files.front());
        meta.representative=ReadCaptureMetadata(p);
        DecodeOptions opts;opts.cameraToSrgb=&camera;
        if(preview)opts.cameraViewScale=&cameraViewScale;
        if(dcp.active())opts.cameraNeutral=&dcp.neutral;
        image=DecodeLinear(p,false,mode,opts);
        image.state=ColorState::kTrichromeNativeLinear;image.color_space=kTrichromeNativeSpace;
    }
    if(image.empty()||image.data.type()!=CV_32FC3)return fail(r.error.isEmpty()?"Unsupported RAW / 无法解码":r.error);
    auto light=cfg.value("light").toMap();
    if(!native&&!light.isEmpty()){
        if(cfg.value("lightLocked").toBool())return fail("Reconfirm the light recipe / 请在光源校准中重新确认配方");
        if(calibrated||!tri)return fail("Use either CCM or RGB balance / CCM 和光源平衡只能启用一项");
        if(!applyLightBalance(image.data,light,files,sensor,&r.error))return r;
    }
    if(preview)r.details=captureInfo(meta.representative);
    r.details["flatSource"]=independent?"independent":profile.flat.active()?"ccm":"none";
    auto cal=LegacySrgbAssumptionCalibration();
    auto asShot=cal;
    if(!tri){
        if(cv::norm(cv::Mat(camera))<1e-8){
            if(!calibrated&&!external)return fail("Camera matrix unavailable / 缺少相机颜色矩阵");
            cameraViewScale=1.;
        }else asShot.native_to_xyz_d65=color::Mul(color::RgbToXyzMatrix(color::kSrgb),camera);
    }
    if(factory)cal=asShot;
    if(!native){
        if(!profile.flat.apply(image.data,preview))return fail("Flat size mismatch / 平场尺寸不匹配");
        // A checked batch can carry the active manual choice. Do not apply
        // it across unrelated cameras/lenses; exact EXIF matches still win.
        auto lensId=item.value("lensId");
        if(item.contains("lensCamera")){
            const auto info=captureInfo(meta.representative);
            if(item.value("lensCamera")!=info.value("camera")||item.value("lensModel")!=info.value("lens"))
                lensId.clear();
        }
        cfg["lens"]=lensId;
        cfg["lensFrame"]=item.value("id");
        auto lens=optics::correct(image.data,meta.representative,cfg,profile.flat.active(),
                                  &r.details,preview&&cfg.value("listLenses").toBool(),item.value("id").toString());
        r.note=QString::fromStdString(meta.representative.model)+"   "+lens;
    }else {
        r.note="Native RGB · CCM / Lens OFF";
        if(preview)optics::correct(image.data,meta.representative,{},false,&r.details);
    }
    // Only edit after sensor-space flat fields and lens correction. Both
    // comparison views and full-resolution exports use these linear pixels.
    if(item.contains("geometry"))FrameGeometry(item.value("geometry").toMap()).apply(image.data);
    if(preview&&(calibrated||external)){
        auto b=ConvertTrichromeNativeToLinearRec2020(ResizeLongEdge(image,2048),asShot);
        if(format=="tiff"){
            b.data*=std::exp2(-std::clamp(cfg["headroom"].toDouble(),0.,4.));
            r.details["beforeRange"]=rangeText(b,color::LookupColorSpace(get("space").toStdString()),true);
        }
        if(!tri)b.data*=cameraViewScale;
        r.before=StudioDisplay(b);
    }
    if(calibrated){
        if(profile.highPrecision())profile.applyRpcc(image.data);
        else cal.native_to_xyz_d65=color::Mul(color::RgbToXyzMatrix(color::kSrgb),profile.matrix);
        cal.measured=true;
    }
    // Exactly one input conversion. Native DCP embedding writes untouched
    // sensor samples and the profile, with a rendered view for comparison.
    if(!native||preview){
        if(!icc.isEmpty()){
            if(!ApplyInputIcc(icc,image.data,&r.error))return r;
            image.state=ColorState::kWorkingLinear;
            image.color_space=kTrichromeWorkingSpace;
        }else if(dcp.active()){
            image=ConvertDcpToLinearRec2020(image,meta,dcp,tri,&r.error);
            if(image.empty())return fail(r.error.isEmpty()?"DCP conversion failed / DCP 转换失败":r.error);
        }else image=ConvertTrichromeNativeToLinearRec2020(image,cal);
    }
    if(external)r.details["inputProfile"]=cfg.value("inputProfile").toMap().value("id");
    if(image.empty())return fail("Color transform failed");
    if(format=="tiff"){
        double gain=std::exp2(-std::clamp(cfg["headroom"].toDouble(),0.,4.));
        if(gain!=1)image.data*=gain;
        auto* target=color::LookupColorSpace(get("space").toStdString());
        if(!target)return fail("Unknown color space");
        auto range=rangeText(image,target,preview);
        if(preview)r.details["range"]=range;
        r.note+="   ·   "+range;
    }
    if(preview){
        if(!tri){
            r.details["cameraViewEV"]=std::log2(cameraViewScale);
            if(factory)image.data*=cameraViewScale;
        }
        r.after=StudioDisplay(image);
        if(r.after.isNull())return fail("Preview unavailable / 预览不可用");
        r.details["after"]=previewHistogram(r.after);
        if(r.before.isNull())r.before=r.after;
        else r.details["before"]=previewHistogram(r.before);
        r.details["pixels"]=r.after.width()*r.after.height();
        return r;
    }
    QFileInfo src(files.first());
    QDir dir(get("output").isEmpty()?src.absolutePath()+"/RGB":get("output"));
    if(!dir.mkpath("."))return fail("Cannot create folder / 无法创建目录");
    QString tail=get("suffix").remove(QRegularExpression(R"([^\p{L}\p{N}_. -])")).left(60);
    QString stem=src.completeBaseName()+tail;
    if(item["watch"].toBool()&&sameDirectory(dir.absolutePath(),src.absolutePath()))
        return fail("Separate input and output / 联机与输出目录相同");
    const auto outputFormat=embed?QStringLiteral("dng_dcp"):format;
    QString ext=IsDngExportFormat(outputFormat)?".dng":".tif";
    QTemporaryDir temp(dir.filePath(".trichrome-XXXXXX"));
    if(!temp.isValid())return fail(temp.errorString());
    QString tmp=temp.filePath("pending"+ext);
    bool ok=format=="tiff"?WriteExport(image,get("space"),16,tmp,&r.error,get("curve"),meta,cfg["zip"].toBool())
        :WriteConfiguredExport(image,outputFormat,"prophoto_linear",16,tmp,&r.error,meta,embed?dcp:DcpSettings{});
    if(!ok||QFileInfo(tmp).size()<=0)return fail(r.error.isEmpty()?"Export failed":r.error);
    if(item["id"]!=identity(files))return fail("Source changed during export");
    for(int n=0;n<100000;n++){
        auto dest=dir.filePath(stem+(n?"_"+QString::number(n):QString())+ext);
        if(QFile::exists(dest))continue;
        QFile output(tmp);if(!output.rename(dest))return fail(output.errorString());
        r.path=dest;r.error.clear();
        const auto warning=FormatRawQualityWarning(image,dest);
        if(!warning.isEmpty())r.note+=" "+warning;
        return r;
    }
    return fail("Too many duplicates");
}
Result safeRender(Map m,Map c,bool preview,const QString& stateDir){
    try{return render(m,c,preview,stateDir);}
    catch(const std::exception& e){Result r;r.error=QString::fromUtf8(e.what());return r;}
    catch(...){Result r;r.error="Processing failed";return r;}
}
bool raw(QString path){
    static const QStringList types=QString("arw raf nef nrw dng cr2 cr3 crw rw2 orf pef srw raw iiq 3fr fff erf mos mrw sr2 rwl dcr x3f").split(' ');
    QFileInfo f(path);
    return f.isFile()&&f.size()>0&&!f.fileName().startsWith('.')&&types.contains(f.suffix().toLower());
}
QStringList scan(QString directory){
    QStringList list;
    for(auto f:QDir(directory).entryInfoList(QDir::Files|QDir::NoSymLinks))
        if(raw(f.absoluteFilePath()))list<<f.absoluteFilePath();
    return list;
}
}
Studio::Studio(TrichromeImageProvider* p,QString dir):provider(p){
    if(dir.isEmpty())return;
    const auto savedTone=QSettings().value(toneKey).toString();
    if(validTone(savedTone))tone=savedTone;
    QDir().mkpath(dir);file=dir+"/studio05.json";
    stateDirectory=QDir(dir).absolutePath();
    previews.setMaxThreadCount(1);exports.setMaxThreadCount(1);
    config={{"kind","tri"},{"sensor","bayer"},{"order","RGB"},{"format","dng"},{"space","prophoto_linear"},{"curve","1.0"},
        {"suffix","_rgb"},{"interval",2},{"zh",QLocale::system().language()==QLocale::Chinese},{"include",false}};
    auto state=QJsonDocument::fromJson(bytes(file)).toVariant().toMap();
    auto saved=state["config"].toMap();
    config.insert(saved);
    // Including existing files is an explicit opt-in for this folder/session.
    config["include"]=false;
    // Migrate the old manual/auto selector once. Subsequent explicit switch
    // choices survive restarts and are not changed while flipping through frames.
    if(!config.value("lensDefaultsV2").toBool()){
        for(auto key:{"dist","ca","vig"})config[key]=true;
        config["lensDefaultsV2"]=true;
    }
    config.remove("autoLens");config.remove("lens");config.remove("lensFrame");
    if(!config.value("light").toMap().empty())config["lightLocked"]=true;
    presets=state["recipes"].toMap();
    for(auto key:state["seen"].toStringList())seen.insert(key);
    completed=state["completed"].toMap();
    for(auto it=completed.begin();it!=completed.end();){
        auto v=it.value().toMap();
        const QFileInfo output(v["path"].toString());
        // A detached output disk is not evidence that the user deleted a file.
        if(readableDirectory(output.absolutePath())&&
           (!output.exists()||stamp(output.absoluteFilePath())!=v["stamp"].toString())){
            for(auto key:v["inputs"].toStringList())seen.remove(key);
            it=completed.erase(it);
        }else ++it;
    }
    jobs=state["jobs"].toList();
    scheduledCount=jobs.size();
    for(auto job:jobs){
        Map m=job.toMap()["row"].toMap();
        m["thumb"]=0;m["status"]="queued";items<<m;
    }
    for(const auto& p:state["pending"].toStringList())
        if(raw(p)||!readableDirectory(QFileInfo(p).absolutePath()))pending<<p;
    if(!jobs.empty()){pause=true;active=0;QTimer::singleShot(0,this,&Studio::refresh);}
    connect(&timer,&QTimer::timeout,this,&Studio::poll);
}
Studio::~Studio(){timer.stop();previews.waitForDone();exports.waitForDone();}
void Studio::setUiTone(const QString& value){
    // Appearance is local to the user, outside recipes and queued renders.
    if(!validTone(value)||tone==value)return;
    tone=value;
    QSettings().setValue(toneKey,tone);
    emit uiToneChanged();
}
void Studio::reportFailure(QString area,QString message){
    msg=message;
    emit changed();
    emit operationFailed(area,message);
}
void Studio::save(){
    QSaveFile out(file);
    QByteArray data=QJsonDocument::fromVariant(Map{{"completed",completed},{"pending",pending},{"config",config},{"recipes",presets},{"jobs",jobs},{"seen",QStringList(seen.values())}}).toJson(QJsonDocument::Compact);
    if(!out.open(QIODevice::WriteOnly)||out.write(data)!=data.size()||!out.commit()){
        msg="Cannot save queue / 无法保存队列";
        if(!queueSaveFailed)emit operationFailed("queue",msg);
        queueSaveFailed=true;
    }else if(queueSaveFailed){
        queueSaveFailed=false;
        emit operationResumed("queue");
    }
    emit changed();
}
QString Studio::profileKind(QString p){auto obj=QJsonDocument::fromJson(bytes(p)).object();return obj.isEmpty()?"?":obj["input_kind"].toString("tri");}
Map Studio::snapshot()const{
    auto c=config;
    if(!c["ccm"].toString().isEmpty())c["hash"]=digest(bytes(c["ccm"].toString()));
    return c;
}
// Work on a display-sized, uncropped frame while dragging. The original
// row, its cache and any queued exports stay valid until the user applies.
void Studio::prepareCrop(){
    endCrop();
    if(active<0||active>=items.size()||!rev)return;
    auto row=items.at(active).toMap();
    FrameGeometry g(row.value("geometry").toMap());
    if(g.angle==0 && g.crop==QRectF(0,0,1,1)){
        // The provider can reuse the visible preview, including quarter turns.
        cropRev=++serial;
        emit cropSourceChanged();
        return;
    }
    g.angle=0;
    g.edit("uncrop");
    row["geometry"]=g.toMap();
    const int generation=cropGeneration,revision=rev;
    previews.start([this,row,request=snapshot(),generation,revision]{
        const auto result=safeRender(row,request,true,stateDirectory);
        QMetaObject::invokeMethod(this,[this,generation,revision,image=result.after,error=result.error]{
            if(generation!=cropGeneration)return;
            if(revision!=rev||image.isNull()){
                cropRev=-1;
                emit cropSourceChanged();
                if(!error.isEmpty())emit operationFailed("preview",error);
                return;
            }
            provider->setCropSource(image);
            cropRev=++serial;
            emit cropSourceChanged();
        },Qt::QueuedConnection);
    },1);
}

void Studio::endCrop(){
    ++cropGeneration;
    provider->setCropSource({});
    if(cropRev!=0){
        cropRev=0;
        emit cropSourceChanged();
    }
}

bool Studio::applyFrameCrop(const QRectF& rect,double angle){
    if(active<0||active>=items.size()||!rev||cropRev<=0||
       !FrameGeometry::valid(rect)||!FrameGeometry::validAngle(angle))return false;
    FrameGeometry g(items.at(active).toMap().value("geometry").toMap());
    // The editor shows the whole oriented source, including on re-entry.
    g.crop=rect;
    g.angle=angle;
    return setFrameGeometry(g.toMap(),"crop");
}

bool Studio::editFrame(QString action){
    if(active<0||active>=items.size())return false;
    FrameGeometry g(items.at(active).toMap().value("geometry").toMap());
    return g.edit(action)&&setFrameGeometry(g.toMap(),action);
}

bool Studio::cropFrame(double x,double y,double width,double height){
    if(active<0||active>=items.size())return false;
    FrameGeometry g(items.at(active).toMap().value("geometry").toMap());
    return g.select({x,y,width,height})&&setFrameGeometry(g.toMap(),"crop");
}

bool Studio::setFrameGeometry(const Map& geometry,const QString& action){
    auto row=items.at(active).toMap();
    if(row.value("geometry").toMap()==geometry)return true;
    auto* cached=previewCache.object(active);
    const bool quick=rev&&cached&&cached->stamp==previewStamp(row,config,stateDirectory)
        &&(action=="left"||action=="right"||action=="horizontal"||action=="vertical");
    previousGeometry.remove(active);
    replaceFrameGeometry(active,geometry);
    row=items.at(active).toMap();
    if(quick){
        // Quarter turns and flips preserve both the histogram and range.
        // Reuse display pixels instead of decoding a large RAW on each click.
        QTransform change;
        if(action=="left"||action=="right")change.rotate(action=="left"?-90:90);
        else change.scale(action=="horizontal"?-1:1,action=="vertical"?-1:1);
        const bool shared=cached->before.cacheKey()==cached->after.cacheKey();
        cached->after=cached->after.transformed(change);
        cached->before=shared?cached->after:cached->before.transformed(change);
        cached->stamp=previewStamp(row,config,stateDirectory);
        provider->setThumbnail(active,cached->after);
        row["thumb"]=++serial;
        items[active]=row;
        showPreview(*cached);
        emit changed();
    }else{
        // A crop needs a fresh decode to preserve the available preview detail.
        previewCache.remove(active);
        select(active);
    }
    return true;
}

void Studio::replaceFrameGeometry(int index,const Map& geometry){
    auto row=items.at(index).toMap();
    if(geometry.isEmpty())row.remove("geometry");
    else row["geometry"]=geometry;
    if(row.value("status")!="queued"){
        row["status"]="ready";
        row.remove("error");row.remove("report");row.remove("output");
    }
    row["thumb"]=0;
    items[index]=row;
}

void Studio::refreshEditedFrames(bool activeChanged){
    if(activeChanged)select(active);
    else{
        emit changed();
        processPreview();
    }
}

// Only copy normalized geometry. A second application is idempotent. Each
// frame keeps its own files, lens metadata, check mark and queued snapshot.
int Studio::syncGeometry(){
    if(active<0||active>=items.size())return 0;
    const auto geometry=items.at(active).toMap().value("geometry").toMap();
    QMap<int,Map> prior;
    for(int i=0;i<items.size();++i){
        if(i==active)continue;
        const auto row=items.at(i).toMap();
        if(!row.value("checked").toBool())continue;
        const auto old=row.value("geometry").toMap();
        if(old==geometry)continue;
        prior.insert(i,old);
        replaceFrameGeometry(i,geometry);
        previewCache.remove(i);
        if(!todo.contains(i))todo<<i;
    }
    if(prior.isEmpty())return 0;
    previousGeometry=std::move(prior);
    syncedGeometry=geometry;
    refreshEditedFrames(false);
    return previousGeometry.size();
}

int Studio::undoGeometrySync(){
    int count=0;
    bool activeChanged=false;
    for(auto it=previousGeometry.cbegin();it!=previousGeometry.cend();++it){
        const int i=it.key();
        if(i>=items.size()||items.at(i).toMap().value("geometry").toMap()!=syncedGeometry)continue;
        replaceFrameGeometry(i,it.value());
        previewCache.remove(i);
        if(!todo.contains(i))todo<<i;
        activeChanged|=i==active;
        ++count;
    }
    previousGeometry.clear();
    if(count)refreshEditedFrames(activeChanged);
    return count;
}

void Studio::chooseLens(QString frameId,QString lensId){
    if(active<0||active>=items.size()||!rev||previewDetails.value("match")=="found")return;
    auto row=items[active].toMap();
    if(row.value("id")!=frameId||row.value("lensId").toString()==lensId)return;
    const auto choices=previewDetails.value("lensOptions").toList();
    if(!lensId.isEmpty()&&std::none_of(choices.cbegin(),choices.cend(),[&](const QVariant& entry){
        return entry.toMap().value("id")==lensId;
    }))return;
    if(lensId.isEmpty()){
        row.remove("lensId");row.remove("lensCamera");row.remove("lensModel");
    }else{
        row["lensId"]=lensId;
        row["lensCamera"]=previewDetails.value("camera");
        row["lensModel"]=previewDetails.value("lens");
    }
    previewCache.remove(active);
    row["thumb"]=0;
    items[active]=row;
    select(active);
}
void Studio::loadFlat(QStringList paths,QString order){
    if(buildingFlat)return;
    if(watching()||IsNativeLinearExportFormat(config["format"].toString())||config["format"]=="dng_profile"){
        emit flatRejected("Stop watching and choose a rendered format / 请先停止联机并选择非原生输出格式");
        return;
    }
    const auto kind=config["kind"].toString(),sensor=config["sensor"].toString();
    if(paths.size()!=(kind=="tri"?3:1)){
        emit flatRejected(kind=="tri"?"Select three RGB flat RAWs / 请选择三张 RGB 平场 RAW":
                                      "Select one flat RAW / 请选择一张平场 RAW");
        return;
    }
    QStringList files;
    for(const auto& path:paths){
        const auto f=QFileInfo(local(path)).canonicalFilePath();
        if(!raw(f)||files.contains(f)){
            emit flatRejected("Select distinct, readable flat RAWs / 请选择不同且可读取的平场 RAW");
            return;
        }
        files<<f;
    }
    // Decode once off the UI thread, then keep only a content-addressed
    // reference in recipes and pending jobs. Never overwrite a different map.
    buildingFlat=true;
    emit changed();
    previews.start([this,files,kind,sensor,order]{
        studioflat::Result result;
        QString id;
        try {
            const auto initial=identity(files);
            result=studioflat::build(files,kind,sensor,order);
            if(!result.ask&&result.error.isEmpty()){
                if(initial!=identity(files)||result.profile.isEmpty()){
                    result.error="Flat changed or invalid / 平场源文件已改变或不可用";
                }else{
                    const auto data=QJsonDocument(result.profile).toJson(QJsonDocument::Compact);
                    id=digest(data);
                    const auto flatDirectory=QDir(stateDirectory).filePath("flat-fields");
                    QSaveFile out(QDir(flatDirectory).filePath(id+".json"));
                    if(stateDirectory.isEmpty()||!QDir().mkpath(flatDirectory)||
                       !out.open(QIODevice::WriteOnly)||out.write(data)!=data.size()||!out.commit())
                        result.error="Cannot save flat / 无法保存平场数据";
                }
            }
        }catch(...){result.error="Could not read flat RAW / 平场 RAW 读取失败";}
        QMetaObject::invokeMethod(this,[this,kind,sensor,id,result]{
            buildingFlat=false;
            if(!result.error.isEmpty())msg=result.error;
            else if(kind!=config["kind"]||sensor!=config["sensor"]||watching()||
                    IsNativeLinearExportFormat(config["format"].toString())||config["format"]=="dng_profile")
                msg="Capture settings changed, reload the flat / 拍摄设置已变更，请重新载入平场";
            else if(result.ask){
                emit changed();
                emit flatOrderRequired(result.files);
                return;
            }else{
                config["flatProfile"]=Map{{"id",id},{"files",result.files}};
                config["flatEnabled"]=true;
                msg="Independent flat loaded / 独立平场已载入";
                refresh();save();return;
            }
            emit changed();
            emit flatRejected(msg);
        },Qt::QueuedConnection);
    });
}
void Studio::clearFlat(){
    if(buildingFlat)return;
    // Other recipes or paused exports may still refer to the saved gains.
    config.remove("flatProfile");
    config.remove("flatEnabled");
    msg.clear();refresh();save();
}
void Studio::loadInputProfile(QString path){
    if(loadingProfile)return;
    if(buildingFlat||watching()){
        profileMessage="Finish the flat or stop watching first / 请先完成平场处理或停止联机";
        emit changed();emit operationFailed("profile",profileMessage);return;
    }
    emit operationResumed("profile");
    loadingProfile=true;
    profileMessage.clear();
    const int token=epoch,index=active;
    const auto row=items.value(active).toMap();
    const auto sensor=config.value("sensor").toString();
    const auto kind=config.value("kind").toString();
    emit changed();
    previews.start([this,path=local(path),sensor,kind,token,index,row]{
        QString error;
        Map info;
        try{
            info=profiles::importFile(path,stateDirectory,row.value("files").toStringList(),sensor,&error);
        }catch(...){error="Cannot read input profile / 无法读取输入配置";}
        QMetaObject::invokeMethod(this,[this,error,info,sensor,kind,token,index]{
            loadingProfile=false;
            if(info.isEmpty()){
                profileMessage=error.isEmpty()?"Invalid input profile / 无效的输入配置":error;
            }else if(token!=epoch||index!=active||sensor!=config.value("sensor")||kind!=config.value("kind")||watching()){
                profileMessage="Selection changed, load again / 当前帧或设置已改变，请重新载入";
            }else{
                config["inputProfile"]=info;
                // Commit the replacement only after parsing and matching it.
                config.remove("profileEnabled");
                set("profileEnabled",true);
                return;
            }
            emit changed();
            emit operationFailed("profile",profileMessage);
        },Qt::QueuedConnection);
    });
}
void Studio::clearInputProfile(){
    if(loadingProfile)return;
    emit operationResumed("profile");
    profileMessage.clear();
    config.remove("inputProfile");
    config.remove("profileEnabled");
    if(config.value("format")=="dng_profile")config["format"]="dng_dcp";
    // Recipes and paused jobs may still reference the archived bytes.
    refresh();save();
}
void Studio::set(QString k,QVariant v){
    if(k=="flatProfile"||k=="inputProfile")return;
    if(k=="format"&&v=="dng_profile"&&!profiles::canEmbed(config))return;
    if(k=="profileEnabled"){
        if(loadingProfile||config.value("inputProfile").toMap().isEmpty())return;
        v=v.toBool();
        profileMessage.clear();
    }
    if(k=="flatEnabled"&&(buildingFlat||config.value("flatProfile").toMap().isEmpty()))return;
    if(k=="light"&&v.metaType()==QMetaType::fromType<QJSValue>())v=v.value<QJSValue>().toVariant();
    if(k=="output"||k=="hot")v=local(v.toString());
    if(k=="output"&&watching()&&sameDirectory(v.toString(),config["hot"].toString())){
        reportFailure("output","Separate input and output / 输出目录不能与联机目录相同");return;
    }
    if(k=="ccm"&&v.toString().isEmpty()&&config.contains("ccm")){config.remove("ccm");refresh();save();return;}
    if(k=="light")config.remove("lightLocked");
    else if(config.value(k)==v)return;
    bool capture=k=="kind"||k=="sensor"||k=="order"||k=="group";
    if(capture&&(!items.empty()||!jobs.empty()||!pending.empty())){reportFailure("clear","Clear frames first / 请先清空胶片带");return;}
    if(k=="hot"&&!pending.empty()){reportFailure("clear","Clear pending frames first / 请先清空待配组");return;}
    if(capture||k=="hot"){timer.stop();previous.clear();pending.clear();}
    if(k=="kind"){emit operationResumed("import");msg.clear();}
    if(k=="output")emit operationResumed("output");
    config[k]=v;
    if(k=="kind"||k=="sensor"){
        config.remove("ccm");config.remove("flatProfile");config.remove("flatEnabled");
        config.remove("inputProfile");config.remove("profileEnabled");profileMessage.clear();
    }
    if(k=="profileEnabled"&&v.toBool()){
        config.remove("ccm");config.remove("light");config.remove("lightLocked");
    }
    if((k=="ccm"&&!v.toString().isEmpty())||(k=="light"&&!v.toMap().isEmpty())){
        config.remove("profileEnabled");
        profileMessage.clear();
    }
    if(config.value("format")=="dng_profile"&&!profiles::canEmbed(config))
        config["format"]="dng_dcp";
    if(k=="kind"||k=="sensor"||(k=="ccm"&&!v.toString().isEmpty()))config.remove("light");
    if(k=="light"&&!v.toMap().isEmpty())config.remove("ccm");
    if(k=="kind"&&v=="tri")config["format"]="dng";
    if(config["kind"]!="tri"){config["format"]="tiff";config["sensor"]="bayer";}
    if(k=="interval"&&watching())timer.setInterval(1000*v.toInt());
    if(QStringList{"ccm","light","lightLocked","dist","ca","vig","format","headroom","space","flatEnabled","profileEnabled"}.contains(k))refresh();
    save();
}
void Studio::recipe(QString name,QString action){
    if(buildingFlat)return;
    name=name.trimmed();if(name.isEmpty())return;
    if(action=="save")presets[name]=config;
    if(action=="delete")presets.remove(name);
    if(action=="load"&&presets.contains(name)){
        auto next=presets[name].toMap();
        for(auto k:{"kind","sensor","order","group"})
            if((items.size()||pending.size())&&next[k]!=config[k]){reportFailure("clear","Clear frames first / 请先清空胶片带");return;}
        if(!pending.isEmpty()){reportFailure("clear","Clear pending first / 请先清空待配组");return;}
        next.remove("autoLens");next.remove("lens");next.remove("lensFrame");
        for(auto key:{"dist","ca","vig"})if(!next.contains(key))next[key]=true;
        next["lensDefaultsV2"]=true;
        if(!next.value("light").toMap().empty())next["lightLocked"]=true;
        timer.stop();previous.clear();profileMessage.clear();next["zh"]=config["zh"];config=next;refresh();
    }
    save();
}
void Studio::watch(bool on){
    if(on){startTether(config["hot"].toString());return;}
    timer.stop();previous.clear();ignored.clear();
    watchOffline=false;
    emit operationResumed("watch");
    save();
}
void Studio::startTether(QString url){
    if(buildingFlat||url.isEmpty())return;
    const auto folder=local(url);
    // Validate before switching so a rejected choice leaves the old session intact.
    const auto currentFolder=config["hot"].toString();
    const bool changing=folder!=currentFolder&&!sameDirectory(folder,currentFolder);
    if(!pending.empty()&&changing){
        reportFailure("clear","Clear pending frames first / 请先清空待配组");return;
    }
    if(!readableDirectory(folder)){
        reportFailure("watch",offlineMessage);return;
    }
    if(sameDirectory(folder,config["output"].toString())){
        reportFailure("watch","Separate input and output / 输出目录不能与联机目录相同");return;
    }
    if(!changing&&watching())return;
    watchOffline=false;
    emit operationResumed("watch");
    timer.stop();previous.clear();ignored.clear();
    if(changing)config["include"]=false;
    config["hot"]=folder;
    msg.clear();
    // Initial files are skipped for this session only; they were not imported.
    if(!config["include"].toBool())for(const auto& s:scan(folder))ignored.insert(digest(stamp(s).toUtf8()));
    timer.start(std::max(1,config["interval"].toInt())*1000);poll();
    save();
}
bool Studio::isFlatSource(const QString& path)const{
    const auto refs=config.value("flatProfile").toMap().value("files").toStringList();
    if(refs.isEmpty())return false;
    const QFileInfo input(path);
    for(const auto& ref:refs)if(input==QFileInfo(ref))return true;
    return false;
}
void Studio::poll(){
    QSet<QString> next;
    QStringList fresh;
    const auto folder=config["hot"].toString();
    if(!readableDirectory(folder)){
        // Require two fresh observations after a drive is reconnected.
        previous.clear();
        if(!watchOffline){
            watchOffline=true;
            reportFailure("watch",offlineMessage);
        }
        return;
    }
    if(watchOffline){
        watchOffline=false;
        emit operationResumed("watch");
    }
    if(sameDirectory(folder,config["output"].toString())){
        timer.stop();reportFailure("watch","Separate input and output / 联机已停止，请分开目录");return;
    }
    if(msg==offlineMessage){msg.clear();emit changed();}
    for(auto p:scan(folder)){
        if(isFlatSource(p))continue;
        auto key=digest(stamp(p).toUtf8());
        if(seen.contains(key)||ignored.contains(key))continue;
        next<<key;
        if(previous.contains(key)){
            if(!ReadCaptureMetadata(PathFromQString(p)).available){
                msg="Waiting for RAW / 等待可读文件: "+p;emit changed();continue;
            }
            fresh<<p;ignored.insert(key);
        }
    }
    previous=next;
    if(!fresh.empty())accept(fresh,true);
}
void Studio::add(QStringList list){
    if(buildingFlat)return;
    if(watching()){reportFailure("watch","Stop watch first / 请先停止联机");return;}
    QStringList paths;
    bool directory=false;
    for(auto s:list){
        s=local(s);
        if(QFileInfo(s).isDir()){directory=true;paths<<scan(s);}
        else if(raw(s))paths<<s;
    }
    if(paths.empty()){reportFailure(directory?"folder":"files","No RAW / 未找到 RAW");return;}
    emit operationResumed("import");
    accept(paths,false);
}
void Studio::accept(QStringList paths,bool hot){
    QStringList offline;
    for(const auto& p:pending){
        if(raw(p))paths<<p;
        else if(!readableDirectory(QFileInfo(p).absolutePath()))offline<<p;
    }
    pending=offline;paths.removeDuplicates();
    paths.removeIf([this](const QString& p){return isFlatSource(p);});
    for(auto row:items){
        auto old=row.toMap();
        auto originals=old["files"].toStringList();
        if(identity(originals)==old["id"])for(auto p:originals)paths.removeAll(p);
    }
    const auto grouping=config.value("group").toString();
    QCollator order;order.setNumericMode(true);
    std::sort(paths.begin(),paths.end(),[&](QString a,QString b){
        if(grouping=="date"&&QFileInfo(a).lastModified()!=QFileInfo(b).lastModified())
            return QFileInfo(a).lastModified()<QFileInfo(b).lastModified();
        return order.compare(a,b)<0;
    });
    int first=items.size();
    bool tri=config["kind"]=="tri";
    const bool autoQueue=config["auto"].toBool();
    const auto importRecipe=autoQueue?snapshot():Map{};
    auto insert=[&](QStringList group){
        Map row{{"files",group},{"kind",config["kind"]},{"sensor",config["sensor"]},
                {"id",identity(group)},{"name",QFileInfo(group[0]).fileName()},
                {"checked",true},{"status","ready"},{"thumb",0}};
        row["watch"]=hot;
        if(hot)for(auto p:group)seen.insert(digest(stamp(p).toUtf8()));
        items<<row;
        todo<<items.size()-1;
        if(autoQueue)schedule(items.size()-1,importRecipe);
    };
    QMap<QString,QMap<QChar,QStringList>> labeled;
    QStringList other;
    int skippedMix=0,skippedWhite=0;
    static const QRegularExpression re("(?i)(?:[_ -](?:[0-9]+))?[_ -](R|G|B|W|White|RGB)(?:\\(\\d+\\))?$");
    // Prefer a literal group ID (scan_001_R/G/B) over an optional
    // per-exposure number (frame_3_R, frame_4_G, frame_5_B).
    QHash<QString,QSet<QChar>> exact;
    auto prefix=[](const QString& p,const QRegularExpressionMatch& m){
        return QFileInfo(p).path()+"/"+QFileInfo(p).completeBaseName().left(m.capturedStart(1)-1);
    };
    if(tri)for(const auto& p:paths){
        auto match=re.match(QFileInfo(p).completeBaseName());
        auto tag=match.captured(1).toUpper();
        if(tag.size()==1&&QStringLiteral("RGB").contains(tag))exact[prefix(p,match)]<<tag[0];
    }
    for(const auto& p:paths){
        // Single exposures use the light selected by the user. Only the
        // three-shot grouper needs to interpret channel labels.
        if(!tri){
            insert({p});
            continue;
        }
        auto base=QFileInfo(p).completeBaseName();
        auto match=re.match(base);
        auto tag=match.captured(1).toUpper();
        bool split=tag=="R"||tag=="G"||tag=="B";
        if(split){
            auto literal=prefix(p,match);
            auto id=exact[literal].size()>1?literal:QFileInfo(p).path()+"/"+base.left(match.capturedStart());
            labeled[id][tag.front()]<<p;
        }
        else if(tag.isEmpty())other<<p;
        else{
            // A tagged single exposure is not a missing channel. Keeping it
            // in pending would prevent switching to the correct input mode.
            if(tag=="RGB")++skippedMix;
            else ++skippedWhite;
        }
    }
    for(auto set:labeled){
        if(set['R'].size()==1&&set['G'].size()==1&&set['B'].size()==1){
            QStringList g{set['R'][0],set['G'][0],set['B'][0]};
            QList<int> numbers;
            for(auto p:g){
                auto match=re.match(QFileInfo(p).completeBaseName());
                bool ok=false;
                int n=match.captured(0).mid(1,match.capturedStart(1)-match.capturedStart()-2).toInt(&ok);
                if(ok)numbers<<n;
            }
            std::sort(numbers.begin(),numbers.end());
            if(numbers.size()==3&&numbers[0]!=numbers[2]&&
               !(numbers[0]+1==numbers[1]&&numbers[1]+1==numbers[2]))pending<<g;
            else insert(g);
        }
        else for(auto list:set)pending<<list;
    }
    QString roles=config["order"].toString();
    if(roles.size()!=3||!roles.contains('R')||!roles.contains('G')||!roles.contains('B'))roles="RGB";
    // Untagged shots only. Preserve the explicit name/mtime modes and the
    // user's lamp order. Older workspaces have no "group" setting.
    const bool byCapture=grouping!="name"&&grouping!="date";
    QHash<QString,qint64> times;
    if(byCapture&&other.size()>=3){
        for(const auto& path:other){
            if(auto ms=studioCaptureMillis(path))times.insert(path,*ms);
        }
        // One consistent sort key per batch. For equal or unavailable times
        // retain the natural order (e.g. DSC9, DSC10, DSC11).
        if(times.size()==other.size())
            std::stable_sort(other.begin(),other.end(),[&](const QString& a,const QString& b){
                return times.value(a)<times.value(b);
            });
    }
    QString issue;
    while(other.size()>=3){
        if(byCapture||hot){
            issue=checkExposureSequence(other,times,hot);
            // Stop here, not one file later: shifting the window could pass
            // the next frame's red exposure to the blue channel.
            if(!issue.isEmpty())break;
        }
        insert({other[roles.indexOf('R')],other[roles.indexOf('G')],other[roles.indexOf('B')]});
        other.remove(0,3);
    }
    pending<<other;
    if(hot)for(auto p:pending)seen.insert(digest(stamp(p).toUtf8()));
    const int added=items.size()-first;
    msg=QString("+%1").arg(added);
    if(!issue.isEmpty()){
        msg=issue;
        emit operationFailed("sequence",msg);
    }else if(tri&&!hot){
        const int skipped=skippedMix+skippedWhite;
        if(skipped){
            msg=added
                ? QString("RGB groups imported: %1. Single shots skipped: %2. / "
                          "已导入 %1 组三色原片，跳过 %2 张单拍文件。").arg(added).arg(skipped)
                : QString("Single shots skipped: %1. Trichrome needs one R, one G and one B. / "
                          "已跳过 %1 张单拍文件。三拍合成需要 R、G、B 各一张。").arg(skipped);
            emit operationFailed(!skippedWhite?"mixedFiles":!skippedMix?"whiteFiles":"singleFiles",msg);
        }else if(!pending.isEmpty()&&!paths.isEmpty()){
            msg=QString("%1 file(s) still unpaired. Check the R, G and B filenames and sequence. / "
                        "还有 %1 张未配组，请检查 R、G、B 文件名和拍摄序号。").arg(pending.size());
            emit operationFailed("unpaired",msg);
        }
    }else if(hot&&pending.isEmpty())emit operationResumed("import");
    if(items.size()>first)select(first);
    save();pump();
}
void Studio::refresh(){
    epoch++;anticipate=-1;todo.clear();previewCache.clear();provider->clearThumbnails();
    for(int i=0;i<items.size();++i){
        auto row=items[i].toMap();row["thumb"]=0;items[i]=row;todo<<i;
    }
    if(active>=0)select(active);
    else{
        rev=displayRev=0;note.clear();provider->clearPreview();
        previewDetails.clear();emit detailsChanged();emit changed();
    }
}
void Studio::showPreview(const Preview& value){
    provider->setPreview(value.after,value.before);
    rev=displayRev=++serial;
    previewDetails=value.details;note=value.note;
    emit detailsChanged();
}
void Studio::select(int i){
    if(i<0||i>=items.size())return;
    emit operationResumed("preview");
    // Once thumbnails have finished, look just one frame ahead in the
    // direction of travel, on the same single worker as ordinary previews.
    anticipate=(active<0||active==i)?-1:i+(i>active?1:-1);
    active=i;
    const auto* cached=previewCache.object(i);
    if(cached&&cached->stamp==previewStamp(items[i].toMap(),config,stateDirectory)){
        showPreview(*cached);
    }else{
        // The previous image may remain as a dim loading backdrop. Its
        // metadata, histogram and comparison tools are never active here.
        previewCache.remove(i);
        rev=0;note.clear();previewDetails.clear();emit detailsChanged();
    }
    emit changed();processPreview();
}
void Studio::processPreview(){
    if(loading)return;
    // Resolve only the latest requested frame first. A fast scroll must not
    // enqueue a new full preview for every intermediate frame.
    int i=active;
    if(i<0||rev||!note.isEmpty()){
        const int next=anticipate;
        anticipate=-1;
        if(next>=0&&next<items.size()&&!previewCache.contains(next))
            i=next;
        else{
            if(todo.empty())return;
            i=todo.contains(active+1)?active+1:todo.contains(active-1)?active-1:todo.first();
        }
    }
    todo.removeAll(i);
    const int token=epoch;
    auto row=items[i].toMap(),request=snapshot();
    request["listLenses"]=true;
    loading=true;
    previews.start([this,row,request,i,token]{
        const auto stamp=previewStamp(row,request,stateDirectory);
        auto r=safeRender(row,request,true,stateDirectory);
        QMetaObject::invokeMethod(this,[this,r,i,token,stamp,geometry=row.value("geometry")]{
            loading=false;
            if(token==epoch&&items[i].toMap().value("geometry")==geometry){
                auto m=items[i].toMap();
                if(!r.after.isNull()){
                    provider->setThumbnail(i,r.after);m["thumb"]=++serial;
                    // Do not let a long background thumbnail pass evict the
                    // current frame and its immediate neighbours.
                    if(std::abs(active-i)<=2){
                        Preview value{r.after,r.before,r.details,r.note,stamp};
                        const auto size=r.after.sizeInBytes()+
                            (r.before.cacheKey()==r.after.cacheKey()?0:r.before.sizeInBytes());
                        previewCache.insert(i,new Preview(value),std::max<qsizetype>(16*1024,(size+1023)/1024));
                        if(active==i)showPreview(value);
                    }
                }else if(active==i){
                    rev=displayRev=0;provider->clearPreview();
                    note=r.error.isEmpty()?QStringLiteral("Preview unavailable / 预览不可用"):r.error;
                    emit operationFailed("preview",note);
                }
                m["warning"]=r.error;items[i]=m;
                emit changed();
            }
            processPreview();
        },Qt::QueuedConnection);
    });
}
void Studio::check(int a,int b,bool value){
    if(a>b)std::swap(a,b);
    for(int i=std::max(a,0);i<=b&&i<items.size();++i){auto m=items[i].toMap();m["checked"]=value;items[i]=m;}
    emit changed();
}
void Studio::clear(int i){
    if(!jobs.empty()||watching())return;
    emit operationResumed("clear");
    emit operationResumed("preview");
    previousGeometry.clear();
    if(i<0){
        emit operationResumed("import");
        for(auto p:pending)seen.remove(digest(stamp(p).toUtf8()));
        items.clear();pending.clear();save();
    }else if(i<items.size())items.removeAt(i);
    active=std::min(active,int(items.size())-1);msg.clear();
    displayRev=0;provider->clearPreview();refresh();
}
void Studio::schedule(int i,const Map& recipe,bool useCurrentLens){
    auto m=items[i].toMap();
    if(m["status"]=="queued")return;
    m["status"]="queued";m.remove("error");items[i]=m;
    if(useCurrentLens&&active>=0&&active!=i){
        const auto source=items[active].toMap();
        // Only the queued copy changes. Never copy files, IDs, check marks,
        // EXIF data or output paths from the current frame.
        for(auto key:{"lensId","lensCamera","lensModel"}){
            if(source.contains(key))m[key]=source.value(key);else m.remove(key);
        }
    }
    if(jobs.isEmpty())scheduledCount=0;
    ++scheduledCount;
    jobs<<Map{{"row",m},{"recipe",recipe}};
}
void Studio::enqueue(QString scope){
    if(buildingFlat||loadingProfile)return;
    emit operationResumed("export");
    exportFailureShown=false;
    // One immutable capture of CCM content hash, profile and flat archive
    // IDs, lens switches and output settings for the entire button press.
    const auto recipe=snapshot();
    for(int i=0;i<items.size();i++){
        auto row=items[i].toMap();
        if(scope=="all"||(scope=="current"&&i==active)||(scope=="selected"&&row["checked"].toBool())
            ||(scope=="retry"&&row["status"]=="error"))schedule(i,recipe,scope=="selected");
    }
    save();pump();
}
void Studio::hold(bool on){pause=on;emit changed();pump();}
void Studio::pump(){
    if(pause||writing||jobs.empty())return;
    writing=true;
    auto job=jobs.first().toMap(),row=job["row"].toMap(),req=job["recipe"].toMap();
    emit changed();
    exports.start([this,row,req]{
        auto result=safeRender(row,req,false,stateDirectory);
        QMetaObject::invokeMethod(this,[this,row,result]{
            if(result.error.isEmpty()){
                QStringList keys;
                for(auto p:row["files"].toStringList())keys<<digest(stamp(p).toUtf8());
                completed[row["id"].toString()]=Map{{"path",result.path},{"stamp",stamp(result.path)},{"inputs",keys},
                     {"version",QStringLiteral(SOFTLOAF_TRICHROME_APP_VERSION)},{"recipe",digest(QJsonDocument::fromVariant(jobs.first().toMap()["recipe"]).toJson())}};
                seen.insert(digest(stamp(result.path).toUtf8()));
            }
            for(auto& item:items){
                auto m=item.toMap();if(m["id"]!=row["id"])continue;
                // Keep the queued snapshot independent of subsequent edits.
                if(m.value("geometry")!=row.value("geometry")){
                    m["status"]="ready";m.remove("error");m.remove("report");m.remove("output");
                    item=m;continue;
                }
                m["status"]=result.error.isEmpty()?"done":"error";
                m["error"]=result.error;m["output"]=result.path;m["report"]=result.note;item=m;
            }
            if(row["watch"].toBool()&&!result.error.isEmpty()){
                for(auto p:row["files"].toStringList())seen.remove(digest(stamp(p).toUtf8()));
            }
            msg=result.error.isEmpty()?result.path:result.error;
            jobs.removeFirst();writing=false;save();pump();
            // Keep per-frame details, but pulse only once per failed export batch.
            if(!result.error.isEmpty()&&!exportFailureShown){
                exportFailureShown=true;
                emit operationFailed("export",result.error);
            }
            if(jobs.empty())exportFailureShown=false;
        },Qt::QueuedConnection);
    });
}
}
