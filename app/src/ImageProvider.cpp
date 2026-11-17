#include "ImageProvider.hpp"

#include "AppController.hpp"

#include <QMetaObject>
#include <QSemaphore>
#include <QThread>

#include <memory>

namespace fkapp {

QImage ThumbProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
    // Image providers may be called from QML's image loader thread (Image.asynchronous): the thumbnail is
    // read on the UI thread. The loader thread never blocks on the UI thread without a way out: when the QML
    // engine is destroyed, the UI thread waits for the loader thread, and a blocking call made then would
    // never return (FrameKeeper hung on quit while library thumbnails were loading). The request is queued
    // and waited for in 50 ms steps, and gives up once stopServing() was called.
    QImage img;
    if (app_->thread() == QThread::currentThread()) {
        img = app_->thumbnail(id);
    } else {
        struct Pending {
            QSemaphore done;
            QImage img;
        };
        auto pending = std::make_shared<Pending>(); // outlives a request that gave up
        bool served = false;
        if (!stopping_.load()) {
            AppController* app = app_;
            QMetaObject::invokeMethod(
                app_,
                [app, id, pending] {
                    pending->img = app->thumbnail(id);
                    pending->done.release();
                },
                Qt::QueuedConnection);
            while (!(served = pending->done.tryAcquire(1, 50)) && !stopping_.load()) {
            }
        }
        if (served) img = pending->img;
    }
    if (img.isNull()) {
        img = QImage(4, 4, QImage::Format_RGB32);
        img.fill(QColor(0x1B, 0x1C, 0x1F));
    }
    if (requestedSize.isValid() && requestedSize.width() > 0 && requestedSize.height() > 0)
        img = img.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (size) *size = img.size();
    return img;
}

} // namespace fkapp
