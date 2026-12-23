#pragma once

#include <QRectF>
#include <QVariantMap>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>

namespace softloaf::trichrome::desktop {

// Clockwise quarter turns, then horizontal flip, then clockwise fine angle.
// Crop coordinates are relative to the centered, straightened field of view.
struct FrameGeometry {
    int turns = 0;
    bool mirror = false;
    double angle = 0;
    QRectF crop{0, 0, 1, 1};

    explicit FrameGeometry(const QVariantMap& map) {
        turns = map.value("turns").toInt() & 3;
        mirror = map.value("mirror").toBool();
        const double degrees = map.value("angle").toDouble();
        if (validAngle(degrees)) angle = degrees;
        const QRectF rect(map.value("x").toDouble(), map.value("y").toDouble(),
                          map.value("w", 1).toDouble(), map.value("h", 1).toDouble());
        if (valid(rect)) crop = rect;
    }

    QVariantMap toMap() const {
        const bool tilted = angle != 0 && validAngle(angle);
        if (!turns && !mirror && !tilted && crop == QRectF(0, 0, 1, 1)) return {};
        QVariantMap map{{"turns",turns},{"mirror",mirror},{"x",crop.x()},{"y",crop.y()},
                        {"w",crop.width()},{"h",crop.height()}};
        if (tilted) map["angle"] = angle;
        return map;
    }

    static bool validAngle(double degrees) {
        return std::isfinite(degrees) && std::abs(degrees) <= 15.0;
    }

    static bool valid(const QRectF& r) {
        return r.width() > 0 && r.height() > 0 && r.x() >= -1e-9 && r.y() >= -1e-9 &&
               r.right() <= 1.0 + 1e-9 && r.bottom() <= 1.0 + 1e-9;
    }
    bool select(const QRectF& selection) {
        if (!valid(selection)) return false;
        crop = QRectF(crop.x() + selection.x()*crop.width(), crop.y() + selection.y()*crop.height(),
                      selection.width()*crop.width(), selection.height()*crop.height());
        return valid(crop);
    }

    static QRectF clockwise(const QRectF& r) {
        return {1-r.bottom(),r.x(),r.height(),r.width()};
    }
    static QRectF reflect(const QRectF& r) {
        return {1-r.right(),r.y(),r.width(),r.height()};
    }

    bool edit(const QString& operation) {
        if (operation == "reset") {
            turns = 0;
            mirror = false;
            angle = 0;
            crop = {0,0,1,1};
        } else if (operation == "uncrop") {
            crop = {0,0,1,1};
        } else if (operation == "left" || operation == "right") {
            const int step = operation == "right" ? 1 : 3;
            turns = (turns + (mirror ? 4-step : step)) % 4;
            for (int i=0; i<step; ++i) crop = clockwise(crop);
        } else if (operation == "horizontal" || operation == "vertical") {
            mirror = !mirror;
            angle = -angle;
            if (operation == "vertical") {
                turns = (turns + 2) % 4;
                crop = {crop.x(),1-crop.bottom(),crop.width(),crop.height()};
            } else crop = reflect(crop);
        } else return false;
        return true;
    }

    void apply(cv::Mat& pixels) const {
        if (pixels.empty()) return;
        // Use the same cover factor as the live preview but take an inscribed
        // rectangle at native pixel scale instead of upsampling the result.
        const double radians = validAngle(angle) ? (mirror ? -angle : angle) * CV_PI / 180.0 : 0;
        const double c = std::cos(radians), s = std::sin(radians);
        const double aspect = double(std::max(pixels.cols,pixels.rows)) / std::min(pixels.cols,pixels.rows);
        const double cover = c + aspect * std::abs(s);
        const int width = std::max(1, int(std::floor(pixels.cols / cover)));
        const int height = std::max(1, int(std::floor(pixels.rows / cover)));

        // Map the crop back before rounding. This keeps the same pixels
        // when flipping a crop on odd dimensions, and limits peak memory.
        QRectF source = mirror ? reflect(crop) : crop;
        for (int step=0; step<(4-turns)%4; ++step) source = clockwise(source);
        auto edge = [](double value, int size) {
            return static_cast<int>(std::floor(value * size + 0.5 + 1e-8));
        };
        const int x = std::clamp(edge(source.x(),width),0,width-1);
        const int y = std::clamp(edge(source.y(),height),0,height-1);
        const int endX = std::clamp(edge(source.right(),width),x+1,width);
        const int endY = std::clamp(edge(source.bottom(),height),y+1,height);
        cv::Mat result;
        if (radians != 0) {
            // Invert all edits in one pass, allocating only the selected area.
            // Reflection reverses the fine angle in source coordinates.
            const cv::Matx22d unlevel(c, s, -s, c);
            const cv::Vec2d center((pixels.cols-1)*0.5, (pixels.rows-1)*0.5);
            const cv::Vec2d shift((x+endX-width)*0.5, (y+endY-height)*0.5);
            constexpr int cosine[] = {1, 0, -1, 0};
            const int ct = cosine[turns], st = cosine[(turns+3)%4];
            const int flip = mirror ? -1 : 1;
            const auto inverse = unlevel * cv::Matx22d(ct*flip, st, -st*flip, ct);
            cv::Size size(endX-x, endY-y);
            if (turns % 2) std::swap(size.width, size.height);
            const cv::Vec2d origin = center + unlevel * shift
                - inverse * cv::Vec2d((size.width-1)*0.5, (size.height-1)*0.5);
            const cv::Matx23d map(inverse(0,0), inverse(0,1), origin[0],
                                  inverse(1,0), inverse(1,1), origin[1]);
            cv::warpAffine(pixels, result, map, size,
                           cv::WARP_INVERSE_MAP | cv::INTER_CUBIC, cv::BORDER_REPLICATE);
            pixels = std::move(result);
            return;
        }
        cv::Mat roi = pixels(cv::Rect(x,y,endX-x,endY-y));
        if (turns == 1 || turns == 3) {
            cv::transpose(roi,result);
            if (turns == 3 || !mirror)
                cv::flip(result,result,turns == 1 ? 1 : mirror ? -1 : 0);
        } else if (turns == 2 || mirror) {
            cv::flip(roi,result,turns == 0 ? 1 : mirror ? 0 : -1);
        } else if (roi.size() != pixels.size()) {
            result = roi.clone();
        } else return;
        pixels = std::move(result);
    }
};

} // namespace softloaf::trichrome::desktop
