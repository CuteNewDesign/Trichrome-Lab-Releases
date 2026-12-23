#pragma once

#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <opencv2/core.hpp>

// Both the calibration window and independent flats use the same RGB evidence.
namespace softloaf::trichrome::desktop::channel_assignment {
inline int namedChannel(const QString& path) {
    static const QRegularExpression token(
        QStringLiteral(R"((?:^|[\s_.\-(])(red|green|blue|[rgb红绿蓝])(?=$|[\s_.\-()]))"),
        QRegularExpression::CaseInsensitiveOption);
    auto it=token.globalMatch(QFileInfo(path).completeBaseName());
    if(!it.hasNext()) return -1;
    const QString value=it.next().captured(1).toLower();
    if(it.hasNext()) return -2;
    if(value.startsWith("r") || value=="红") return 0;
    if(value.startsWith("g") || value=="绿") return 1;
    return 2;
}

inline int dominantChannel(const cv::Mat& linear) {
    if(linear.channels()!=3) return -1;
    const auto means=cv::mean(linear);
    for(int c=0;c<3;c++)
        if(means[c]>.008 && means[c]>1.25*std::max(means[(c+1)%3],means[(c+2)%3]))
            return c;
    return -1;
}
} // namespace softloaf::trichrome::desktop::channel_assignment
