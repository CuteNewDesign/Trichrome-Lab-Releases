#pragma once

#include "desktop_decoder.hpp"
#include "film_flat.hpp"
#include "raw_channel_assignment.hpp"
#include "source_metadata.hpp"
#include <QCollator>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QSet>
#include <QStringList>
#include <algorithm>
#include <array>
#include <filesystem>

namespace softloaf::trichrome::desktop::studioflat {

struct Result {
    QJsonObject profile;
    QStringList files; // RGB order on success; displayed order when asking the user.
    QString error;
    bool ask = false;
};

// Called on a worker thread. Store relative spatial gains, never a color transform.
// "order" describes the files in the exact order displayed to the user.
inline Result build(QStringList files, QString kind, QString sensor, QString order) {
    const bool tri = kind == "tri", mono = sensor == "mono";
    const auto fail = [](const QString& error) { return Result{{}, {}, error}; };
    if ((!tri && kind != "white" && kind != "mix") ||
        (sensor != "bayer" && !(tri && mono)))
        return fail("Invalid flat capture mode / 平场拍摄模式无效");
    if (files.size() != (tri ? 3 : 1))
        return fail(tri ? "Select three RGB flat RAWs / 请选择三张 RGB 空灯板 RAW"
                        : "Select one flat RAW / 请选择一张空灯板 RAW");
    const QString rgb = "RGB";
    if (!order.isEmpty() && (!tri || order.size() != 3 ||
        !order.contains('R') || !order.contains('G') || !order.contains('B')))
        return fail("Invalid channel order / 平场通道顺序无效");

    try {
        const auto pathOf = [](const QString& s) { return std::filesystem::path(s.toStdU16String()); };
        QSet<QString> paths;
        for (const auto& file : files) {
            const QFileInfo f(file);
            const auto path = f.canonicalFilePath();
            if (!f.isFile() || path.isEmpty() || !LooksLikeRaw(pathOf(path)) || paths.contains(path))
                return fail("Select distinct, readable flat RAWs / 请选择可读取且不重复的空灯板 RAW");
            paths.insert(path);
        }
        if (tri && order.isEmpty()) {
            QCollator collator;
            collator.setNumericMode(true);
            std::sort(files.begin(), files.end(), collator);
        }
        const auto ask = [&] { return Result{{}, files, {}, true}; };

        // Check the camera, crop and optics before decoding any large pixel buffers.
        // Shutter is not a matching constraint for a relative illumination map.
        const QStringList roles{"red", "green", "blue"};
        std::array<QJsonObject, 3> records;
        for (int i = 0; i < files.size(); ++i) {
            records[i] = ReadCaptureJson(pathOf(files[i]));
            if (!records[i]["available"].toBool() || records[i]["sensor_roi"].toArray().size() != 14)
                return fail("Cannot read flat metadata / 无法读取平场拍摄参数");
        }
        if (tri) {
            QJsonArray refs, captures;
            for (int i = 0; i < 3; ++i) {
                auto ref = records[0], current = records[i];
                ref.remove("exposure_seconds");
                ref["role"] = roles[i];
                current["role"] = roles[i];
                refs.append(ref);
                captures.append(current);
            }
            QString reason;
            if (!ValidateCalibrationCaptures({{"sources", refs}, {"sensor_mode", sensor},
                                              {"require_roi", true}}, captures, sensor, &reason))
                return fail("Flat capture settings differ / " + reason);
        }

        QStringList assigned{"", "", ""};
        std::array<QJsonObject, 3> sources;
        chartfield::Maps maps;
        cv::Size full;
        for (int i = 0; i < files.size(); ++i) {
            int channel = tri ? (order.isEmpty() ? channel_assignment::namedChannel(files[i])
                                                  : int(rgb.indexOf(order[i]))) : 0;
            if (channel == -2 || (mono && channel < 0)) return ask();

            // Single-shot: decode once. Three-shot: release each full image before
            // opening the next, retaining only the reduced gain for its assigned plane.
            const QFileInfo before(files[i]);
            const auto size = before.size();
            const auto modified = before.lastModified();
            auto image = DecodeLinear(pathOf(files[i]), mono, DecodeMode::kExport);
            const QFileInfo after(files[i]);
            if (after.size() != size || after.lastModified() != modified)
                return fail("Flat changed during reading / 读取期间平场文件发生了变化");
            if (image.empty() || image.data.type() != (mono ? CV_32FC1 : CV_32FC3))
                return fail("Cannot decode flat RAW / 平场 RAW 解码失败");
            if (full.empty()) full = image.data.size();
            if (image.data.size() != full)
                return fail("Flat image sizes differ / 平场图尺寸不一致");
            if (tri && order.isEmpty() && !mono) {
                const int guess = channel_assignment::dominantChannel(image.data);
                if (channel < 0) channel = guess;
                else if (guess >= 0 && guess != channel) return ask();
            }
            if (channel < 0 || !assigned[channel].isEmpty()) return ask();

            for (int c = channel; c < (tri ? channel + 1 : 3); ++c) {
                cv::Mat plane;
                if (mono) plane = image.data;
                else cv::extractChannel(image.data, plane, c);
                if (tri || c == 2) image.data.release();

                maps[c] = chartfield::measured(plane);
                if (maps[c].empty()) {
                    const double clipped = 100. * cv::countNonZero(plane >= .995f) / plane.total();
                    const auto error = clipped > .01
                        ? QStringLiteral("%1 flat too bright; shorten shutter / %1 通道平场过亮，请缩短快门重拍")
                        : QStringLiteral("%1 flat rejected; check exposure and uniformity / %1 通道平场无效，请检查曝光、遮挡与均匀度");
                    return fail(error.arg(rgb[c]));
                }
                assigned[c] = files[i];
                sources[c] = records[i];
                sources[c]["role"] = roles[c];
            }
        }

        QJsonArray flatSources, references;
        for (auto record : sources) {
            flatSources.append(record);
            record.remove("exposure_seconds");
            references.append(record);
        }
        QJsonObject info{{"used", "measured"}, {"scope", "chart_and_film"}, {"sources", flatSources}};
        QJsonObject profile{{"input_kind", kind}, {"sensor_mode", sensor}, {"sources", references},
                            {"chart_flat_field", info}, {"film_flat", PackFilmFlat(maps, full)}};
        FilmFlat check;
        if (!UnpackFilmFlat(profile, check))
            return fail("Invalid flat gain map / 平场增益图无效");
        return {profile, tri ? assigned : files, {}};
    } catch (...) {
        return fail("Failed to process flat RAW / 无法处理平场 RAW");
    }
}

} // namespace softloaf::trichrome::desktop::studioflat
