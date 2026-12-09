// image://fk/scan/<id>?rev and image://fk/item/<id>?rev — thumbnails held by AppController (memory only).
#pragma once

#include <QQuickImageProvider>

#include <atomic>

namespace fkapp {

class AppController;

class ThumbProvider : public QQuickImageProvider {
  public:
    explicit ThumbProvider(AppController* app) : QQuickImageProvider(QQuickImageProvider::Image), app_(app) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
    // Called before the QML engine is destroyed: a request from the image loader thread that is still waiting
    // for the UI thread gives up (within 50 ms), so the loader thread can stop while the UI thread waits for
    // it.
    void stopServing() { stopping_.store(true); }

  private:
    AppController* app_;
    std::atomic<bool> stopping_{false};
};

} // namespace fkapp
