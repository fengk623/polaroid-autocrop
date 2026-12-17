// Self-test checks for the Windows re-test, round 2 (build 224749f, U062): N-1 (#89) relink rows show their
// print, N-2 (#90) the mask combo shows the print's mask, and the remarks on #69 (inner size = exported
// size), #70 (an automatic acceptance is named), #76 (the edited state follows the values) and #82 (the final
// export names skipped prints with their scan). They run on every OS.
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

#include <cmath>
#include <functional>

#include "fk/geometry.hpp"

namespace fkapp {

namespace {

void settleMs(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

QList<QQuickItem*> itemsNamed(QQuickItem* root, const QString& name) {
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

void SelfTest::runWinRound2() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QString base = QDir(dir_).filePath(QStringLiteral("winround2"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    window_->resize(1440, 900);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->setSetting(QStringLiteral("showRightRail"), true);
    app_->setSetting(QStringLiteral("geometryMode"), QStringLiteral("straighten"));
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    settleMs(400);
    QStringList ids;
    for (const auto& s : app_->project().scans)
        for (const auto& it : s.items)
            ids << toQ(it.itemId);
    if (ids.size() < 2) {
        skip(QStringLiteral("U062 Windows round 2 checks"),
             QStringLiteral("the scan has fewer than two prints"));
        return;
    }
    expandSections(true);
    settleMs(150);
    auto textOf = [&](const QString& name) {
        QQuickItem* i = findItem(name);
        return i ? i->property("text").toString() : QStringLiteral("(no %1)").arg(name);
    };

    // ---- N-2 (#90): Relink ▸ Mask ▸ Edge shows each print's own mask, when the print changes too ----------
    {
        app_->setSetting(QStringLiteral("rightTab"), 2);
        settleMs(200);
        // the first print keeps the default for new prints (natural blend); the second gets another mode
        app_->setItemMaskMode(ids[1], QStringLiteral("preserve_edge"));
        settleMs(100);
        QQuickItem* combo = findItem(QStringLiteral("maskModeCombo"));
        QStringList seen, want;
        for (const QString& id : {ids[0], ids[1], ids[0]}) {
            app_->selectItem(id);
            settleMs(250);
            const fk::ItemRecord* it = app_->item(toStd(id));
            want << (it ? QString::fromLatin1(fk::maskModeName(it->composite.mask.mode))
                        : QStringLiteral("?"));
            seen << (combo ? combo->property("currentValue").toString() : QStringLiteral("(no combo)"));
        }
        check(
            QStringLiteral("N-2 (#90) the mask Edge combo shows the selected print's saved mask (new print: "
                           "natural blend), also after switching prints"),
            combo && seen == want && want.value(0) == QLatin1String("feather"),
            QStringLiteral("saved %1, shown %2")
                .arg(want.join(QStringLiteral(", ")), seen.join(QStringLiteral(", "))));
    }

    // ---- export the image areas (the relink and size checks use them)
    // ---------------------------------------
    app_->setSetting(QStringLiteral("rightTab"), 0);
    app_->setExportFolder(QUrl::fromLocalFile(base));
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    settleMs(200);
    const QStringList edits =
        QDir(base).entryList({QStringLiteral("*_EDIT_v001.tif")}, QDir::Files, QDir::Name);

    // ---- #69 remark: the inner size in Edit is the exported size (a tilted print: not its bounding box)
    // -----
    {
        QStringList rows;
        bool allSame = true;
        int tiltedDiffer = 0;
        for (const QString& id : ids) {
            app_->selectItem(id);
            settleMs(200);
            const QVariantMap plan = app_->prepareExport({id}).value("plan").toMap();
            const QString want = QStringLiteral("%1 × %2 px")
                                     .arg(plan.value("width").toLongLong())
                                     .arg(plan.value("height").toLongLong());
            const QString shown = textOf(QStringLiteral("innerSizeText"));
            const fk::ItemRecord* it = app_->item(toStd(id));
            const fk::RectI bb = it ? fk::boundingRect(it->inner) : fk::RectI{};
            const QString box = QStringLiteral("%1 × %2 px").arg(bb.w).arg(bb.h);
            if (box != want) ++tiltedDiffer;
            allSame = allSame && shown == want;
            rows << QStringLiteral("shown %1, exported %2, bounding box %3").arg(shown, want, box);
        }
        if (tiltedDiffer == 0)
            skip(QStringLiteral("#69 the inner size shown in Edit is the size the image area is exported at"),
                 QStringLiteral("no print of this scan has a bounding box that differs from its export"));
        else
            check(QStringLiteral("#69 the inner size shown in Edit is the size the image area is exported at "
                                 "(tilted prints too)"),
                  allSame, rows.join(QStringLiteral("; ")));
    }

    // ---- #70 remark: an unreviewed high-confidence print reads "Accepted automatically" in the panel, the
    // filmstrip tooltip and the library status; a person's review reads "Reviewed"
    // ---------------------------
    {
        fk::Project& p = app_->project();
        fk::ItemRecord* rec = nullptr;
        for (auto& s : p.scans)
            for (auto& it : s.items)
                if (toQ(it.itemId) == ids[0]) rec = &it;
        const double was = rec ? rec->confidence : 0;
        if (rec) rec->confidence = 0.97;
        app_->setReviewed(ids[0], true); // refreshes the panel
        app_->setReviewed(ids[0], false);
        app_->selectItem(ids[1]);
        settleMs(100);
        app_->selectItem(ids[0]);
        settleMs(250);
        const QString autoText = textOf(QStringLiteral("confidenceText"));
        const QString loupe = app_->libraryLoupe(ids[0]).value("status").toString();
        QObject* commands = window_->property("commands").value<QObject*>();
        QVariant tip;
        const QVariantMap cell{{"confidence", "high"}, {"reviewed", false}, {"exported", true}};
        if (commands)
            QMetaObject::invokeMethod(commands, "statusText", Q_RETURN_ARG(QVariant, tip),
                                      Q_ARG(QVariant, QVariant(cell)));
        app_->setReviewed(ids[0], true);
        settleMs(250);
        const QString reviewedText = textOf(QStringLiteral("confidenceText"));
        app_->setReviewed(ids[0], false);
        if (rec) rec->confidence = was;
        const QString accepted = tr("Accepted automatically");
        const bool exported = !edits.isEmpty();
        check(
            QStringLiteral("#70 an unreviewed high-confidence print reads \"Accepted automatically\" in the "
                           "Edit panel, the filmstrip tooltip and the library status (also once exported); "
                           "a reviewed one reads \"Reviewed\""),
            autoText.contains(accepted) && tip.toString().contains(tr("accepted automatically")) &&
                exported && loupe.contains(accepted) && loupe.contains(tr("Exported")) &&
                reviewedText.contains(tr("Reviewed")) && !reviewedText.contains(accepted),
            QStringLiteral("panel \"%1\"; tooltip \"%2\"; library \"%3\"; reviewed: panel \"%4\"")
                .arg(autoText, tip.toString(), loupe, reviewedText));
    }

    // ---- #76 remark: a corner put back where it was detected leaves the print not edited (frame not dashed)
    {
        const QString id = ids[0];
        app_->resetToDetected(id);
        app_->selectItem(id);
        settleMs(150);
        const fk::ItemRecord* it = app_->item(toStd(id));
        const fk::Vec2 d0 = it ? it->outer.quad.p[0] : fk::Vec2{};
        const QString before = it ? QString::fromLatin1(fk::boundarySourceName(it->outerSource)) : QString();
        app_->setOuterNumeric(id, 0, d0.x + 5, d0.y + 3);
        settleMs(150);
        it = app_->item(toStd(id));
        const QString moved = it ? QString::fromLatin1(fk::boundarySourceName(it->outerSource)) : QString();
        // the double-click reset of the corner row and the corner typed back by hand end the same way
        app_->resetOuterCorner(id, 0);
        settleMs(150);
        it = app_->item(toStd(id));
        const QString reset = it ? QString::fromLatin1(fk::boundarySourceName(it->outerSource)) : QString();
        app_->setOuterNumeric(id, 0, d0.x + 5, d0.y + 3);
        app_->setOuterNumeric(id, 0, d0.x, d0.y);
        settleMs(150);
        it = app_->item(toStd(id));
        const QString typedBack =
            it ? QString::fromLatin1(fk::boundarySourceName(it->outerSource)) : QString();
        app_->undo(); // the typed-back step undoes to "edited" again
        it = app_->item(toStd(id));
        const QString undone = it ? QString::fromLatin1(fk::boundarySourceName(it->outerSource)) : QString();
        app_->resetToDetected(id);
        check(
            QStringLiteral("#76 a corner reset to (or typed back to) its detected position leaves the Outer "
                           "boundary not edited, as the section reset does; undo makes it edited again"),
            !before.isEmpty() && before != QLatin1String("manual") && moved == QLatin1String("manual") &&
                reset == before && typedBack == before && undone == QLatin1String("manual"),
            QStringLiteral("detected %1 → moved %2 → corner reset %3; typed back %4 → undo %5")
                .arg(before, moved, reset, typedBack, undone));
    }

    // ---- #82 leftover of M-3: the final export names each skipped print with its scan
    // -------------------------
    {
        QObject* dlg = window_->findChild<QObject*>(QStringLiteral("finalDialog"));
        const QString scanName = QFileInfo(scan_).fileName();
        QString text = QStringLiteral("(no final dialog)");
        if (dlg) {
            QMetaObject::invokeMethod(dlg, "openFor", Q_ARG(QVariant, QVariant(ids)));
            settleMs(250);
            QQuickItem* content = dlg->property("contentItem").value<QQuickItem*>();
            const auto t = itemsNamed(content, QStringLiteral("finalSkipped"));
            text = t.isEmpty() ? QStringLiteral("(no skipped line)") : t.first()->property("text").toString();
            QMetaObject::invokeMethod(window_, "closeDialogs");
            settleMs(100);
        }
        const fk::ItemRecord* it = app_->item(toStd(ids[0]));
        const QString label = it ? toQ(it->label) : QString();
        check(QStringLiteral("#82 the final export lists skipped prints as \"P01 · scan name\""),
              !label.isEmpty() && text.contains(label + QStringLiteral(" · ") + scanName), text);
    }

    // ---- N-1 (#89): the relink dialog shows each file's print; a print chosen by hand changes the badge;
    // "<exported name>-graded" names its print
    // -----------------------------------------------------------------
    {
        const QString gdir = QDir(base).filePath(QStringLiteral("graded"));
        QDir().mkpath(gdir);
        QVariantList files;
        for (const QString& e : edits) {
            const QString to =
                QDir(gdir).filePath(QFileInfo(e).completeBaseName() + QStringLiteral("-graded.tif"));
            QFile::copy(QDir(base).filePath(e), to);
            files << to;
        }
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        app_->relinkFiles(files);
        app_->waitIdle(300000);
        settleMs(300);
        disconnect(c);
        QObject* dlg = window_->findChild<QObject*>(QStringLiteral("relinkDialog"));
        QQuickItem* content = dlg ? dlg->property("contentItem").value<QQuickItem*>() : nullptr;
        const auto combos = itemsNamed(content, QStringLiteral("relinkChoice"));
        const auto badges = itemsNamed(content, QStringLiteral("relinkDecision"));
        int byName = 0, unique = 0;
        for (const QVariant& r : rows) {
            const QVariantMap m = r.toMap();
            if (m.value("decision").toString() == QLatin1String("unique")) ++unique;
            for (const QVariant& o : m.value("options").toList())
                for (const QVariant& e : o.toMap().value("evidence").toList())
                    if (e.toMap().value("kind").toString() == QLatin1String("file_name") &&
                        e.toMap().value("supports").toBool())
                        ++byName;
        }
        QStringList shown;
        for (QQuickItem* cb : combos)
            shown << cb->property("displayText").toString();
        const QString choose = tr("Choose the print…");
        const bool noneChoose = !shown.isEmpty() && !shown.contains(choose);
        // a manual choice: the first row's other option, else the first option again, picked in the popup
        QString afterPick = QStringLiteral("(no row)"), badgeAfter = QStringLiteral("(no badge)");
        QString badgeBefore;
        if (dlg && !rows.isEmpty() && !combos.isEmpty() && !badges.isEmpty()) {
            QVariantMap r0 = rows.first().toMap();
            r0["decision"] = QStringLiteral("ambiguous"); // as a file whose evidence did not decide
            r0["choice"] = -1;
            QMetaObject::invokeMethod(dlg, "updateRow", Q_ARG(QVariant, QVariant(r0)));
            settleMs(200);
            const auto cbs = itemsNamed(content, QStringLiteral("relinkChoice"));
            const auto bds = itemsNamed(content, QStringLiteral("relinkDecision"));
            QQuickItem* cb = cbs.value(0);
            badgeBefore = bds.value(0) ? bds.value(0)->property("text").toString() : QString();
            int index = -1;
            if (cb)
                QMetaObject::invokeMethod(cb, "indexOfValue", Q_RETURN_ARG(int, index), Q_ARG(QVariant, 0));
            if (cb && index > 0) {
                cb->setProperty("currentIndex",
                                index); // what a pick in the popup does: the index, then activated()
                QMetaObject::invokeMethod(cb, "activated", Q_ARG(int, index));
            }
            settleMs(200);
            const auto cbs2 = itemsNamed(content, QStringLiteral("relinkChoice"));
            const auto bds2 = itemsNamed(content, QStringLiteral("relinkDecision"));
            afterPick = cbs2.value(0) ? cbs2.value(0)->property("displayText").toString() : afterPick;
            badgeAfter = bds2.value(0) ? bds2.value(0)->property("text").toString() : badgeAfter;
        }
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settleMs(100);
        check(
            QStringLiteral("N-1 (#89) relinking several files: every row's print dropdown shows the matched "
                           "print, and \"<exported name>-graded\" files are named by their file name"),
            edits.size() >= 2 && rows.size() == edits.size() && combos.size() == rows.size() && noneChoose &&
                byName >= rows.size() && unique == rows.size(),
            QStringLiteral("files %1, rows %2 (unique %3, named by file name %4), dropdowns %5: %6")
                .arg(edits.size())
                .arg(rows.size())
                .arg(unique)
                .arg(byName)
                .arg(combos.size())
                .arg(shown.join(QStringLiteral(" | "))));
        check(QStringLiteral("N-1 (#89) a print chosen by hand shows in the dropdown and the badge no longer "
                             "says \"choose\""),
              !afterPick.isEmpty() && afterPick != choose && badgeBefore == tr("choose") &&
                  badgeAfter != tr("choose") && badgeAfter == tr("chosen by you"),
              QStringLiteral("before: badge \"%1\"; after the pick: dropdown \"%2\", badge \"%3\"")
                  .arg(badgeBefore, afterPick, badgeAfter));
    }

    for (const char* k : {"workspace", "rightTab", "showRightRail", "geometryMode"})
        app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    app_->newProject();
    settleMs(150);
}

} // namespace fkapp
