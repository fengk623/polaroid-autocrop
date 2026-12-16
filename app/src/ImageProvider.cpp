#include "ImageProvider.hpp"

#include "AppController.hpp"
#include "Display.hpp"

#include <QMetaObject>
#include <QSemaphore>
#include <QThread>
#include <QTransform>

#include <memory>

namespace fkapp {

// ---- disk thumbnails (audit-perf #5) ----------------------------------------------------------------------

void DiskThumbIndex::set(const QString& key, Entry e) {
    std::lock_guard<std::mutex> lk(m_);
    map_.insert(key, std::move(e));
}

void DiskThumbIndex::remove(const QString& key) {
    std::lock_guard<std::mutex> lk(m_);
    map_.remove(key);
}

void DiskThumbIndex::setRotation(const QString& key, int quarterTurns) {
    std::lock_guard<std::mutex> lk(m_);
    if (auto it = map_.find(key); it != map_.end()) it->rotation = quarterTurns;
}

void DiskThumbIndex::clear() {
    std::lock_guard<std::mutex> lk(m_);
    map_.clear();
}

bool DiskThumbIndex::contains(const QString& key) const {
    std::lock_guard<std::mutex> lk(m_);
    return map_.contains(key);
}

std::optional<DiskThumbIndex::Entry> DiskThumbIndex::find(const QString& key) const {
    std::lock_guard<std::mutex> lk(m_);
    auto it = map_.constFind(key);
    if (it == map_.cend()) return std::nullopt;
    return *it;
}

int DiskThumbIndex::size() const {
    std::lock_guard<std::mutex> lk(m_);
    return static_cast<int>(map_.size());
}

QImage DiskThumbIndex::load(const Entry& e, bool onUiThread) const {
    ++decodes_;
    if (onUiThread) ++decodesOnUi_;
    QImage img(e.file);
    if (img.isNull()) return img;
    // the file holds display pixels of the profile current when the library was opened (as the thumbnails
    // read into memory at open did before)
    if (e.profile) convertDisplayImage(img, *e.profile, currentDisplayProfile().profile);
    if (e.rotation) img = img.transformed(QTransform().rotate(90.0 * e.rotation));
    return img;
}

// ---- provider ---------------------------------------------------------------------------------------------

QImage ThumbProvider::fromUiThread(const QString& id) {
    // Image providers may be called from QML's image loader thread (Image.asynchronous): the thumbnail is
    // read on the UI thread. The loader thread never blocks on the UI thread without a way out: when the QML
    // engine is destroyed, the UI thread waits for the loader thread, and a blocking call made then would
    // never return (FrameKeeper hung on quit while library thumbnails were loading). The request is queued
    // and waited for in 50 ms steps, and gives up once stopServing() was called.
    if (app_->thread() == QThread::currentThread()) return app_->thumbnail(id);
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
    return served ? pending->img : QImage();
}

QImage ThumbProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
    const QString kind = id.section(QLatin1Char('/'), 0, 0);
    const QString key = id.section(QLatin1Char('/'), 1).section(QLatin1Char('?'), 0, 0);
    const bool onUi = app_->thread() == QThread::currentThread();
    QImage img;
    if (kind == QLatin1String("scan") || kind == QLatin1String("item")) {
        ++thumbRequests_;
        if (onUi) ++thumbRequestsOnUi_;
    }
    // U038b: a library's cached thumbnail is read here, on the image loader thread, without the UI thread
    // (T27 does not apply: nothing waits for the UI thread on this path)
    if (kind == QLatin1String("scan") || kind == QLatin1String("item"))
        if (auto e = app_->diskThumbs().find(kind + QLatin1Char('/') + key))
            img = app_->diskThumbs().load(*e, onUi);
    if (img.isNull()) img = fromUiThread(id);
    // the single view's print: the proxy crop when the scan is read, else its cached thumbnail
    if (img.isNull() && kind == QLatin1String("print"))
        if (auto e = app_->diskThumbs().find(QStringLiteral("item/") + key))
            img = app_->diskThumbs().load(*e, onUi);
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
