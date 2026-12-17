// Self-test checks for the Windows re-test, round 4 (build 179dd94, U064): #70 the library single view's
// filmstrip tip names the same review state as the single view's Status row (automatic, reviewed, check
// recommended; before and after export), and N-1b (#89) a graded file named "<scan>_Pnn_EDIT-graded" (no
// "_vNNN") is matched by its name in the multi-file relink dialog. Every OS.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>

#include <functional>

namespace fkapp {

namespace {

void settleR4(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

QList<QQuickItem*> namedR4(QQuickItem* root, const QString& name) {
    QList<QQuickItem*> out;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* i) {
        if (!i) return;
        if (i->objectName() == name) out << i;
        for (QQuickItem* c : i->childItems())
            walk(c);
    };
    walk(root);
    return out;
}

} // namespace

void SelfTest::runWinRound4() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QString base = QDir(dir_).filePath(QStringLiteral("winround4"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    const QString exportDir = QDir(base).filePath(QStringLiteral("export"));
    QDir().mkpath(exportDir);
    window_->resize(1440, 900);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->setSetting(QStringLiteral("showFilmstrip"), true);
    app_->newProject();
    app_->newLibrary(base, QStringLiteral("Round4"));
    app_->importScans({scan_});
    app_->waitIdle(300000);
    window_->setProperty("homeShown", false);
    settleR4(400);
    QStringList ids;
    for (const auto& s : app_->project().scans)
        for (const auto& it : s.items)
            ids << toQ(it.itemId);
    if (ids.size() < 3) {
        skip(QStringLiteral("U064 Windows round 4 checks"),
             QStringLiteral("the scan has fewer than three prints"));
        return;
    }

    // ---- #70: the library single view's filmstrip tip names the Status row's review state
    // -----------------
    {
        // an automatic print (high confidence, unreviewed), a reviewed one, a "check recommended" one
        std::vector<std::pair<fk::ItemRecord*, double>> was;
        const double conf[3] = {0.97, 0.97, 0.70};
        for (int i = 0; i < 3; ++i)
            for (auto& s : app_->project().scans)
                for (auto& it : s.items)
                    if (toQ(it.itemId) == ids[i]) {
                        was.emplace_back(&it, it.confidence);
                        it.confidence = conf[i];
                    }
        for (int i = 0; i < 3; ++i) {
            app_->setReviewed(ids[i], true);
            if (i != 1) app_->setReviewed(ids[i], false);
        }
        settleR4(250);
        // the tip of the single view's filmstrip cell and the single view's Status row, for each print
        auto singleTips = [&] {
            app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
            window_->setProperty("homeShown", false);
            app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
            app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("single"));
            QStringList out;
            for (int i = 0; i < 3; ++i) {
                app_->librarySelect(ids[i]);
                settleR4(300);
                QString tip = QStringLiteral("(no cell)");
                findItemIf([&](QQuickItem* c) {
                    if (c->objectName() != QLatin1String("libraryFilmstripCell") ||
                        c->property("itemId").toString() != ids[i])
                        return false;
                    tip = c->property("tipText").toString();
                    return true;
                });
                const QString status = app_->libraryLoupe(ids[i]).value("status").toString();
                out << tip << status;
            }
            app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
            app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
            settleR4(200);
            return out;
        };
        const QString accepted = tr("Accepted automatically"), reviewed = tr("Reviewed"),
                      checkRec = tr("Check recommended"), required = tr("review required");
        auto agrees = [&](const QStringList& t, bool exported) {
            const QString want[3] = {accepted, reviewed, checkRec};
            bool ok = t.size() == 6;
            for (int i = 0; ok && i < 3; ++i) {
                const QString tip = t[2 * i], status = t[2 * i + 1];
                const QString line = tip.section(QLatin1Char('\n'), 1);
                ok = status.contains(want[i]) && line == status && !tip.contains(required) &&
                     (!exported || line.contains(tr("Exported")));
            }
            return ok;
        };
        const QStringList before = singleTips();
        app_->setExportFolder(QUrl::fromLocalFile(exportDir));
        app_->exportImageAreas({});
        app_->waitIdle(300000);
        settleR4(250);
        const QStringList after = singleTips();
        for (auto& [rec, c] : was)
            rec->confidence = c;
        auto show = [](const QStringList& t) {
            QStringList s;
            for (int i = 0; i + 1 < t.size(); i += 2)
                s << QStringLiteral("tip \"%1\" / status \"%2\"")
                         .arg(QString(t[i]).replace(QLatin1Char('\n'), QStringLiteral(" | ")), t[i + 1]);
            return s.join(QStringLiteral("; "));
        };
        check(QStringLiteral("#70 the library single view's filmstrip tip names the Status row's review "
                             "state (automatic, reviewed, check recommended), before and after export"),
              agrees(before, false) && agrees(after, true),
              QStringLiteral("before: %1 — after export: %2").arg(show(before), show(after)));
    }

    // ---- N-1b (#89): "<scan>_Pnn_EDIT-graded" (no version) is matched by its name, no "choose"
    // ------------
    {
        const QStringList edits =
            QDir(exportDir).entryList({QStringLiteral("*_EDIT_v001.tif")}, QDir::Files, QDir::Name);
        const QString gdir = QDir(base).filePath(QStringLiteral("graded"));
        QDir().mkpath(gdir);
        QVariantList files;
        for (const QString& e : edits) {
            QString stem = QFileInfo(e).completeBaseName();
            stem.chop(5); // "_v001"
            const QString to = QDir(gdir).filePath(stem + QStringLiteral("-graded.tif"));
            QFile::copy(QDir(exportDir).filePath(e), to);
            files << to;
        }
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        app_->relinkFiles(files);
        app_->waitIdle(300000);
        settleR4(300);
        disconnect(c);
        QObject* dlg = window_->findChild<QObject*>(QStringLiteral("relinkDialog"));
        QQuickItem* content = dlg ? dlg->property("contentItem").value<QQuickItem*>() : nullptr;
        QStringList badges;
        for (QQuickItem* b : namedR4(content, QStringLiteral("relinkDecision")))
            badges << b->property("text").toString();
        int unique = 0, byName = 0;
        for (const QVariant& r : rows) {
            const QVariantMap m = r.toMap();
            if (m.value("decision").toString() == QLatin1String("unique")) ++unique;
            const QVariantList opts = m.value("options").toList();
            if (opts.isEmpty()) continue;
            for (const QVariant& e : opts.first().toMap().value("evidence").toList())
                if (e.toMap().value("kind").toString() == QLatin1String("file_name") &&
                    e.toMap().value("supports").toBool())
                    ++byName;
        }
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settleR4(100);
        check(QStringLiteral("N-1b (#89) graded files named \"<scan>_Pnn_EDIT-graded\" (no version) are "
                             "matched by their name in the relink dialog, none to choose"),
              edits.size() >= 3 && rows.size() == edits.size() && unique == rows.size() &&
                  byName == rows.size() && !badges.contains(tr("choose")),
              QStringLiteral("files %1, rows %2 (unique %3, named by file name %4), badges: %5")
                  .arg(edits.size())
                  .arg(rows.size())
                  .arg(unique)
                  .arg(byName)
                  .arg(badges.join(QStringLiteral(" | "))));
    }

    for (const char* k : {"workspace", "showFilmstrip"})
        app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    app_->discardCurrentRecovery();
    app_->newProject();
    settleR4(150);
}

} // namespace fkapp
