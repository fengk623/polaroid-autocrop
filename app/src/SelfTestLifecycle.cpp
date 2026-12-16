// Self-test section for the project / library lifecycle and the final output (audit-logic 2026-12-15, U039c):
// recovery snapshots of copies (H3), the final output's depth consent (M1, H5), files opened by the system
// (M5, L4), per-project state and settings (M7, M10), file system work off the UI thread (M11) and the low
// items fixed with them.
#include "AppController.hpp"
#include "Jobs.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include "fk/library.hpp"
#include "fk/project.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>

#include <cmath>

namespace fkapp {

namespace {

QStringList filesIn(const QString& dir, const QString& pattern) {
    QStringList out;
    for (const QFileInfo& fi : QDir(dir).entryInfoList({pattern}, QDir::Files, QDir::Name))
        out << fi.absoluteFilePath();
    return out;
}

/// Where the app keeps recovery snapshots and templates (as AppController).
QString settingsBase() {
    const QByteArray dir = qgetenv("FK_SETTINGS_DIR");
    return dir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                         : QString::fromLocal8Bit(dir);
}

QString recoveryFolder() {
    return QDir(settingsBase()).filePath(QStringLiteral("recovery"));
}

/// Snapshot files by the document they name (projectPath; a library's folder).
QMap<QString, QStringList> snapshotsByDocument() {
    QMap<QString, QStringList> out;
    for (const QString& f : filesIn(recoveryFolder(), QStringLiteral("*.fkrecovery"))) {
        QFile file(f);
        if (!file.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        const QString lib = o.value(QStringLiteral("libraryFolder")).toString();
        const QString doc = lib.isEmpty() ? o.value(QStringLiteral("projectPath")).toString() : lib;
        out[QFileInfo(doc).absoluteFilePath()] << f;
    }
    return out;
}

} // namespace

void SelfTest::runLifecycle() {
    const QString d = QDir(dir_).filePath(QStringLiteral("lifecycle"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    QObject* dialog = window_ ? window_->findChild<QObject*>(QStringLiteral("replaceConfirm")) : nullptr;
    auto dialogOpen = [&] { return dialog && dialog->property("visible").toBool(); };
    auto answer = [&](const QString& choice) {
        QMetaObject::invokeMethod(window_, "finishReplace", Q_ARG(QVariant, choice));
        QCoreApplication::processEvents();
        app_->waitIdle(300000);
    };
    auto settle = [] {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 200) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
    };
    auto setting = [&](const char* k) { return app_->settings().value(QLatin1String(k)); };
    // the user's settings this section changes, put back at the end
    const QStringList touched = {"exportFolder", "exportFormat",  "finalMode",
                                 "finalFormat",  "expectedCount", "workspace"};
    QVariantMap userSettings;
    for (const QString& k : touched)
        userSettings[k] = app_->settings().value(k);
    const QString exportDir = QDir(d).filePath(QStringLiteral("export"));
    app_->setSetting(QStringLiteral("exportFolder"), exportDir);
    app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
    app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
    app_->setSetting(QStringLiteral("finalFormat"), QStringLiteral("tif"));
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    auto makeDirty = [&] {
        app_->setSetting(QStringLiteral("expectedCount"), setting("expectedCount").toInt() % 11 + 1);
    };
    const QString A = QDir(d).filePath(QStringLiteral("A.fkproj"));
    const QString B = QDir(d).filePath(QStringLiteral("B.fkproj"));
    const QString C = QDir(d).filePath(QStringLiteral("C.fkproj"));

    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    bool saved = app_->counts().value("prints").toInt() > 0 && app_->saveProjectAs(A);

    // ---- H3: a Save As copy has its own recovery snapshot ----
    {
        saved = saved && app_->saveProjectAs(B); // B: same project id as A
        makeDirty();
        app_->writeRecovery();
        app_->newProject(); // what a crash leaves: B's snapshot
        app_->openProject(A);
        app_->waitIdle(300000);
        makeDirty();
        app_->writeRecovery(); // A's unsaved work
        const auto both = snapshotsByDocument();
        const bool separate =
            both.contains(QFileInfo(A).absoluteFilePath()) &&
            both.contains(QFileInfo(B).absoluteFilePath()) &&
            both.value(QFileInfo(A).absoluteFilePath()) != both.value(QFileInfo(B).absoluteFilePath());
        app_->saveProject(); // saving A drops A's snapshot only
        const auto after = snapshotsByDocument();
        check(QStringLiteral("audit H3 a Save As copy keeps its own recovery snapshot when the original is "
                             "edited and saved"),
              saved && separate && after.contains(QFileInfo(B).absoluteFilePath()) &&
                  !after.contains(QFileInfo(A).absoluteFilePath()),
              QStringLiteral("saved %1, separate %2, B kept %3, A dropped %4")
                  .arg(saved)
                  .arg(separate)
                  .arg(after.contains(QFileInfo(B).absoluteFilePath()))
                  .arg(!after.contains(QFileInfo(A).absoluteFilePath())));
        for (const QString& f : after.value(QFileInfo(B).absoluteFilePath()))
            app_->discardSnapshot(f);
    }

    // ---- M7: reopening a project starts with an empty history ----
    {
        app_->openProject(A);
        app_->waitIdle(300000);
        const QString scanId = app_->project().scans.empty()
                                   ? QString()
                                   : QString::fromStdString(app_->project().scans.front().scanId);
        app_->rotateScan(scanId, 1);
        app_->rotateScan(scanId, 1);
        const bool couldUndo = app_->canUndo();
        app_->openProject(A); // "Don't save": the saved rotation is back
        app_->waitIdle(300000);
        const int rotation = app_->project().scans.empty() ? -1 : app_->project().scans.front().rotation;
        const bool undoOffered = app_->canUndo();
        app_->undo();
        const int afterUndo = app_->project().scans.empty() ? -1 : app_->project().scans.front().rotation;
        check(QStringLiteral(
                  "audit M7 reopening a project starts with an empty history: Undo does not turn its "
                  "scan"),
              couldUndo && !undoOffered && afterUndo == rotation && !app_->dirty(),
              QStringLiteral("could undo %1, offered after reopening %2, rotation %3 → %4, unsaved %5")
                  .arg(couldUndo)
                  .arg(undoOffered)
                  .arg(rotation)
                  .arg(afterUndo)
                  .arg(app_->dirty()));
    }

    // ---- M10: one project's output settings do not carry over ----
    {
        const QString aExports = QDir(d).filePath(QStringLiteral("A exports"));
        app_->openProject(A);
        app_->waitIdle(300000);
        app_->setSetting(QStringLiteral("exportFolder"), aExports);
        app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("png"));
        app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("synthetic"));
        const bool aSaved = app_->saveProject();
        // the user's own choices again (A keeps its values in its file)
        app_->setSetting(QStringLiteral("exportFolder"), exportDir);
        app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
        app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
        app_->newProject();
        app_->importScans({scan_});
        app_->waitIdle(300000);
        const bool cSaved = app_->saveProjectAs(C); // a project with no export folder of its own
        auto isDefault = [&] {
            return QFileInfo(setting("exportFolder").toString()) == QFileInfo(exportDir) &&
                   setting("exportFormat").toString() == QLatin1String("tif") &&
                   setting("finalMode").toString() == QLatin1String("real");
        };
        auto state = [&] {
            return setting("exportFolder").toString() + QLatin1Char('/') +
                   setting("exportFormat").toString() + QLatin1Char('/') + setting("finalMode").toString();
        };
        app_->openProject(A);
        app_->waitIdle(300000);
        const bool aHas = QFileInfo(setting("exportFolder").toString()) == QFileInfo(aExports) &&
                          setting("exportFormat").toString() == QLatin1String("png") &&
                          setting("finalMode").toString() == QLatin1String("synthetic");
        const QString aState = state();
        app_->openProject(C);
        app_->waitIdle(300000);
        const bool cDefault = isDefault();
        const QString cState = state();
        app_->openProject(A);
        app_->waitIdle(300000);
        app_->newProject();
        const bool newDefault = isDefault();
        check(QStringLiteral(
                  "audit M10 a project without an export folder (and a new project) does not use the "
                  "previous project's folder or output settings"),
              aSaved && cSaved && aHas && cDefault && newDefault,
              QStringLiteral("A %1 · C %2 · new %3").arg(aState, cState, state()));
        // A back to the user's settings, for the sections below
        app_->openProject(A);
        app_->waitIdle(300000);
        app_->setSetting(QStringLiteral("exportFolder"), exportDir);
        app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
        app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
        app_->saveProject();
    }

    // ---- M5 / L4: a document the system asks to open (Finder's QFileOpenEvent) ----
    {
        app_->openProject(C);
        app_->waitIdle(300000);
        makeDirty();
        QFileOpenEvent ask(A);
        QCoreApplication::sendEvent(qApp, &ask);
        QCoreApplication::processEvents();
        const bool asked = dialogOpen();
        answer(QStringLiteral("cancel"));
        const bool kept = QFileInfo(app_->projectPath()) == QFileInfo(C) && app_->dirty();
        app_->newProject();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        QFileOpenEvent open(A);
        QCoreApplication::sendEvent(qApp, &open);
        QCoreApplication::processEvents();
        app_->waitIdle(300000);
        const bool opened = QFileInfo(app_->projectPath()) == QFileInfo(A);
        const QString workspace = setting("workspace").toString();
        check(
            QStringLiteral("audit M5 a QFileOpenEvent opens the project (asking about unsaved changes first) "
                           "in Edit Photos"),
            asked && kept && opened && workspace == QLatin1String("edit"),
            QStringLiteral("asked %1, cancel kept %2, opened %3, workspace %4")
                .arg(asked)
                .arg(kept)
                .arg(opened)
                .arg(workspace));
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    }

    // ---- M1 / H5: an 8-bit final of 16-bit material needs its own consent, then is written ----
    app_->openProject(A);
    app_->waitIdle(300000);
    if (app_->project().scans.empty() || app_->project().scans.front().info.bitsPerSample != 16) {
        skip(QStringLiteral(
                 "audit M1 a JPEG final of 16-bit material asks for its own consent, then is written"),
             QStringLiteral("needs a 16-bit scan"));
        skip(QStringLiteral("audit H5 a synthetic-frame JPEG of a 16-bit graded file is not reduced without "
                            "consent"),
             QStringLiteral("needs a 16-bit scan"));
    } else {
        const QString id = app_->project().scans.front().items.empty()
                               ? QString()
                               : QString::fromStdString(app_->project().scans.front().items.front().itemId);
        app_->exportImageAreas({id});
        app_->waitIdle(300000);
        const QStringList edits = filesIn(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        if (!edits.isEmpty()) app_->relinkFiles({edits.last()});
        app_->waitIdle(300000);
        disconnect(c);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        app_->applyRelink(rows);
        const bool relinked = app_->counts().value("relinked").toInt() > 0;
        auto finals = [&](const QString& kind) {
            return filesIn(exportDir, QStringLiteral("*_%1_v*.jpg").arg(kind)).size();
        };
        app_->setSetting(QStringLiteral("finalFormat"), QStringLiteral("jpg"));
        QStringList errors; // what the user is told when an output is not written
        auto ec =
            connect(app_, &AppController::notification, this, [&](const QString& text, const QString& kind) {
                if (kind == QLatin1String("error")) errors << text;
            });
        for (const QString mode : {QStringLiteral("real"), QStringLiteral("synthetic")}) {
            const QString kind =
                mode == QLatin1String("real") ? QStringLiteral("FINAL") : QStringLiteral("FRAMED");
            app_->setSetting(QStringLiteral("finalMode"), mode);
            const QStringList actions = app_->prepareFinal({id}).value("actions").toStringList();
            const int before = finals(kind);
            errors.clear();
            // the relink's lower-depth consent given, the output's not: nothing is reduced
            app_->exportFinal({id}, {{QStringLiteral("accept_lower_depth"), true}});
            app_->waitIdle(300000);
            const int unconsented = finals(kind) - before;
            app_->exportFinal({id}, {{QStringLiteral("reduce_output_depth"), true}});
            app_->waitIdle(300000);
            const int consented = finals(kind) - before - unconsented;
            check(
                mode == QLatin1String("real")
                    ? QStringLiteral(
                          "audit M1 a JPEG final of 16-bit material asks for its own consent, then is "
                          "written")
                    : QStringLiteral("audit H5 a synthetic-frame JPEG of a 16-bit graded file is not reduced "
                                     "without consent"),
                relinked && actions.contains(QStringLiteral("reduce_output_depth")) && unconsented == 0 &&
                    consented == 1,
                QStringLiteral("relinked %1, actions %2, without consent %3, with consent %4 · %5")
                    .arg(relinked)
                    .arg(actions.join(QLatin1Char(',')))
                    .arg(unconsented)
                    .arg(consented)
                    .arg(errors.join(QStringLiteral(" | ")).left(300)));
        }
        disconnect(ec);
        app_->setSetting(QStringLiteral("finalFormat"), QStringLiteral("tif"));
        app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
        app_->saveProject();
    }

    // ---- M11: the library cards read each library once per refresh; relocation runs as a job ----
    {
        app_->newLibrary(d, QStringLiteral("Cards one"));
        app_->waitIdle(300000);
        app_->newLibrary(d, QStringLiteral("Cards two"));
        app_->waitIdle(300000);
        app_->newProject();
        settle();
        const int libraries = setting("recentLibraries").toStringList().size();
        const int r0 = app_->libraryCardDiskReads();
        Q_EMIT app_->librariesChanged(); // every binding of the home page and the library rail evaluates
        const int cards = app_->libraryCards().size();
        app_->libraryCards();
        const int reads = app_->libraryCardDiskReads() - r0;
        check(QStringLiteral("audit M11 one refresh of the library cards reads each library's files once"),
              libraries >= 2 && cards == libraries && reads == libraries,
              QStringLiteral("%1 libraries, %2 cards, %3 reads").arg(libraries).arg(cards).arg(reads));
        for (const QString& name : {QStringLiteral("Cards one"), QStringLiteral("Cards two")})
            app_->forgetLibrary(QDir(d).filePath(name + QStringLiteral(".fklibrary")));

        app_->openProject(A);
        app_->waitIdle(300000);
        app_->relocateMissing(QUrl::fromLocalFile(d));
        const bool inJob = app_->busy();
        app_->waitIdle(300000);
        check(QStringLiteral("audit M11 looking for missing scans runs as a background job"), inJob);
    }

    // ---- L3: finished jobs are freed ----
    {
        app_->waitIdle(300000);
        settle();
        const int before = JobRunner::liveJobCount();
        for (int i = 0; i < 20; ++i)
            app_->jobRunner()->start(Lane::io, QString(), [](JobContext&) {});
        app_->waitIdle(300000);
        settle();
        const int after = JobRunner::liveJobCount();
        check(QStringLiteral("audit L3 finished jobs are freed (20 jobs leave no Job object behind)"),
              after <= before, QStringLiteral("alive before %1, after %2").arg(before).arg(after));
    }

    // ---- L2: turning a print upright turns its thumbnail ----
    {
        app_->openProject(A);
        app_->waitIdle(300000);
        const auto& items = app_->project().scans.front().items;
        const QString id = items.empty() ? QString() : QString::fromStdString(items.front().itemId);
        app_->selectItem(id);
        const QSize t0 = app_->thumbnail(QStringLiteral("item/") + id).size();
        app_->rotateUpright(id, 1);
        const QSize t1 = app_->thumbnail(QStringLiteral("item/") + id).size();
        app_->undo();
        app_->rotateUpright(id, 4); // a full turn: no change, no undo step
        const bool fullTurnStep = app_->canUndo();
        const double r0 = t0.height() > 0 ? double(t0.width()) / t0.height() : 0;
        const double r1 = t1.height() > 0 ? double(t1.width()) / t1.height() : 0;
        check(QStringLiteral(
                  "audit L2 a quarter turn upright turns the print's thumbnail; a full turn is no step"),
              !t0.isEmpty() && std::abs(r0 * r1 - 1.0) < 0.1 && std::abs(r0 - 1.0) > 0.05 && !fullTurnStep,
              QStringLiteral("%1×%2 → %3×%4, full turn step %5")
                  .arg(t0.width())
                  .arg(t0.height())
                  .arg(t1.width())
                  .arg(t1.height())
                  .arg(fullTurnStep));
        app_->openProject(A); // unsaved turns dropped
        app_->waitIdle(300000);
    }

    // ---- L5: a library history entry opens read-only ----
    {
        app_->newLibrary(d, QStringLiteral("History"));
        app_->waitIdle(300000);
        const QString lib = QDir(d).filePath(QStringLiteral("History.fklibrary"));
        QDir().mkpath(QDir(lib).filePath(QStringLiteral("backups")));
        const QString entry = QDir(lib).filePath(QStringLiteral("backups/catalog-20260101-000000.fkproj"));
        const bool copied = QFile::copy(A, entry);
        app_->newProject();
        const bool opened = app_->openProject(entry);
        app_->waitIdle(300000);
        check(QStringLiteral("audit L5 a library's history entry opens read-only"),
              copied && opened && app_->readOnly() && !app_->isLibrary(),
              QStringLiteral("copied %1, opened %2, read-only %3")
                  .arg(copied)
                  .arg(opened)
                  .arg(app_->readOnly()));
        app_->newProject();
        app_->forgetLibrary(lib);
    }

    // ---- L7: a backup written by a newer schema is restored read-only ----
    {
        const QString D = QDir(d).filePath(QStringLiteral("D.fkproj"));
        app_->openProject(A);
        app_->waitIdle(300000);
        app_->saveProjectAs(D);
        app_->saveProject(); // D.fkproj.bak
        QJsonObject o;
        {
            QFile f(D + QStringLiteral(".bak"));
            if (f.open(QIODevice::ReadOnly)) o = QJsonDocument::fromJson(f.readAll()).object();
        }
        o[QStringLiteral("schema")] = QStringLiteral("fk.project/9");
        {
            QFile f(D + QStringLiteral(".bak"));
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(o).toJson());
            QFile g(D);
            if (g.open(QIODevice::WriteOnly | QIODevice::Truncate)) g.write("{ damaged");
        }
        app_->newProject();
        const bool restored = app_->restoreBackup(D);
        app_->waitIdle(300000);
        check(QStringLiteral("audit L7 restoring a backup of a newer schema opens it read-only"),
              restored && app_->readOnly() && !app_->saveProject(),
              QStringLiteral("restored %1, read-only %2").arg(restored).arg(app_->readOnly()));
        app_->newProject();
    }

    // ---- L9: a failed open after "Don't save" keeps the unsaved work's snapshot ----
    {
        app_->openProject(A);
        app_->waitIdle(300000);
        makeDirty();
        app_->writeRecovery();
        const QString snap = app_->currentRecoveryFile();
        const QString damaged = QDir(d).filePath(QStringLiteral("damaged.fkproj"));
        {
            QFile f(damaged);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write("{ damaged");
        }
        QMetaObject::invokeMethod(window_, "replaceProject", Q_ARG(QVariant, QStringLiteral("openUrl")),
                                  Q_ARG(QVariant, QUrl::fromLocalFile(damaged).toString()));
        QCoreApplication::processEvents();
        const bool asked = dialogOpen();
        answer(QStringLiteral("dontsave"));
        QMetaObject::invokeMethod(window_, "closeDialogs");
        check(
            QStringLiteral("audit L9 a failed open after \"Don't save\" keeps the project and its snapshot"),
            asked && QFileInfo(app_->projectPath()) == QFileInfo(A) && app_->dirty() &&
                QFileInfo::exists(snap),
            QStringLiteral("asked %1, path %2, unsaved %3, snapshot %4")
                .arg(asked)
                .arg(app_->projectPath())
                .arg(app_->dirty())
                .arg(QFileInfo::exists(snap)));
        app_->discardCurrentRecovery();
        app_->newProject();
    }

    // ---- L11: template names are file names inside the templates folder ----
    {
        app_->openProject(A);
        app_->waitIdle(300000);
        // "../x" from the templates folder is the settings folder itself
        const QString name = QStringLiteral("../escape-L11");
        const QStringList before = app_->templates();
        const bool savedT = app_->saveTemplate(name);
        const QStringList made = app_->templates();
        const bool inside = made.size() == before.size() + 1;
        const bool escaped = !filesIn(settingsBase(), QStringLiteral("escape-L11*")).isEmpty();
        app_->deleteTemplate(name);
        check(
            QStringLiteral("audit L11 a template name with separators is saved inside the templates folder"),
            savedT && inside && !escaped && app_->templates().size() == before.size(),
            QStringLiteral("saved %1, listed %2, escaped %3").arg(savedT).arg(inside).arg(escaped));
        app_->newProject();
    }

    // the snapshots this section left (unsaved work of its projects)
    const auto left = snapshotsByDocument();
    for (auto it = left.cbegin(); it != left.cend(); ++it)
        if (it.key().startsWith(QFileInfo(d).absoluteFilePath()))
            for (const QString& f : it.value())
                app_->discardSnapshot(f);
    for (auto it = userSettings.cbegin(); it != userSettings.cend(); ++it)
        app_->setSetting(it.key(), it.value());
}

} // namespace fkapp
