// Self-test section for F17 U041 (exploratory testing of the Library workflow): importing scans and folders
// into a library (the same folder twice, the same file twice in one import, non-ASCII and very long file
// names), the manual order changed while a filter hides part of the list, filters that hide everything.
// Every check here first failed on the code it guards (docs/v1/BUGLOG.md ST-U041-n) or records an area
// found clean.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include "fk/image_io.hpp"

#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>

namespace fkapp {

namespace {

void spinFor(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

} // namespace

void SelfTest::runLibraryFlows() {
    const QString d = QDir(dir_).filePath(QStringLiteral("libraryflows"));
    QDir(d).removeRecursively();
    QDir().mkpath(d + QStringLiteral("/roll"));
    auto settle = [] { spinFor(250); };
    auto grid = [&] { return qobject_cast<QAbstractItemModel*>(app_->libraryGridObj()); };
    auto ids = [&] {
        QStringList out;
        if (QAbstractItemModel* m = grid())
            for (int r = 0; r < m->rowCount(); ++r)
                out << m->data(m->index(r, 0), Qt::UserRole + 1).toString();
        return out;
    };
    auto scans = [&] { return app_->libraryView().value("scans").toInt(); };

    // three small scans (the fixture at a quarter of its size, 8-bit); the third has a long non-ASCII name
    fk::ImageInfo info;
    auto full = fk::readImageFile(fk::pathFromUtf8(toStd(scan_)), &info);
    if (!full) {
        skip(QStringLiteral("U041 library flows"), QStringLiteral("the scan cannot be read"));
        return;
    }
    const int k = 4;
    auto small = fk::ImageBuffer::create(full->width() / k, full->height() / k, full->channels(), 8);
    if (!small) return;
    for (int64_t y = 0; y < small->height(); ++y)
        for (int64_t x = 0; x < small->width(); ++x)
            for (int c = 0; c < full->channels(); ++c) {
                uint32_t sum = 0;
                for (int dy = 0; dy < k; ++dy)
                    for (int dx = 0; dx < k; ++dx)
                        sum += full->sample16(x * k + dx, y * k + dy, c);
                small->row(y)[x * full->channels() + c] = static_cast<uint8_t>(sum / (k * k) / 257);
            }
    const QString longName =
        QStringLiteral("夏の海 été ") + QString(60, QChar(u'長')) + QStringLiteral(".tif");
    const QStringList names{QStringLiteral("a01.tif"), QStringLiteral("a02.tif"), longName};
    QStringList files;
    for (const QString& n : names) {
        const QString f = QDir(d).filePath(QStringLiteral("roll/") + n);
        fk::WriteOptions o;
        o.bits = 8;
        o.dpiX = o.dpiY = info.dpiX > 0 ? info.dpiX / k : 75;
        auto sink = fk::createSink(fk::pathFromUtf8(toStd(f)), o);
        if (sink && (*sink)->begin({small->width(), small->height()}, small->channels(), 8).ok() &&
            (*sink)->writeRows(small->row(0), small->height(), small->rowBytes()).ok() &&
            (*sink)->finish().ok())
            files << f;
    }
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->newProject();
    app_->newLibrary(d, QStringLiteral("Flows"));
    QStringList notes;
    auto nc = connect(app_, &AppController::notification, this,
                      [&](const QString& text, const QString&) { notes << text; });
    const QUrl roll = QUrl::fromLocalFile(d + QStringLiteral("/roll"));
    app_->importFolder(roll);
    app_->waitIdle(600000);
    window_->setProperty("homeShown", false);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    app_->setLibraryView(QStringLiteral("sort"), QStringLiteral("added"));
    app_->setLibraryView(QStringLiteral("descending"), false);
    settle();
    const QStringList prints = ids();
    if (files.size() < 3 || scans() != 3 || prints.size() < 4) {
        check(QStringLiteral("U041 setup: a library of three scans with at least four prints"), false,
              QStringLiteral("files %1, scans %2, prints %3")
                  .arg(files.size())
                  .arg(scans())
                  .arg(prints.size()));
        disconnect(nc);
        return;
    }

    // ---- clean: a long non-ASCII file name is imported, listed and found by the text filter
    {
        bool listed = false;
        for (const QVariant& f : app_->libraryFolders())
            listed = listed || f.toMap().value("scans").toInt() == 3;
        app_->setLibraryView(QStringLiteral("text"), QStringLiteral("夏の海"));
        settle();
        const int found = static_cast<int>(ids().size());
        app_->setLibraryView(QStringLiteral("text"), QString());
        settle();
        check(QStringLiteral(
                  "U041 a long non-ASCII scan name is imported, listed and found by the text filter"),
              listed && found >= 1 && found < prints.size(),
              QStringLiteral("folder listed %1, found %2 of %3").arg(listed).arg(found).arg(prints.size()));
    }

    // ---- ST-U041-1: importing what the library already has says so (it used to do nothing, silently)
    {
        notes.clear();
        app_->importFolder(roll);
        app_->importScans({QUrl::fromLocalFile(files.at(0))});
        settle();
        const bool same = scans() == 3;
        const bool told = notes.size() == 2 && notes.at(0).contains(QLatin1String("3")) &&
                          notes.at(1).contains(QLatin1String("a01.tif"));
        check(QStringLiteral("U041 importing scans the library already has adds nothing and says so"),
              same && told,
              QStringLiteral("scans %1, notices: %2").arg(scans()).arg(notes.join(QStringLiteral(" | "))));
        // the same file twice in one import is one scan (clean)
        const QString copy = QDir(d).filePath(QStringLiteral("roll/a03.tif"));
        QFile::copy(files.at(0), copy);
        notes.clear();
        app_->importScans({QUrl::fromLocalFile(copy), QUrl::fromLocalFile(copy)});
        app_->waitIdle(600000);
        settle();
        check(QStringLiteral("U041 the same file twice in one import becomes one scan"), scans() == 4,
              QStringLiteral("scans %1").arg(scans()));
    }

    // ---- ST-U041-2: moving a print while a filter hides others keeps the hidden prints where they were
    {
        app_->setLibraryView(QStringLiteral("sort"), QStringLiteral("added"));
        settle();
        const QStringList before = ids();
        // rate the second and the fourth, show only those, move the fourth before the second
        const QString b = before.at(1), dd = before.at(3);
        app_->setLibraryMeta(b, {{"rating", 3}});
        app_->setLibraryMeta(dd, {{"rating", 3}});
        app_->setLibraryView(QStringLiteral("minRating"), 3);
        settle();
        const QStringList filtered = ids();
        app_->libraryMove(dd, QStringLiteral("earlier"));
        settle();
        const QStringList movedShown = ids();
        app_->setLibraryView(QStringLiteral("minRating"), 0);
        settle();
        const QStringList after = ids();
        QStringList expected = before;
        expected.removeAll(dd);
        expected.insert(1, dd); // just before the print it was moved over; nothing else changes place
        check(
            QStringLiteral("U041 moving a print while a filter hides others keeps the hidden ones in place"),
            filtered == QStringList({b, dd}) && movedShown == QStringList({dd, b}) && after == expected &&
                app_->libraryView().value("sort").toString() == QLatin1String("manual"),
            QStringLiteral("filtered %1, moved %2, after %3, expected %4")
                .arg(filtered.size())
                .arg(movedShown == QStringList({dd, b}))
                .arg(after.indexOf(before.at(0)))
                .arg(after == expected));
        // and it is kept after saving and reopening
        app_->saveProject();
        const QVariantList libs = app_->libraryCards();
        QString libFolder;
        for (const QVariant& l : libs)
            if (l.toMap().value("current").toBool()) libFolder = l.toMap().value("folder").toString();
        app_->newProject();
        app_->openLibrary(libFolder);
        window_->setProperty("homeShown", false);
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        settle();
        check(QStringLiteral("U041 the manual order made under a filter is kept after saving and reopening"),
              ids() == expected, QStringLiteral("same %1").arg(ids() == expected));
    }

    // ---- clean: a filter that hides every print leaves an empty grid with a way out, Clear brings them back
    {
        const int all = static_cast<int>(ids().size());
        app_->setLibraryView(QStringLiteral("minRating"), 5);
        settle();
        const int none = static_cast<int>(ids().size());
        QQuickItem* empty = findItem(QStringLiteral("libraryEmpty"));
        const bool emptyShown = empty && empty->isVisible();
        QMetaObject::invokeMethod(findItem(QStringLiteral("libraryView")), "clearFilter");
        settle();
        check(QStringLiteral(
                  "U041 a filter that hides every print shows the empty state; Clear shows them again"),
              none == 0 && emptyShown && ids().size() == all,
              QStringLiteral("hidden to %1, empty state %2, back to %3")
                  .arg(none)
                  .arg(emptyShown)
                  .arg(ids().size()));
    }
    disconnect(nc);
    QMetaObject::invokeMethod(window_, "closeDialogs");
}

} // namespace fkapp
