#pragma once

#include <QVariantMap>
#include <QStringList>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace softloaf::trichrome::desktop {
namespace light_advice {

// Trial guardrails in fractions of black-subtracted RAW range. These are
// workflow diagnostics, not sensor noise specifications or color tolerances.
inline constexpr double minSignal = .005;
inline constexpr double maxSpread = .02;
inline constexpr double maxResidual = .03;
inline constexpr double maxUniformity = .18;
inline constexpr double highSignal = .90;
inline constexpr double greenLimit = .05;
using Triple = std::array<double, 3>;
using Four = std::array<double, 4>;  // R, G1, G2, B (mono uses index 0)
using Response = std::array<Triple, 4>;

template<size_t N>
inline QVariantList list(const std::array<double,N>& v) {
    QVariantList out;
    for(double a:v) out << a;
    return out;
}
inline Triple rgb(const Four& raw) {
    return {raw[0], (raw[1]+raw[2])*.5, raw[3]};
}
inline Four predict(const Response& matrix,const Four& ambient,const Triple& scale) {
    auto out=ambient;
    for(int i=0;i<4;++i)
        for(int j=0;j<3;++j) out[i]+=matrix[i][j]*scale[j];
    return out;
}
inline double spread(const Triple& v) {
    const auto [lo,hi]=std::minmax_element(v.begin(),v.end());
    return 3*(*hi-*lo)/(v[0]+v[1]+v[2]);
}
inline bool triple(const QVariantList& values, Triple& out, double low, double high) {
    if(values.size()!=3) return false;
    for(int i=0;i<3;++i) {
        bool ok=false;
        out[i]=values[i].toDouble(&ok);
        if(!ok||!std::isfinite(out[i])||out[i]<low||out[i]>high) return false;
    }
    return true;
}

struct Feedback {
    QVariantMap result;
    QStringList en,zh;
    void note(const QString& english,const QString& chinese) {
        en << english;
        zh << chinese;
    }
    QVariantMap finish(bool ok,const QString& english,const QString& chinese) {
        note(english,chinese);
        result["ok"]=ok;
        result["message"]=en.join(" ");
        result["messageZh"]=zh.join(" ");
        return result;
    }
};

struct Exposure {
    Four mean{};
    double peak=0;
    bool greensSplit=false;
    bool blackClipped=false;
    bool unevenPanel=false;
};

// Check every site, including the two greens and weak cross-responses,
// before any merging. Unilluminated sites may legitimately be near zero.
inline bool read(const QString& role,const QVariantMap& reading,bool mono,
                 Exposure& out, Feedback& feedback, bool filmBase=false) {
    const QStringList names=mono?QStringList{"Y"}:QStringList{"R","G1","G2","B"};
    const auto planes=reading.value("planes").toList();
    auto invalid=[&] {
        feedback.note(role+": invalid linear RAW data.",role+"：线性 RAW 数据无效。");
        return false;
    };
    if(!reading.value("error").toString().isEmpty()||planes.size()!=names.size())return invalid();
    std::array<bool,4> seen{};
    for(auto item:planes) {
        const auto p=item.toMap();
        const QString name=p.value("name").toString();
        const int i=names.indexOf(name);
        if(i<0 || seen[i])return invalid();
        seen[i]=true;
        for(auto key:{"count","mean","median","clip","scanClip","p999","scanP999","uniformity"}){
            bool ok=false;
            double v=p.value(key).toDouble(&ok);
            if(!ok || !std::isfinite(v))return invalid();
        }
        if(p.value("count").toDouble()<=0 || p.value("scanCount",1).toDouble()<=0 ||
           p.value("clip").toDouble()<0 || p.value("scanClip").toDouble()<0 ||
           p.value("uniformity").toDouble()<0)return invalid();
        if(p.contains("black")||p.contains("white")){
            bool b=false,w=false;
            double black=p.value("black").toDouble(&b),white=p.value("white").toDouble(&w);
            if(!b||!w||!std::isfinite(black)||!std::isfinite(white)||white<=black)return invalid();
        }
        const double peak=std::max(p.value("p999").toDouble(),p.value("scanP999").toDouble());
        out.peak=std::max(out.peak,peak);
        out.mean[i]=p.value("mean").toDouble();
        const auto label=role+" / "+name;
        // A chart or film is not a bare panel. Keep real clipping checks
        // independent so a textured target is not diagnosed as one bad lamp.
        out.unevenPanel=mono&&!filmBase&&p.value("uniformity").toDouble()>maxUniformity;
        if(out.unevenPanel)
            feedback.note("Uneven reference. Remove the chart or film and photograph the blank panel.",
                          "画面亮度不均，读数仅供参考。请移开色卡或底片，重新拍摄空白灯板。");
        if(peak>=1 || out.mean[i]>=1 || p.value("clip").toDouble()>0 || p.value("scanClip").toDouble()>0){
            feedback.note(label+": clipping. Dim the light and retake.",label+"：出现剪切，请调暗灯光后重拍。");
            return false;
        }
        // Near-white codes outside the reference (e.g. the clear border)
        // are not evidence of clipping. Actual scan clips still veto above.
        if(reading.value("format")=="mono_tiff"&&!out.unevenPanel&&p.value("p999").toDouble()>=254.5/255.){
            feedback.note(label+": TIFF highlights near white. Check for clipping and lower the light.",
                          label+"：TIFF 高光接近白点，请检查剪切并调暗灯光。");
            return false;
        }
        bool primary=role=="MIX"||mono||name.startsWith(role);
        // A dark cross-response is expected with a single lamp. Clipping
        // on the illuminated plane (all planes for MIX) invalidates the shot.
        for (auto key:{"blackClip","scanBlackClip"}) {
            if (!p.contains(key)) continue; // Historical measurements
            bool ok=false;
            const auto fraction=p.value(key).toDouble(&ok);
            if (!ok||!std::isfinite(fraction)||fraction<0||fraction>1) return invalid();
            if (primary&&fraction>0) {
                out.blackClipped=true;
                feedback.note(label+": black clipping. Check for obstructions and increase this light if needed.",
                              label+"：黑位截断。请检查遮挡，必要时调亮该通道后重拍。");
                return false;
            }
        }
        if(out.unevenPanel)return false;
        if(primary && (out.mean[i]<minSignal||p.value("median").toDouble()<minSignal||
                       (p.contains("p10")&&p.value("p10").toDouble()<=0))){
            feedback.note(label+": signal too weak or black clipped. Check the light and retake.",
                          label+"：信号过低或黑位截断，请检查灯光并重拍。");
            return false;
        }
        if((primary||out.mean[i]>.05)&&role!="ambient"&&p.value("uniformity").toDouble()>maxUniformity){
            feedback.note(label+": uneven ROI. Avoid edges, perforations and glare.",label+"：取样不均匀，请避开边缘、齿孔和漏光。");
            return false;
        }
    }
    if(!mono&&role!="ambient"){
        const double g=rgb(out.mean)[1];
        out.greensSplit=g>.02 && std::abs(out.mean[1]-out.mean[2])>greenLimit*g;
        if(out.greensSplit)feedback.note(role+": G1/G2 differ by over 5%. Check banding and illumination.",
                                         role+"：G1/G2 差异超过 5%，请检查条纹和照明。");
    }
    return true;
}

// The RGB sensor and the three lamps are not independent. Keep the peak on
// every physical site for clipping, but use only the reference color to meter.
struct Highlights {
    Triple maxima{};
    double highest = 0;
    double guard = 0;
    int limiting = -1;
    bool clipped = false;
    bool complete = false;

    int code(int channel) const {
        return complete && channel >= 0 && channel < 3 ? qRound(std::min(1., maxima[channel]) * 255.) : -1;
    }
};

inline Highlights highlights(const QVariantMap& reading, bool mono, int lamp, bool filmBase=false) {
    const auto planes = reading.value("planes").toList();
    Highlights out;
    if (planes.size() != (mono ? 1 : 4)) return out;
    const bool balanced = !mono && lamp < 0 && reading.contains("balancePeaks");
    Triple gains{1.,1.,1.};
    if (balanced) {
        // Balance peaks are already normalized to green. Keep values above
        // white for exposure prediction, clipping only the displayed codes.
        if (!triple(reading.value("balancePeaks").toList(), out.maxima, 0,
                    std::numeric_limits<double>::max())) return out;
        out.limiting = int(std::max_element(out.maxima.begin(), out.maxima.end()) - out.maxima.begin());
        out.highest = out.guard = out.maxima[out.limiting];
        if (reading.contains("balanceGains") &&
            !triple(reading.value("balanceGains").toList(), gains, 0,
                    std::numeric_limits<double>::max())) return out;
    }
    const QStringList names = mono ? QStringList{"Y"} : QStringList{"R","G1","G2","B"};
    std::array<bool,4> seen{};
    Four means{}, counts{};
    for (const auto& entry : planes) {
        const auto p = entry.toMap();
        const int site = names.indexOf(p.value("name").toString());
        bool ok = false;
        const double maximum = p.value("scanMax").toDouble(&ok);
        if (site < 0 || seen[site] || !ok || !std::isfinite(maximum)) return out;
        seen[site] = true;
        const int i = mono ? lamp : site == 0 ? 0 : site == 3 ? 2 : 1;
        if (i < 0 || i > 2) return out;
        if (filmBase && !balanced) {
            means[site] = p.value("mean").toDouble(&ok);
            if (!ok || !std::isfinite(means[site])) return out;
            counts[site] = p.value("count").toDouble(&ok);
            if (!ok || !std::isfinite(counts[site]) || counts[site]<=0) return out;
        }
        // G uses max(G1,G2). A mono Y frame belongs only to its active lamp.
        if (balanced) {
            const auto p999 = p.value("scanP999").toDouble() * std::max(1., gains[i]);
            if (p999 > out.guard) {
                out.guard = p999;
                out.limiting = i;
            }
        } else {
            // A bright border or isolated hot site must not become the
            // reading of every mono lamp. Keep the full scan for safety.
            const double value = mono && !filmBase ? p.value("median").toDouble(&ok) : maximum;
            if (!ok || !std::isfinite(value)) return out;
            out.maxima[i] = std::max(out.maxima[i], std::clamp(value, 0., 1.));
            out.guard = std::max(out.guard, std::clamp(maximum, 0., 1.));
            if (out.maxima[i] > out.highest) {
                out.highest = out.maxima[i];
                out.limiting = i;
            }
        }
        out.clipped |= p.value("clip").toDouble() > 0 || p.value("scanClip").toDouble() > 0 ||
                       p.value("mean").toDouble() >= 1 || maximum >= 1;
    }
    // Film measurements use the selected patch mean, not the hottest site.
    // Do not change the independently measured clipping and guard values.
    if (filmBase && !balanced) {
        if (mono) out.maxima[lamp] = means[0];
        else out.maxima = {means[0], (means[1]*counts[1]+means[2]*counts[2])/(counts[1]+counts[2]), means[3]};
        for (auto& value : out.maxima) value = std::clamp(value, 0., 1.);
        out.highest = *std::max_element(out.maxima.begin(), out.maxima.end());
    }
    if (balanced && reading.contains("balanceGuard")) {
        bool ok = false;
        const auto guard = reading.value("balanceGuard").toDouble(&ok);
        if (!ok || !std::isfinite(guard) || guard < 0) return out;
        out.guard = std::max(out.guard, guard);
    }
    out.complete = true;
    return out;
}

// One displayed code is 1/255 of the linear range. A shared center minimizes
// the largest absolute error. With integer codes a span of four fits ±2.
inline constexpr int mixTolerance = 2;
struct MixBalance {
    int center, span;
    bool exposureOk;
    bool channelsAligned() const { return center >= 0 && span <= 2 * mixTolerance; }
    bool aligned() const { return exposureOk && channelsAligned(); }
    void describe(QVariantMap& out) const {
        out["pointTarget"] = center;
        out["pointSpan"] = span;
        out["pointTolerance"] = mixTolerance;
        out["channelsAligned"] = channelsAligned();
        out["exposureOk"] = exposureOk;
    }
};

inline MixBalance pointBalance(const QVariantList& codes, bool safe) {
    const int lo = std::min({codes[0].toInt(), codes[1].toInt(), codes[2].toInt()});
    const int hi = std::max({codes[0].toInt(), codes[1].toInt(), codes[2].toInt()});
    if (lo < 0) return {-1, 0, false};
    return {(lo + hi + 1) / 2, hi - lo, safe && lo > 0};
}
inline bool validMixDials(const Triple& dial) {
    return std::all_of(dial.begin(), dial.end(), [](double d) { return d > 0 && std::floor(d) == d; });
}
} // namespace light_advice

// Caller checks camera, capture settings, role identity, shared ROI and new-file
// provenance. 'ok' only indicates that the present readings passed this analysis;
// a first fit never constitutes independent verification.
inline QVariantMap AdviseLight(const QString& mode,bool mono,const QVariantMap& readings,
                               const QVariantList& extracted,const QVariantList& knobs,
                               const QVariantList& priorGains={},bool filmBase=false,bool pointMode=false,
                               int /*legacyLockedTarget*/=0) {
    using namespace light_advice;
    Feedback feedback;
    auto& out=feedback.result;
    const bool tri=mode=="tri",fine=mode=="fine";
    const QStringList lamps{"R","G","B"};
    if(mono&&!tri)return feedback.finish(false,"Monochrome: assign three separate R, G and B exposures.",
                                                "单色相机请分别拍摄 R、G、B，并手动确认角色。");
    if(!tri&&!fine&&mode!="quick")return feedback.finish(false,"Choose a capture mode.","请选择拍摄模式。");
    QStringList roles;
    if(tri||fine)roles=lamps;
    if(!tri)roles<<"MIX";
    if(fine&&readings.contains("ambient"))roles<<"ambient";
    std::array<Exposure,5> exposure{}; // R, G, B, MIX, ambient
    bool split=false;
    bool pointMeter=pointMode&&(tri||mode=="quick");
    bool aligned=true;
    Triple dial{};
    const bool known=triple(knobs,dial,0,100);
    QVariantList codes{-1,-1,-1};
    double peak=0;
    for(const auto& role:roles){
        if(!readings.contains(role))return feedback.finish(false,"Missing "+role+" frame.","请补拍 "+role+"。");
        auto& e=exposure[role=="ambient"?4:role=="MIX"?3:lamps.indexOf(role)];
        if(!read(role,readings.value(role).toMap(),mono,e,feedback,filmBase))
            return feedback.finish(false,tri?"Retake R, G and B.":fine?"Retake the complete set.":"Retake MIX.",
                                         tri?"重拍 R、G、B。":fine?"请整组重拍。":"重拍 MIX。");
        split|=e.greensSplit;
        peak=std::max(peak,e.peak);
        if(pointMeter){
            const auto reading=readings.value(role).toMap();
            if(role=="MIX"){
                const auto frame=highlights(reading,false,-1,filmBase);
                if(!frame.complete)
                    return feedback.finish(false,"Invalid MIX peaks. Reimport the RAW.","混光主峰无效，请重新导入原片。");
                if(reading.contains("balancePeaks")){
                    peak=frame.highest;
                    out["balancePeaks"]=list(frame.maxima);
                    out["balanceGuard"]=frame.guard;
                }
                for(int i=0;i<3;++i)codes[i]=frame.code(i);
                const auto balance=pointBalance(codes,!frame.clipped&&frame.guard<1.&&
                    *std::min_element(frame.maxima.begin(),frame.maxima.end())>=minSignal);
                balance.describe(out);
                aligned=balance.aligned()&&!split&&known&&validMixDials(dial);
                if(frame.clipped||frame.guard>=1.)
                    feedback.note("Highlights at the limit. Dim the light and retake MIX.",
                                  "高光已达上限，请调暗灯光并重拍混光。");
                else if(!balance.exposureOk)
                    feedback.note("Weak signal. Check the lights and retake MIX.",
                                  "信号过低，请检查灯值并重拍混光。");
                else if(!balance.aligned())
                    feedback.note("Adjust the indicated lights, then retake MIX with the same exposure.",
                                  "按提示调整灯值，保持曝光不变并重拍混光。");
                continue;
            }
            const int i=lamps.indexOf(role);
            const auto frame=highlights(reading,mono,i,filmBase);
            if(!frame.complete||frame.clipped||frame.guard>=1.)
                return feedback.finish(false,"Check the highlights and retake "+role+".",
                                              "请检查高光并重拍 "+role+"。");
            codes[i]=frame.code(i);
        }
    }
    if(pointMeter){
        if(tri){
            const auto balance=pointBalance(codes,true);
            balance.describe(out);
            aligned=balance.aligned()&&!split&&known&&validMixDials(dial);
            if(!aligned)
                feedback.note("The three peaks do not all match the target. Check the offsets before proceeding.",
                              "三路读数尚未对齐，请核对各通道偏差。");
        }
        out["highlights"]=codes;
        out["pointAligned"]=aligned;
    }
    out["peak"]=peak;
    out["highlightWarning"]=pointMeter ? !aligned : peak>=highSignal;
    out["greenWarning"]=split;
    if(!pointMeter&&peak>=highSignal)
        feedback.note("P99.9 ≥ 90%: little headroom. Watch for clipping.",
                      "P99.9 ≥ 90%，亮部余量较小，请注意避免剪切。");

    const Triple mix=rgb(exposure[3].mean);
    if(!tri)out["mix"]=list(mix);
    const auto atLimit=[&](int i){return known&&dial[i]>=100;};
    if(mode=="quick"){
        if(pointMeter){
            if(!known||!validMixDials(dial)||split)
                return feedback.finish(false,"Check all three lights and green-site readings before retaking MIX.",
                                             "请核对三路灯值和两路绿色读数后重拍 MIX。");
            if(!aligned)
                return feedback.finish(false,"Recheck the RGB histogram after retaking MIX.",
                                             "请重新拍摄并检查混光直方图。");
            if(filmBase)
                feedback.note("Use this mix for this roll only, never for DCP or ICC.",
                              "此组灯值仅用于同卷片基，不适合制作 DCP 或 ICC。");
            return feedback.finish(true,"Calibration passed. The channels are balanced. Finish calibration and save these settings.",
                                        "校准通过，三通道的亮度偏差在正常范围内。保存参数后即可使用。");
        }
        // One MIX measures sensor loading, not the response of individual LEDs.
        // Recommend only a small trial; do not infer gains or dial percentages.
        const auto [lo,hi]=std::minmax_element(mix.begin(),mix.end());
        const int weak=int(lo-mix.begin()),strong=int(hi-mix.begin());
        if(!known||*std::min_element(dial.begin(),dial.end())<=0){
            feedback.note("Turn on all three lights, record their levels and retake MIX.",
                          "请开启三色灯，核对三路灯值后重拍 MIX。");
        }else if(split||peak>=highSignal){
            feedback.note("Recheck MIX before adjusting the color balance.",
                          "先重拍 MIX 复查，再调整配比。");
        }else if(*lo>=.95 * *hi){
            feedback.note("The RGB signals are close. Keep this ratio.",
                          "三路信号接近，可保留当前配比。");

        }else if(!atLimit(weak)){
            const auto name=lamps[weak];
            feedback.note(name+" signal is lowest. Try raising the "+name+" light slightly, then retake MIX at the same exposure.",
                          name+" 通道最弱。可试着略调高 "+name+" 灯，保持曝光重拍 MIX。");
        }else if(dial[strong]>1){
            feedback.note(lamps[weak]+" light is at maximum. Try lowering the "+lamps[strong]+" light slightly and retake MIX.",
                          lamps[weak]+" 灯已到上限。可试着略调低 "+lamps[strong]+" 灯，再拍 MIX 检查。");
        }else{
            feedback.note("The lights have reached their adjustment limits. Keep all three on and check the optical setup.",
                          "灯值已到调节边界。请保持三灯开启，检查光路。");
        }
        if(filmBase)
            return feedback.finish(true,"Film base: aim to improve weak-channel SNR without clipping. Not for DCP or ICC profiling.",
                                   "对齐片基：在不剪切的前提下提高弱通道信噪比，不适合制作 DCP 或 ICC。");
        return feedback.finish(true,"Once the mix is final, set custom WB on the blank panel, then shoot a chart under the same mix for DCP, ICC or CCM.",
                               "灯值确定后，用空板设置自定义白平衡，保持混光不变，另拍色卡制作 DCP、ICC 或 CCM。");
    }

    Triple primary{};
    if(tri){
        if(!triple(extracted,primary,minSignal,1)||*std::max_element(primary.begin(),primary.end())>=1)
            return feedback.finish(false,"Invalid or weak composite. Check the reference and retake R, G and B.",
                                         "合成参考信号不足或无效，请检查参考区并重拍三张。");
        out["primary"]=list(primary);
        const double target=*std::min_element(primary.begin(),primary.end());
        Triple gains{},balanced{};
        const bool verify=!priorGains.isEmpty();
        if(verify&&!triple(priorGains,gains,minSignal,1))
            return feedback.finish(false,"Invalid prior gains. Start a new measurement.","原增益无效，请重新测量。");
        for(int i=0;i<3;++i){
            if(!verify)gains[i]=target/primary[i];
            balanced[i]=primary[i]*gains[i];
        }
        out["gains"]=list(gains);
        out["balanced"]=list(balanced);
        if(verify){
            const double error=spread(balanced);
            out["spread"]=error;
            if(error>maxSpread)
                return feedback.finish(false,"Neutral spread > 2%. Check light, reference and exposure, then remeasure.",
                                             "复测中性离散度超过 2%，检查灯值、参考物和曝光后重测。");
            return feedback.finish(true,"Neutral spread within 2% using the original gains.",
                                        "使用首组增益，复测中性离散度在 2% 内。");
        }
        if(!pointMeter&&spread(primary)>maxSpread){
            const int j=int(std::min_element(primary.begin(),primary.end())-primary.begin());
            auto name=lamps[j];
            if(atLimit(j))
                feedback.note(name+" is at maximum. Check the other lights.",
                              name+" 灯已到顶。请核对其他灯值。");
            else if(exposure[j].peak<highSignal && !split)
                feedback.note("To improve "+name+" exposure, raise that lamp slightly and measure a new set.",
                              "如需增加 "+name+" 通道曝光，可略增该灯后重新测量整组。");
        }
        return feedback.finish(true,"To verify gains, keep settings fixed and retake R, G and B.",
                                   "验证增益时请保持设置不变，另拍一组 R、G、B。");
    }

    // Four rows keep errors in individual green sites from cancelling.
    const auto& ambient=exposure[4].mean;
    Response response{};
    QVariantList rows4,rows3;
    for(int i=0;i<4;++i){
        for(int j=0;j<3;++j)response[i][j]=exposure[j].mean[i]-ambient[i];
        rows4.append(QVariant(list(response[i])));
    }
    for(int j=0;j<3;++j) primary[j]=rgb(exposure[j].mean)[j]-rgb(ambient)[j];
    rows3.append(rows4[0]);
    Triple green{};
    for(int j=0;j<3;++j)green[j]=.5*(response[1][j]+response[2][j]);
    rows3.append(QVariant(list(green)));
    rows3.append(rows4[3]);
    out["matrix4"]=rows4;
    out["matrix"]=rows3;
    out["primary"]=list(primary);
    if(*std::min_element(primary.begin(),primary.end())<minSignal)
        return feedback.finish(false,"Insufficient signal above ambient. Check lamp assignment and light leaks.",
                                     "扣除环境光后主响应过低，请核对灯色、遮光后重新测量。");
    const auto predicted4=predict(response,ambient,{1,1,1});
    Triple predicted=rgb(predicted4),residual{};
    Four residual4{};
    for(int i=0;i<4;++i){
        const double actual=exposure[3].mean[i];
        residual4[i]=std::abs(actual-predicted4[i])/actual; // read() already checks MIX signal
    }
    for(int i=0;i<3;++i)residual[i]=std::abs(mix[i]-predicted[i])/mix[i];
    out["predicted"]=list(predicted);
    out["residual"]=list(residual);
    out["predicted4"]=list(predicted4);
    out["residual4"]=list(residual4);
    const bool mismatch=*std::max_element(residual4.begin(),residual4.end())>maxResidual;
    out["additive"]=!mismatch;
    if(mismatch||split){
        if(mismatch)feedback.note("MIX prediction error > 3%. Check shared power, flicker and stray light.",
                                  "混光预测偏差超过 3%，请检查总功率、频闪和漏光。");
        return feedback.finish(false,"Output estimates paused. Recheck the full set or use a MIX-only check.",
                                     "暂停倍率建议。重拍整组或改用单张 MIX 实测。");
    }
    const int weak=int(std::min_element(primary.begin(),primary.end())-primary.begin());
    const auto weakName=lamps[weak];
    if(spread(primary)<=maxSpread){
        feedback.note("Main responses are close. Keep this mix and check a new MIX exposure.",
                      "三灯主响应接近，保留配比并另拍 MIX 复查曝光。");
    }else if(atLimit(weak)){
        feedback.note(weakName+" is at maximum. Check the other lights.",
                      weakName+" 灯已到顶。请核对其他灯值。");
    }else if(peak>0 && peak<highSignal && known && *std::min_element(dial.begin(),dial.end())>0) {
        // A bounded first trial, not an inverse of the dimmer electronics.
        // Limit the change even when the means suggest much larger gains.
        Triple scale{1,1,1};
        scale[weak]=std::min({1.10, highSignal/peak, *std::max_element(primary.begin(),primary.end())/primary[weak]});
        auto trial=predict(response,ambient,scale);
        if(scale[weak]>1.01&&*std::max_element(trial.begin(),trial.end())<highSignal){
            out["ratios"]=list(scale);
            out["trialMix"]=list(rgb(trial));
            feedback.note(QString("Try slightly more %1 light (~%2× output, not dial position). Retake MIX to check highlights.")
                              .arg(weakName).arg(scale[weak],0,'f',2),
                          QString("可略增 %1 灯（约 %2 倍光量，不是旋钮倍率），重拍 MIX 检查高光。")
                              .arg(weakName).arg(scale[weak],0,'f',2));
        }else{
            feedback.note("Little room for an increase. Keep settings fixed and recheck MIX.",
                          "可调余量较小，保持设置不变并复查 MIX。");
        }
    }else if(!known||*std::min_element(dial.begin(),dial.end())<=0){
        feedback.note("Record all three active lamp settings before estimating changes.",
                      "请记录三盏灯的有效灯值再估计调节量。");
    }
    return feedback.finish(true,"Set custom white balance only under the final mix.",
                               "确定最终配比后再设置自定义白平衡。");
}
} // namespace softloaf::trichrome::desktop
