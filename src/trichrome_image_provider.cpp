#include "trichrome_image_provider.hpp"

#include <QSize>

namespace softloaf::trichrome::desktop {

TrichromeImageProvider::TrichromeImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image) {}

QImage TrichromeImageProvider::requestImage(const QString& id, QSize* size,
                                            const QSize& requestedSize) {
    std::lock_guard<std::mutex> lock(mu_);
    QImage image = id.startsWith("before") ? before_ : preview_;
    if (id.startsWith(QStringLiteral("crop")) && !cropSource_.isNull()) image = cropSource_;
    if (id.startsWith(QStringLiteral("thumbnail/"))) {
        bool ok = false;
        const int group_index = id.mid(10).section(u'?', 0, 0).toInt(&ok);
        const auto it = ok ? thumbnails_.find(group_index) : thumbnails_.end();
        image = it == thumbnails_.end() ? QImage() : it->second;
    }
    if (size) *size = image.size();
    if (requestedSize.isValid() && !image.isNull()) {
        return image.scaled(requestedSize, Qt::KeepAspectRatio,
                               Qt::SmoothTransformation);
    }
    return image;
}

void TrichromeImageProvider::setPreview(const QImage& image, const QImage& before) {
    std::lock_guard<std::mutex> lock(mu_);
    preview_ = image;
    before_ = before;
}

void TrichromeImageProvider::setCropSource(const QImage& image) {
    std::lock_guard<std::mutex> lock(mu_);
    cropSource_ = image;
}

void TrichromeImageProvider::clearPreview() {
    std::lock_guard<std::mutex> lock(mu_);
    preview_ = QImage();
    before_ = QImage();
}

void TrichromeImageProvider::setThumbnail(int group_index, const QImage& image) {
    std::lock_guard<std::mutex> lock(mu_);
    if (group_index < 0 || image.isNull()) return;

    constexpr int kThumbnailWidth = 320;
    constexpr int kThumbnailHeight = 200;
    if (image.width() > kThumbnailWidth || image.height() > kThumbnailHeight) {
        thumbnails_[group_index] =
            image.scaled(kThumbnailWidth, kThumbnailHeight, Qt::KeepAspectRatio,
                         Qt::SmoothTransformation);
    } else {
        thumbnails_[group_index] = image;
    }
}

void TrichromeImageProvider::clearThumbnails() {
    std::lock_guard<std::mutex> lock(mu_);
    thumbnails_.clear();
}

}  // namespace softloaf::trichrome::desktop
