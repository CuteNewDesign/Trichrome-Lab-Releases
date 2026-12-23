#pragma once

#include <mutex>
#include <map>

#include <QImage>
#include <QQuickImageProvider>

namespace softloaf::trichrome::desktop {

class TrichromeImageProvider : public QQuickImageProvider {
 public:
    TrichromeImageProvider();

    QImage requestImage(const QString& id, QSize* size,
                        const QSize& requestedSize) override;
    void setPreview(const QImage& image, const QImage& before);
    void clearPreview();
    void setCropSource(const QImage& image);
    void setThumbnail(int group_index, const QImage& image);
    void clearThumbnails();

 private:
    std::mutex mu_;
    QImage preview_, before_, cropSource_;
    std::map<int, QImage> thumbnails_;
};

}  // namespace softloaf::trichrome::desktop
