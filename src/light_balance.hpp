#pragma once
#include <QVariantMap>
#include <QJsonObject>
#include <opencv2/core.hpp>
#include "source_metadata.hpp"

namespace softloaf::trichrome::desktop {
// Only immutable, independently verified three-exposure records can reach
// this boundary. A native export or a measured CCM owns its own white point.
inline QVariantMap verifiedBalance(const QVariantMap& m) {
    auto cfg=m["config"].toMap(),report=m["advice"].toMap(),initial=m["initial"].toMap();
    auto first=initial["advice"].toMap();
    if(m["schema"]!="trichrome.light-calibration/1"||m["state"]!="saved"||
       cfg["mode"]!="tri"||m["pipeline"]!="sensor-linear-extract-v1"||
       !report["ok"].toBool()||!first["ok"].toBool()||!report.contains("spread")||
       report["spread"].toDouble()>.02)return {};
    const auto gains=first["gains"].toList();
    if(gains.size()!=3||gains!=report["gains"].toList())return {};
    QSet<QString> hashes;
    QVariantList sources;
    const QStringList roles{"R","G","B"};
    for(int i=0;i<3;++i){
        const double g=gains[i].toDouble();
        if(!(g>0&&g<=1))return {};
        for(const auto& data:{initial["readings"].toMap(),m["readings"].toMap()}){
            auto h=data[roles[i]].toMap()["hash"].toString();
            if(h.size()!=64||hashes.contains(h))return {};
            hashes.insert(h);
        }
        auto src=m["readings"].toMap()[roles[i]].toMap()["capture"].toMap();
        if(!src["available"].toBool())return {};
        src["role"]=QStringList{"red","green","blue"}[i];sources<<src;
    }
    return {{"name",m["name"]},{"pipeline",m["pipeline"]},{"verified",true},
        {"sensor_mode",cfg["mono"].toBool()?"mono":"bayer"},{"require_roi",true},
        {"sources",sources},{"gains",gains},{"roll",cfg["ref"]=="base"?cfg["roll"]:QVariant()},
        {"rig",cfg["rig"]},{"model",cfg["model"]},{"knobs",cfg["knobs"]},{"device",cfg["device"]}};
}

inline bool applyLightBalance(cv::Mat& pixels,const QVariantMap& profile,const QStringList& paths,
                              const QString& sensor,QString* error){
    auto gains=profile["gains"].toList();
    if(profile["pipeline"]!="sensor-linear-extract-v1"||!profile["verified"].toBool()||
       gains.size()!=3||paths.size()!=3||pixels.type()!=CV_32FC3){
        *error="Unverified light balance / 光源平衡未验证";return false;
    }
    QJsonArray captures;
    for(int i=0;i<3;i++){
        auto meta=ReadCaptureJson(std::filesystem::path(paths[i].toStdU16String()));
        meta["role"]=QStringList{"red","green","blue"}[i];captures.append(meta);
        const auto g=gains[i].toDouble();
        if(!(g>0&&g<=1)){*error="Invalid light gain / 无效光源增益";return false;}
    }
    if(!ValidateCalibrationCaptures(QJsonObject::fromVariantMap(profile),captures,sensor,error))return false;
    cv::multiply(pixels,cv::Scalar(gains[0].toDouble(),gains[1].toDouble(),gains[2].toDouble()),pixels);
    return true;
}
}
