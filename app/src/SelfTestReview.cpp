// Self-test checks for the defects found by the review of the whole F17 change (U047, BUGLOG ST-U047-n).
// Each check failed before its fix.
#include "AppController.hpp"
#include "ImageProvider.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QQuickWindow>
#include <QTransform>

#include <functional>

namespace fkapp {

namespace {
void settle(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}
} // namespace

void SelfTest::runReview() {
    const QString base = QDir(dir_).filePath(QStringLiteral("review"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    QMetaObject::invokeMethod(window_, "closeDialogs");

    // ST-U047-1: a library's print cell turns with "Turn This Print Upright" (and back with Undo) while the
    // scan's preview is not in memory yet — the cached thumbnail file kept its old orientation before
    {
        const QString folder = makeLibrary(2, QDir(base).filePath(QStringLiteral("lib")));
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
        settle(300);
        app_->waitIdle(600000);
        settle(200);
        // a print of the scan that is not on screen (its preview was never read)
        QString itemId;
        for (const auto& s : app_->project().scans)
            if (toQ(s.scanId) != app_->currentScanId() && !s.items.empty() && itemId.isEmpty())
                itemId = toQ(s.items.front().itemId);
        const QString key = QStringLiteral("item/") + itemId;
        const bool cached = !itemId.isEmpty() && app_->diskThumbs().contains(key);
        ThumbProvider provider(app_);
        const QImage before = provider.requestImage(key, nullptr, QSize());
        const int upright0 = itemId.isEmpty() ? 0 : app_->item(toStd(itemId))->upright;
        app_->rotateUpright(itemId, 1); // no events run: the preview cannot arrive in between
        const QImage turned = provider.requestImage(key, nullptr, QSize());
        const QImage expected = before.transformed(QTransform().rotate(90.0));
        const bool followed = !before.isNull() && before.width() != before.height() &&
                              turned.size() == expected.size() && turned == expected;
        // Undo, as the user does it: the print selected (its preview is only asked for), then Undo
        app_->selectItem(itemId);
        app_->undo();
        const QImage back = provider.requestImage(key, nullptr, QSize());
        const int upright1 = itemId.isEmpty() ? -1 : app_->item(toStd(itemId))->upright;
        const bool undone = upright1 == upright0 && back.size() == before.size() && back == before;
        check(QStringLiteral("ST-U047-1: a library print's cached thumbnail turns with Turn Upright and back "
                             "with Undo while its scan's preview is not in memory"),
              opened && cached && followed && undone,
              QStringLiteral("opened %1, cached file %2, %3x%4 → %5x%6 (expected %7x%8, same pixels %9), "
                             "after Undo upright %10 (was %11), same as before %12")
                  .arg(opened)
                  .arg(cached)
                  .arg(before.width())
                  .arg(before.height())
                  .arg(turned.width())
                  .arg(turned.height())
                  .arg(expected.width())
                  .arg(expected.height())
                  .arg(turned == expected)
                  .arg(upright1)
                  .arg(upright0)
                  .arg(back == before));
        app_->waitIdle(600000);
        app_->newProject();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        settle(200);
    }
}

} // namespace fkapp
