#pragma once

#include <QDateTime>
#include <QDir>
#include <QSet>
#include <QStringList>
#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace softloaf::trichrome::desktop {
namespace light_delivery {
inline QVariantMap reject(const QString& en,const QString& zh,bool review=false){
    return {{"ok",false},{"message",en},{"messageZh",zh},{"needsReview",review},
            {"submission",QStringList{}}};
}
inline bool validHash(const QString& hash){
    return hash.size()==64 && std::all_of(hash.cbegin(),hash.cend(),[](QChar c){
        return (c>=u'0'&&c<=u'9') || (c>=u'a'&&c<=u'f');
    });
}
inline bool matches(double a,double b){
    return a>0 && b>0 && std::isfinite(a) && std::isfinite(b) &&
           std::abs(a-b)<=.01*std::max(a,b);
}
// Some cameras store WB in G-normalized units; others use a common scale
// and leave cam_mul[3] at zero when both greens share one coefficient.
inline bool sameWb(const QVariantList& a,const QVariantList& b){
    if(a.size()<3||b.size()<3)return false;
    const double ga=a[1].toDouble(),gb=b[1].toDouble();
    if(!matches(ga,ga)||!matches(gb,gb))return false;
    for(int i:{0,2,3}){
        double x=a.value(i).toDouble(),y=b.value(i).toDouble();
        if(i==3&&x==0&&y==0)continue;
        if(!matches(x/ga,y/gb))return false;
    }
    return true;
}

inline QVariantMap inspectPlanes(const QVariantMap& image,const QString& label,bool chart){
    QSet<QString> missing{"R","G1","G2","B"};
    const auto planes=image.value("planes").toList();
    auto invalid=[&]{
        return reject(label+": need readable Bayer RAW measurements.",
                      label+"：请使用可测量的拜耳 RAW。");
    };
    if(!image.value("error").toString().isEmpty()||planes.size()!=4)return invalid();
    for(const auto& p:planes){
        auto band=p.toMap();
        const QString name=band.value("name").toString();
        if(!missing.remove(name))return invalid();
        for(auto k:{"count","clip","scanClip","p999","scanP999","mean"}){
            bool valid=false;
            const double value=band.value(k).toDouble(&valid);
            if(!valid||!std::isfinite(value))return invalid();
        }
        if(band["count"].toDouble()<=0 || band.value("scanCount",1).toDouble()<=0 ||
           band["clip"].toDouble()<0 || band["scanClip"].toDouble()<0)return invalid();
        if(band["clip"].toDouble()>0 || band["scanClip"].toDouble()>0 ||
           band["p999"].toDouble()>=1 || band["scanP999"].toDouble()>=1)
            return reject(label+" / "+name+": clipped. Check the scan area and reshoot the affected set.",
                          label+" / "+name+"：过曝，请检查扫描区域并重拍对应组。");
        if(!chart && band["mean"].toDouble()<.005)
            return reject(label+" / "+name+": blank reference is too dark. Check lighting.",
                          label+" / "+name+"：空板信号过低，请检查光源。");
    }
    return {};
}
} // namespace light_delivery

// A local checklist only: verify supplied file identities, capture metadata and
// clipping. Light mode, custom-WB procedure, focus and chart removal still need
// the operator's confirmation. Do not generate profiles or transfer any files.
inline QVariantMap CheckLightDelivery(const QString& model,const QVariantMap& readings){
    using namespace light_delivery;
    if(model!="PRO"&&model!="AIR")return reject("Select RGB AIR or RGB PRO.","请选择 RGB AIR 或 RGB PRO。");
    QStringList groups{"Mix"};
    if(model=="PRO")groups<<"White";
    else for(auto k:{"wbWhite","chartWhite","flatWhite"})
        if(!readings.value(k).toMap().isEmpty())
            return reject("AIR: remove the separate white-light files.","AIR 不使用独立白光，请移除白光组。");

    QSet<QString> hashes,paths;
    QStringList submission;
    QVariantMap original;
    bool missingTime=false;
    for(const QString& group:groups){
        QVariantMap chart;
        QDateTime previous;
        for(const QString& role:QStringList{"wb","chart","flat"}){
            const QString slot=role+group;
            const auto image=readings.value(slot).toMap();
            const auto capture=image.value("capture").toMap();
            const QString path=image.value("path").toString();
            const QString hash=image.value("hash").toString().trimmed().toLower();
            if(path.trimmed().isEmpty()||!validHash(hash)||!capture.value("available").toBool()||
               capture.value("model").toString().trimmed().isEmpty())
                return reject(slot+": missing file, identity or camera metadata.",slot+"：缺少文件、内容标识或相机信息。");
            const auto key=QDir::cleanPath(QDir::fromNativeSeparators(path)).normalized(QString::NormalizationForm_C).toCaseFolded();
            if(paths.contains(key)||hashes.contains(hash))
                return reject(slot+": repeated RAW. Capture a new frame for each role; never reuse the WB reference.",
                              slot+"：文件重复。每个槽位须独立拍摄，不可复用白平衡参考图。");
            paths.insert(key);hashes.insert(hash);

            auto problem=inspectPlanes(image,slot,role=="chart");
            if(!problem.empty())return problem;
            if(original.isEmpty()) original=capture;
            for(auto k:{"make","model","body_serial","lens_model","lens_serial","sensor_roi"})
                if(original.value(k)!=capture.value(k))
                    return reject(slot+": camera, lens or sensor crop changed.",slot+"：相机、镜头或传感器裁剪范围发生变化。");

            // The order is per light setup. A camera may timestamp only to
            // the nearest second, so distinct captures with equal times are OK.
            const auto time=QDateTime::fromString(capture.value("date_time_original").toString(),
                                                  "yyyy:MM:dd HH:mm:ss");
            if(!time.isValid()){
                if(!image.value("orderConfirmed").toBool())missingTime=true;
            }else{
                if(previous.isValid()&&time<previous)
                    return reject(slot+": order must be WB reference, chart, then blank after chart removal.",
                                  slot+"：拍摄顺序应为白平衡参考、色卡、移卡后空板。");
                previous=time;
            }
            if(role=="wb")continue;
            if(role=="chart")chart=image;
            else{
                const auto c=chart.value("capture").toMap();
                for(auto k:{"iso","exposure_seconds","f_number","focal_length_mm"}){
                    const double x=c.value(k).toDouble(),y=capture.value(k).toDouble();
                    if(QString::fromLatin1(k)=="focal_length_mm"&&x==0&&y==0)continue;
                    if(!matches(x,y))
                        return reject(slot+": missing or changed exposure or focal length. Reshoot chart and flat together.",
                                      slot+"：曝光或焦距缺失或不一致，请成对重拍色卡与空板。");
                }
                if(!sameWb(chart.value("wb").toList(),image.value("wb").toList()))
                    return reject(slot+": missing or different WB. Lock WB and reshoot the pair.",
                                  slot+"：白平衡缺失或不一致，请锁定白平衡后成对重拍。");
            }
            submission << path;
        }
    }
    if(missingTime)
        return reject("Capture time missing. Confirm WB → chart → blank order manually.",
                      "拍摄时间缺失，请人工复核白平衡参考 → 色卡 → 移卡后空板的顺序。",true);
    return {{"ok",true},{"needsReview",false},{"submission",submission},
        {"message",QString("%1 RAWs listed; WB references excluded. Confirm lighting, custom WB, focus and chart removal.").arg(submission.size())},
        {"messageZh",QString("清单共 %1 张 RAW，已排除白平衡参考。请确认灯光、自定义白平衡、对焦和移卡操作。").arg(submission.size())}};
}
} // namespace softloaf::trichrome::desktop
