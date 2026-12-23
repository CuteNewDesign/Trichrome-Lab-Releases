#pragma once

#include <cmath>
#include <string>
#include "dcp_fixture.hpp"
#include "dcp_pipeline.hpp"
#include "softloaf_trichrome/trichrome_color_pipeline.hpp"

inline void CheckDcpProfiles(void (*check)(bool, const std::string&)) {
    using namespace softloaf::trichrome;
    using namespace softloaf::trichrome::desktop;
    CompositeMetadata meta;
    meta.representative.available = true;
    meta.representative.make = "Lab";
    meta.representative.model = "Test camera";
    meta.system_identity = "test-rig";
    meta.provenance_json = R"({"sources":[{"available":true,"model":"Test camera"},
        {"available":true,"model":"Test camera"},{"available":true,"model":"Test camera"}]})";

    ImageBuf input;
    input.state = ColorState::kTrichromeNativeLinear;
    input.color_space = kTrichromeNativeSpace;
    cv::Mat storage(40, 1027, CV_32FC3, cv::Scalar::all(0.5));
    input.data = storage(cv::Rect(1, 1, 1025, 38)); // Non-contiguous rows.
    for (int x = 0; x < input.width(); ++x)
        input.data.at<cv::Vec3f>(0, x) = cv::Vec3f::all(0.1f + x * 0.00001f);
    const auto original = storage.clone();
    QString error;
    DcpSettings profile;
    check(!ParseDcpSettings("bad", &profile, &error), "reject malformed DCP");
    check(!ParseDcpSettings(MakeTestDcp(""), &profile, &error), "reject DCP without camera");
    for (bool tri : {false, true}) {
        const auto model = tri ? DcpCameraModel(meta, profile) : QStringLiteral("Lab Test camera");
        for (bool curved : {false, true}) {
            const auto bytes = MakeTestDcp(model, !curved, curved);
            check(ParseDcpSettings(bytes, &profile, &error) && profile.embeddable == !curved,
                  "parse profile and honor DCP embedding policy");
            check(DcpMatchesCapture(meta, profile, tri) && !DcpMatchesCapture(meta, profile, !tri),
                  "distinguish camera and composite DCP identities");
            check(ConvertDcpToLinearRec2020(input, meta, profile, !tri, &error).empty(),
                  "reject mismatched DCP at render time");
            const auto out = ConvertDcpToLinearRec2020(input, meta, profile, tri, &error);
            check(!out.empty() && out.state == ColorState::kWorkingLinear &&
                  out.color_space == kTrichromeWorkingSpace, "render DCP: " + error.toStdString());
            if (out.empty()) continue;
            const float gray = out.data.at<cv::Vec3f>(1, 0)[1];
            check(std::abs(gray - (curved ? 0.75f : 0.5f)) < 0.005f, "honor DCP tone curve");
            const auto* ramp = out.data.ptr<cv::Vec3f>(0);
            bool increasing = true;
            for (int x = 1; x < input.width(); ++x) increasing &= ramp[x][1] > ramp[x - 1][1];
            check(increasing, "preserve steps smaller than one 16-bit level");
            check(cv::norm(storage, original, cv::NORM_INF) == 0, "preserve native DCP samples");
        }
    }
}
