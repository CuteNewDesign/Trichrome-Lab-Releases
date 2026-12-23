#pragma once

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QtEndian>
#include <qfloat16.h>
#include <bit>
#include <zlib.h>
#include "chart_flatfield.hpp"

namespace softloaf::trichrome::desktop {

// A measured map remains in sensor coordinates. Quarter turns, flips and
// the perspective grid used for chart identification never enter this data.
struct FilmFlat {
    chartfield::Maps gain{};
    cv::Size full{};
    bool active() const { return !gain[0].empty(); }

    // The caller owns rgb (no aliases to an uncorrected native export).
    bool apply(cv::Mat& rgb, bool preview, cv::Size sourceSize = {}) const {
        if (!active()) return true;
        if (rgb.type()!=CV_32FC3 || rgb.empty()) return false;
        if (!preview && (sourceSize.empty()?rgb.size():sourceSize)!=full) return false;
        if (preview && rgb.size()!=full &&
            (std::abs(rgb.cols*2-full.width)>2 || std::abs(rgb.rows*2-full.height)>2))
            return false;
        // One scalar gain plane at a time, avoiding a full-size RGB gain copy.
        cv::Mat up;
        for (int c=0;c<3;++c) {
            cv::resize(gain[c],up,rgb.size(),0,0,cv::INTER_LINEAR);
            cv::parallel_for_(cv::Range(0,rgb.rows),[&](const cv::Range& range){
                for(int y=range.start;y<range.end;++y) {
                    auto* row=rgb.ptr<cv::Vec3f>(y);
                    const float* g=up.ptr<float>(y);
                    for (int x=0;x<rgb.cols;++x) row[x][c]*=g[x];
                }
            });
        }
        return true;
    }
};

inline QJsonObject PackFilmFlat(const chartfield::Maps& maps, cv::Size full) {
    const auto size=maps[0].size();
    if (size.empty() || size.width>384 || size.height>384) return {};
    QByteArray raw(6*size.area(),Qt::Uninitialized);
    auto* out=reinterpret_cast<uchar*>(raw.data());
    for(const auto& m:maps) {
        if(m.size()!=size || m.type()!=CV_32FC1) return {};
        for(int y=0;y<m.rows;++y) for(int x=0;x<m.cols;++x) {
            qToLittleEndian<quint16>(std::bit_cast<quint16>(qfloat16(m.at<float>(y,x))),out);
            out+=2;
        }
    }
    uLongf n=compressBound(raw.size());
    QByteArray zip(n,Qt::Uninitialized);
    if(compress2(reinterpret_cast<Bytef*>(zip.data()),&n,
                 reinterpret_cast<const Bytef*>(raw.constData()),raw.size(),6)!=Z_OK) return {};
    zip.resize(n);
    return {{"encoding","rgb_planar_f16le_zlib_v1"},
            {"width",size.width},{"height",size.height},
            {"full_width",full.width},{"full_height",full.height},
            {"sha256",QString::fromLatin1(QCryptographicHash::hash(raw,QCryptographicHash::Sha256).toHex())},
            {"data",QString::fromLatin1(zip.toBase64())}};
}

inline bool UnpackFilmFlat(const QJsonObject& profile, FilmFlat& result) {
    const auto f=profile["film_flat"].toObject();
    const auto info=profile["chart_flat_field"].toObject();
    if(f["encoding"]!="rgb_planar_f16le_zlib_v1" || info["used"]!="measured" ||
       info["scope"]!="chart_and_film") return false;
    const int w=f["width"].toInt(), h=f["height"].toInt();
    const int fw=f["full_width"].toInt(), fh=f["full_height"].toInt();
    if(w<16 || h<16 || w>384 || h>384 || fw<w || fh<h || fw>100000 || fh>100000 ||
       std::abs(double(w)*fh-double(h)*fw)>std::max(fw,fh)) return false;
    const auto records=profile["sources"].toArray();
    const auto flats=info["sources"].toArray();
    if(records.size()!=3 || flats.size()!=3) return false;
    const auto roi=records[0].toObject()["sensor_roi"].toArray();
    if(roi.size()!=14) return false;
    for(int i=0;i<3;++i)
        if(records[i].toObject()["sensor_roi"].toArray()!=roi ||
           flats[i].toObject()["sensor_roi"].toArray()!=roi) return false;
    const auto text=f["data"].toString();
    if(text.isEmpty() || text.size()>1300000) return false;
    const auto zip=QByteArray::fromBase64(text.toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    // Untrusted archives: never let the compressed payload dictate allocation.
    QByteArray raw(6*w*h,Qt::Uninitialized);
    uLongf n=raw.size();
    if(zip.isEmpty() || uncompress(reinterpret_cast<Bytef*>(raw.data()),&n,
        reinterpret_cast<const Bytef*>(zip.constData()),zip.size())!=Z_OK || n!=raw.size() ||
        QCryptographicHash::hash(raw,QCryptographicHash::Sha256).toHex()!=f["sha256"].toString().toLatin1())
        return false;
    FilmFlat decoded;
    decoded.full={fw,fh};
    const auto* src=reinterpret_cast<const uchar*>(raw.constData());
    for(auto& m:decoded.gain) {
        m.create(h,w,CV_32F);
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            const float v=float(std::bit_cast<qfloat16>(qFromLittleEndian<quint16>(src)));
            src+=2;
            if(!std::isfinite(v) || v<0.32f || v>3.01f) return false;
            m.at<float>(y,x)=v;
        }
    }
    result=std::move(decoded);
    return true;
}

} // namespace softloaf::trichrome::desktop
