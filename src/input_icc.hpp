#pragma once

#include <QByteArray>
#include <QString>
#include <opencv2/core.hpp>

namespace softloaf::trichrome::desktop {

inline constexpr int kMaxInputIccBytes = 32 * 1024 * 1024;

// Validate the actual device-to-working-space transform before accepting a
// selection. The description is optional and never used as profile identity.
bool ValidateInputIcc(const QByteArray& data, QString* description, QString* error);

// The ICC is an input calibration for the supplied native RGB samples. Its TRCs
// or LUT run once, without applying a camera matrix or an sRGB encoding first.
// Success replaces rgb with linear Rec.2020 RGB. Failure leaves rgb untouched.
bool ApplyInputIcc(const QByteArray& data, cv::Mat& rgb, QString* error);

}  // namespace softloaf::trichrome::desktop
