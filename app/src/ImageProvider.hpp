// image://fk/scan/<id>?rev and image://fk/item/<id>?rev — thumbnails held by AppController (memory), or read
// from the open library's thumbnail cache on QML's image loader thread (DiskThumbIndex, audit-perf #5).
#pragma once

#include "fk/color.hpp"

#include <QHash>
#include <QImage>
#include <QQuickImageProvider>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>

namespace fkapp {

class AppController;

/// U038b: the library's cached thumbnails (`cache/thumbs/*.jpg`) that are not held in memory, by image id
/// ("scan/<id>", "item/<id>"). Thread-safe: the UI thread fills it, the image loader thread reads it. An id
/// is listed only while no thumbnail of it is held in memory (a thumbnail made in this session wins).
class DiskThumbIndex {
  public:
    struct Entry {
        QString file;
        int rotation = 0; ///< UX-04: quarter turns of a scan thumbnail (a print's file: ST-U047-1)
        /// the display profile current when the library was opened (the cached files are display pixels)
        std::shared_ptr<const fk::Profile> profile;
    };
    void set(const QString& key, Entry e);
    void remove(const QString& key);
    void setRotation(const QString& key, int quarterTurns);
    void clear();
    bool contains(const QString& key) const;
    std::optional<Entry> find(const QString& key) const;
    int size() const;
    /// Diagnostics (self-test): files decoded, and how many of them on the UI thread.
    int decodes() const { return decodes_.load(); }
    int decodesOnUiThread() const { return decodesOnUi_.load(); }
    /// Reads an entry's picture (any thread): converted to the current display profile, turned by its
    /// rotation. Null when the file cannot be read.
    QImage load(const Entry& e, bool onUiThread) const;

  private:
    mutable std::mutex m_;
    QHash<QString, Entry> map_;
    mutable std::atomic<int> decodes_{0}, decodesOnUi_{0};
};

class ThumbProvider : public QQuickImageProvider {
  public:
    explicit ThumbProvider(AppController* app) : QQuickImageProvider(QQuickImageProvider::Image), app_(app) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
    // Called before the QML engine is destroyed: a request from the image loader thread that is still waiting
    // for the UI thread gives up (within 50 ms), so the loader thread can stop while the UI thread waits for
    // it.
    void stopServing() { stopping_.store(true); }
    /// Diagnostics (self-test, U038d): thumbnail requests ("scan/", "item/") served, and how many of them on
    /// the UI thread (a list whose Image is not asynchronous).
    int thumbRequests() const { return thumbRequests_.load(); }
    int thumbRequestsOnUiThread() const { return thumbRequestsOnUi_.load(); }

  private:
    QImage fromUiThread(const QString& id);
    AppController* app_;
    std::atomic<bool> stopping_{false};
    std::atomic<int> thumbRequests_{0}, thumbRequestsOnUi_{0};
};

} // namespace fkapp
