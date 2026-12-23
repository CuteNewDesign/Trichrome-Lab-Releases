#pragma once

#include "light_advice.hpp"
#include <limits>

namespace softloaf::trichrome::desktop {
namespace light_guide {

inline QString shutterText(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0) return {};
    const double inverse = 1. / seconds;
    if (seconds < 1 && std::abs(inverse - std::round(inverse)) < .01 * inverse)
        return "1/" + QString::number(std::round(inverse), 'f', 0) + " s";
    return QString::number(seconds, 'g', 3) + " s";
}

inline bool exposureChanged(const QVariantMap& first, const QVariantMap& current) {
    for (auto key : {"exposure_seconds", "iso", "f_number"}) {
        const double a = first.value(key).toDouble(), b = current.value(key).toDouble();
        if (!std::isfinite(a) || !std::isfinite(b) || std::abs(a-b) > .01*a) return true;
    }
    return false;
}

inline QString settings(const QVariantMap& capture) {
    QStringList values;
    const auto shutter = shutterText(capture.value("exposure_seconds").toDouble());
    if (!shutter.isEmpty()) values << shutter;
    if (const auto aperture = capture.value("f_number").toDouble(); aperture > 0)
        values << "f/" + QString::number(aperture, 'g', 3);
    if (const auto iso = capture.value("iso").toDouble(); iso > 0)
        values << "ISO " + QString::number(iso);
    return values.join(" · ");
}

} // namespace light_guide

// Meter every loaded channel, not only the one currently displayed. The
// reference fixes the shared camera settings, never a prescribed brightness.
inline QVariantMap GuideExposure(const QVariantMap& cfg, const QString& role,
                                 const QVariantMap& reading, const QVariantMap& reference,
                                 bool verifying) {
    using namespace light_guide;
    using namespace light_advice;
    const QStringList lamps{"R", "G", "B"};
    const bool mono = cfg.value("mono").toBool();
    const bool mix = role == "MIX";
    const bool base = cfg.value("ref") == "base";
    const int anchor = base ? 2 : 1;
    const int index = lamps.indexOf(role);
    const auto capture = reading.value("capture").toMap();
    const auto frame = highlights(reading, mono, index, base);
    const int fixed = mix ? 0 : cfg.value("lockedTarget").toInt();
    const auto first = highlights(reference, mono, anchor, base);
    auto group = mix ? QVariantMap{} : cfg.value("guideReadings").toMap();
    group[role] = reading;
    QVariantList codes{-1,-1,-1};
    Triple dial{};
    const bool validDials = triple(cfg.value("knobs").toList(), dial, 0, 100);
    bool clipped = false;
    bool blackClipped = false;
    bool unevenPanel = false;
    int over = -1;
    QString bad, why, whyZh;
    bool mismatch = false;
    auto baseline = mix && !verifying ? QVariantMap{} : cfg.value("lockedCapture").toMap();
    if (baseline.isEmpty() && (!mix || verifying)) baseline = reference.value("capture").toMap();
    if (baseline.isEmpty() && !mix) baseline = group.value(lamps[anchor]).toMap().value("capture").toMap();
    Triple signalsRgb{};
    for (auto it=group.cbegin(); it!=group.cend(); ++it) {
        const QString key = it.key();
        const int i = lamps.indexOf(key);
        if (!mix && i < 0) continue;
        const auto data = it.value().toMap();
        const auto stats = highlights(data, mono, i, base);
        if (mix) {
            for (int j=0; j<3; ++j) codes[j] = stats.code(j);
        } else {
            codes[i] = stats.code(i);
            // A retake can have a different dial setting from the other two.
            const auto knobs = data.value("knobs").toList();
            if (knobs.size()==3) dial[i] = knobs[i].toDouble();
        }
        const auto meta = data.value("capture").toMap();
        if (!baseline.isEmpty() && exposureChanged(baseline, meta)) mismatch = true;
        const bool tiff = mono && data.value("format")=="mono_tiff";
        Exposure exposure;
        Feedback feedback;
        const bool valid = read(key, data, mono, exposure, feedback, base);
        unevenPanel |= exposure.unevenPanel;
        blackClipped |= exposure.blackClipped;
        if (valid && mix) signalsRgb = rgb(exposure.mean);
        clipped |= stats.clipped;
        if (stats.clipped || stats.guard>=1.) {
            over = mix ? stats.limiting : i;
            if (mix && stats.clipped) {
                for (const auto& site : data.value("planes").toList()) {
                    const auto p = site.toMap();
                    if (p.value("clip").toDouble()>0 || p.value("scanClip").toDouble()>0 ||
                        p.value("scanMax").toDouble()>=1. || p.value("mean").toDouble()>=1.) {
                        over = lamps.indexOf(p.value("name").toString().left(1));
                        break;
                    }
                }
            }
        }
        if (!bad.isEmpty()) continue;
        if (!stats.complete || !valid || exposure.greensSplit ||
            (!mix && stats.maxima[i]<minSignal) ||
            (mix && *std::min_element(stats.maxima.begin(),stats.maxima.end())<minSignal)) {
            bad = key;
            why = feedback.en.join(" ");
            whyZh = feedback.zh.join(" ");
            if (why.isEmpty()) {
                why = "Weak or incomplete reading. Check illumination and retake.";
                whyZh = "读数过低或不完整，请检查灯光后重拍。";
            }
        } else if (!tiff && !(meta.value("exposure_seconds").toDouble()>0 && meta.value("iso").toDouble()>0)) {
            bad = key;
            why = "Use an original RAW with shutter and ISO metadata.";
            whyZh = "请导入含快门和 ISO 信息的相机原片。";
        }
    }

    const auto balance = pointBalance(codes, over<0 && !clipped && !blackClipped && !unevenPanel &&
        (!mix || *std::min_element(frame.maxima.begin(),frame.maxima.end())>=minSignal));
    const bool full = balance.center >= 0;
    const int measured = codes[anchor].toInt();
    const int anchorCode = measured >= 0 ? measured : first.complete ? first.code(anchor) : fixed;
    const int target = full ? balance.center : anchorCode;
    const double peak = mix ? std::min(1., frame.highest) : index>=0 ? frame.maxima[index] : 0.;
    QVariantMap result{{"codes",codes},{"target",target},{"peak",peak},{"clipped",clipped||blackClipped},
        {"blackClipped",blackClipped},
        {"canLock",false},{"autoLock",false},{"anchorCode",anchorCode},{"pointAligned",false},{"allReady",false},
        {"ev",0.},{"shutter",shutterText(capture.value("exposure_seconds").toDouble())},{"nextShutter",QString()},
        {"lamp",QString()},{"direction",0}};
    if (mix) result["signalsRgb"] = list(signalsRgb);
    if (full) balance.describe(result);

    auto action = [&](const QString& state, const QString& zh, const QString& en,
                      const QString& detailZh, const QString& detail) {
        result["state"] = state;
        result["titleZh"] = zh;
        result["title"] = en;
        result["detailZh"] = detailZh;
        result["detail"] = detail;
        return result;
    };
    if (fixed<0 || fixed>255 || (mix ? mono || cfg.value("mode")!="quick" :
        index<0 || cfg.value("mode")!="tri") || !frame.complete)
        return action("check", "请核对原片", "Check the file",
                      "请确认拍摄方式与文件匹配。", "Check the capture mode and file type.");
    if (mismatch)
        return action("check", "恢复基准曝光", "Match the reference",
                      "快门、光圈或 ISO 不一致。按基准设置重拍。 " + settings(baseline),
                      "Match the reference shutter, aperture and ISO. " + settings(baseline));
    if (!validDials || !validMixDials(dial) || *std::max_element(dial.begin(),dial.end())>100)
        return action("check","请核对灯值","Check the lights",
                      "确认三路实际灯值均为 1–100。","Check that all three recorded levels are between 1 and 100.");
    if (unevenPanel)
        return action("check","请拍摄均匀的空白灯板","Use a blank light panel",
                      "画面亮度不均，读数仅供参考。移开色卡或底片后重拍；测量片基请切换到「对齐到片基」。",
                      "Uneven light. These readings are for reference only. Remove the chart or film and retake, or switch to Film base.");
    // Step size is a bounded trial on the panel's 0–100 scale, not an
    // estimate of a linear transfer function. Remeasure after every change.
    using Gaps = std::array<int,3>;
    auto trial = [&](const Gaps& gaps, bool highlight) {
        const QStringList namesZh{"红灯","绿灯","蓝灯"};
        QStringList changed, titleZh, title, levels;
        QVariantList steps, nextLevels;
        for (int i=0; i<3; ++i) {
            const int gap = gaps[i];
            if (!gap) continue;
            const int step = std::abs(gap)>=35 ? 20 : std::abs(gap)>=10 ? 10 : 2;
            const int from = int(dial[i]);
            const int to = std::clamp(from + (gap<0 ? step : -step),1,100);
            if (to==from)
                return action("check",lamps[i]+" 灯已到调节极限",lamps[i]+" at its limit",
                              "请检查灯值和光路，重新选择基准后整组重拍。",
                              "Check the lights and optical path. Start a new set with a new reference.");
            changed << lamps[i];
            steps << to-from;
            nextLevels << to;
            const auto change = (to>from ? "+" : "") + QString::number(to-from);
            titleZh << namesZh[i]+" "+change;
            title << lamps[i]+" "+change;
            levels << lamps[i]+" "+QString::number(from)+" → "+QString::number(to);
        }
        if (changed.isEmpty())
            return action("check","请复查灯光","Check the lights",
                          "请检查光路并重新拍摄。","Check the optical path and retake.");
        result["lamps"] = changed;
        result["steps"] = steps;
        result["nextLevels"] = nextLevels;
        result["lamp"] = changed.first();
        result["direction"] = steps.first().toInt()>0 ? 1 : -1;
        result["step"] = steps.first();
        result["nextLevel"] = nextLevels.first();
        const QString warningZh = highlight ? "高光超限。" : "";
        const QString warning = highlight ? "Highlight limit. " : "";
        const bool several = changed.size()>1;
        const auto retakeZh = mix ? QString("重拍混光。") :
            (several ? "分别重拍 " : "重拍 ")+changed.join("、")+" 通道。";
        const auto retake = mix ? QString("Retake MIX.") :
            "Retake "+changed.join(" and ")+(several ? " separately." : ".");
        return action("lamp",titleZh.join("　"),title.join("   "),
                      warningZh+"保持曝光，"+(several ? "同时调节 " : "试调 ")+levels.join("，")+"。"+retakeZh,
                      warning+"Keep exposure fixed. Try "+levels.join(", ")+". "+retake);
    };
    auto single = [&](int i, int gap, bool highlight) {
        Gaps gaps{};
        gaps[i] = gap;
        return trial(gaps,highlight);
    };
    if (clipped || over>=0) {
        if (verifying || over<0)
            return action("check","高光超限","Highlight limit",
                          "请检查高光。若要调灯，请重新校准。","Check highlights. Restart calibration to change the lights.");
        return single(over,10,true);
    }
    if (!bad.isEmpty()) return action("check","请检查 "+bad+" 原片","Check "+bad,whyZh,why);
    if (!mix && (anchorCode<=0 || first.clipped))
        return action("check","先拍 "+lamps[anchor]+" 灯","Start with "+lamps[anchor],
                      "用基准灯记录整组相机设置。","Use the reference light to establish the common camera settings.");
    if (!mix && !verifying && index==anchor && !fixed) {
        result["autoLock"] = true;
        result["canLock"] = true;
    }
    if (full && balance.aligned()) {
        result["pointAligned"] = true;
        result["allReady"] = true;
        return action("ready","校准通过，可以使用","Calibration passed",
                      "三通道亮度偏差在正常范围内。保存后即可使用这组灯值。",
                      "RGB brightness is within tolerance. Save these light levels to use them.");
    }
    if (base && full && !verifying) {
        // Aim at the middle reading so both extremes can move. A lamp at
        // maximum (often blue) cannot brighten: lower both stronger lamps
        // instead. The symmetric lower bound protects a lamp already at 1.
        Gaps values{codes[0].toInt(),codes[1].toInt(),codes[2].toInt()};
        int low=0, high=255;
        for (int i=0; i<3; ++i) {
            if (dial[i]==1) low=std::max(low,values[i]);
            if (dial[i]==100) high=std::min(high,values[i]);
        }
        if (low-high>2*mixTolerance)
            return action("check","灯值已到调节极限","Lights at their limits",
                          "请核对片基取样位置和灯值，检查光路后重拍。",
                          "Check the sampled film base, light levels and optical path, then retake.");
        auto sorted=values;
        std::sort(sorted.begin(),sorted.end());
        const int aim=low>high ? (low+high)/2 : std::clamp(sorted[1],low,high);
        Gaps gaps{};
        for (int i=0; i<3; ++i)
            if (std::abs(values[i]-aim)>mixTolerance) gaps[i]=values[i]-aim;
        return trial(gaps,false);
    }
    // With only one or two exposures, a gap up to four can still fit a
    // common ±2 interval. Defer fine adjustment until the set is complete.
    int worst = -1, gap = 0;
    for (int i=0; i<3; ++i) {
        const int value = codes[i].toInt();
        if (value<0 || i==anchor || (!full && i!=index)) continue;
        const int delta = value-anchorCode;
        if (std::abs(delta)>std::abs(gap)) { worst=i; gap=delta; }
    }
    if (!full && (std::abs(gap)<=2*mixTolerance || (base && !verifying)))
        return action("ready","当前读数可用","Reading accepted",
                      "保持快门、光圈和 ISO，继续拍摄下一通道。","Keep shutter, aperture and ISO fixed for the next channel.");
    if (verifying)
        return action("limit","复测读数有偏差","Verification differs",
                      "保留首组灯值并记录偏差。若要调整，请重新校准。",
                      "Keep the original lights and record the difference. Restart calibration to adjust.");
    if (worst<0)
        return action("check","请复查灯光","Check the lights",
                      "请检查光路并重新拍摄。","Check the optical path and retake.");
    if ((gap<0 && dial[worst]>=100) || (gap>0 && dial[worst]<=1)) {
        if (mix && ((gap<0 && dial[anchor]>1) || (gap>0 && dial[anchor]<100)))
            return single(anchor,-gap,false);
        return action("check",lamps[worst]+" 灯已到调节极限",lamps[worst]+" at its limit",
                      "请检查灯值和光路，重新选择基准后整组重拍。",
                      "Check the lights and optical path. Start a new set with a new reference.");
    }
    return single(worst,gap,false);
}

} // namespace softloaf::trichrome::desktop
