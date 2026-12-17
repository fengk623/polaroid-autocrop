// Self-test checks for the Windows re-test, round 3 (build ba50136, U063): #76 a corner typed back as the
// field shows it (one decimal) is the detected corner again, and #70 the review state reads the same in Edit,
// the filmstrip and the library (info panel, cell tip) before and after export, and a print whose outline was
// edited by hand but not reviewed reads "Edited · not reviewed", never "Accepted automatically". Every OS.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>

#include <cmath>
#include <functional>

#include "fk/geometry.hpp"

namespace fkapp {

namespace {

void settleR3(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

QQuickItem* firstNamed(QQuickItem* root, const QString& name) {
    QQuickItem* out = nullptr;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* i) {
        if (!i || out) return;
        if (i->objectName() == name) {
            out = i;
            return;
        }
        for (QQuickItem* c : i->childItems())
            walk(c);
    };
    walk(root);
    return out;
}

/// the value a corner field shows: one decimal, as Number.toFixed(1)
double shown1(double v) {
    return QString::number(v, 'f', 1).toDouble();
}

} // namespace

void SelfTest::runWinRound3() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QString base = QDir(dir_).filePath(QStringLiteral("winround3"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    QDir().mkpath(QDir(base).filePath(QStringLiteral("export")));
    window_->resize(1440, 900);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->setSetting(QStringLiteral("showRightRail"), true);
    app_->setSetting(QStringLiteral("rightTab"), 0);
    // a library (the grid, its cells and the info panel belong to one); Edit Photos works on it as well
    app_->newProject();
    app_->newLibrary(base, QStringLiteral("Round3"));
    app_->importScans({scan_});
    app_->waitIdle(300000);
    window_->setProperty("homeShown", false);
    settleR3(400);
    QStringList ids;
    for (const auto& s : app_->project().scans)
        for (const auto& it : s.items)
            ids << toQ(it.itemId);
    if (ids.size() < 2) {
        skip(QStringLiteral("U063 Windows round 3 checks"),
             QStringLiteral("the scan has fewer than two prints"));
        return;
    }
    expandSections(true);
    settleR3(150);
    auto source = [&](const QString& id) {
        const fk::ItemRecord* it = app_->item(toStd(id));
        return it ? QString::fromLatin1(fk::boundarySourceName(it->outerSource)) : QStringLiteral("?");
    };
    auto corner = [&](const QString& id, int i) {
        const fk::ItemRecord* it = app_->item(toStd(id));
        return it ? it->outer.quad.p[i] : fk::Vec2{};
    };
    auto rowModified = [&](int i) {
        QQuickItem* r = findItem(QStringLiteral("cornerRow%1").arg(i));
        return r ? r->property("modified").toBool() : true;
    };

    // ---- #76: the shown (one-decimal) value typed back is the detected corner; drag back and undo agree
    // ----
    {
        const QString id = ids[0];
        app_->resetToDetected(id);
        app_->selectItem(id);
        settleR3(200);
        const QString before = source(id);
        const fk::Vec2 d0 = corner(id, 0);
        const fk::Vec2 d1 = corner(id, 1);
        // the field: type the value it showed back after another value, as a person does (140.1 → 150 →
        // 140.1)
        QQuickItem* fx = findItem(QStringLiteral("cornerX0"));
        auto typeInto = [&](QQuickItem* f, const QString& text) {
            if (!f) return;
            QMetaObject::invokeMethod(f, "startEditing");
            f->setProperty("text", text);
            QMetaObject::invokeMethod(f, "editingFinished");
            settleR3(200);
        };
        const QString shownText = QString::number(d0.x, 'f', 1);
        typeInto(fx, QString::number(d0.x + 10, 'f', 1));
        const QString moved = source(id);
        typeInto(fx, shownText);
        const fk::Vec2 typed = corner(id, 0);
        const QString typedBack = source(id);
        const bool exact = typed.x == d0.x && typed.y == d0.y;
        const bool rowClean = !rowModified(0);
        app_->undo();
        settleR3(100);
        const QString undone = source(id);
        app_->redo();
        settleR3(100);
        const QString redone = source(id);
        // the same by the controller (the Y field), and a drag that ends within the shown precision
        app_->setOuterNumeric(id, 1, d1.x, d1.y + 7);
        app_->setOuterNumeric(id, 1, d1.x, shown1(d1.y));
        const QString yBack = source(id);
        const bool yExact = corner(id, 1).y == d1.y;
        fk::Shape drag;
        if (const fk::ItemRecord* it = app_->item(toStd(id))) drag = it->outer;
        drag.quad.p[2] = drag.quad.p[2] + fk::Vec2{12, -4};
        app_->setOuter(id, shapeToVariant(drag));
        drag.quad.p[2] = drag.quad.p[2] - fk::Vec2{12 - 0.03, -4 + 0.02};
        app_->setOuter(id, shapeToVariant(drag));
        const QString dragBack = source(id);
        // a value further away than the field can show stays an edit
        app_->setOuterNumeric(id, 0, d0.x + 0.3, d0.y);
        const QString stillEdited = source(id);
        app_->resetToDetected(id);
        settleR3(100);
        check(
            QStringLiteral("#76 typing back the value a corner field shows (one decimal) puts the detected "
                           "corner back exactly: not edited, row not marked; undo / redo, the Y field and a "
                           "drag back within 0.05 px agree; 0.3 px away stays edited"),
            fx && before != QLatin1String("manual") && moved == QLatin1String("manual") &&
                typedBack == before && exact && rowClean && undone == QLatin1String("manual") &&
                redone == before && yBack == before && yExact && dragBack == before &&
                stillEdited == QLatin1String("manual"),
            QStringLiteral("detected %1 (x %2, shown %3) → typed +10 %4 → typed shown %5 (x %6, exact %7, "
                           "row clean %8) → undo %9 → redo %10; Y typed back %11 (exact %12); drag back %13; "
                           "+0.3 px %14")
                .arg(before)
                .arg(d0.x, 0, 'g', 12)
                .arg(shownText, moved, typedBack)
                .arg(typed.x, 0, 'g', 12)
                .arg(exact)
                .arg(rowClean)
                .arg(undone, redone, yBack)
                .arg(yExact)
                .arg(dragBack, stillEdited));
    }

    // ---- #70: the review state, the same words in Edit, the filmstrip and the library, before and after
    // export; a hand-edited, unreviewed print reads "Edited · not reviewed"
    {
        fk::ItemRecord* rec = nullptr;
        for (auto& s : app_->project().scans)
            for (auto& it : s.items)
                if (toQ(it.itemId) == ids[0]) rec = &it;
        const double was = rec ? rec->confidence : 0;
        if (rec) rec->confidence = 0.97;
        const QString id = ids[0];
        const QString accepted = tr("Accepted automatically"), reviewed = tr("Reviewed"),
                      editedNot = tr("Edited · not reviewed");
        QObject* commands = window_->property("commands").value<QObject*>();
        auto stripTip = [&](const QString& itemId) {
            // the filmstrip cell's own model row, through the same function its tooltip uses
            QAbstractItemModel* m = qobject_cast<QAbstractItemModel*>(app_->itemsObj());
            QVariantMap cell;
            if (m) {
                const QHash<int, QByteArray> roles = m->roleNames();
                for (int r = 0; r < m->rowCount(); ++r) {
                    const QModelIndex ix = m->index(r, 0);
                    bool match = false;
                    for (auto k = roles.begin(); k != roles.end(); ++k)
                        if (k.value() == "itemId" && m->data(ix, k.key()).toString() == itemId) match = true;
                    if (!match) continue;
                    for (auto k = roles.begin(); k != roles.end(); ++k)
                        cell.insert(QString::fromLatin1(k.value()), m->data(ix, k.key()));
                    if (!cell.value("scanCell").toBool()) break;
                }
            }
            QVariant tip;
            if (commands)
                QMetaObject::invokeMethod(commands, "statusText", Q_RETURN_ARG(QVariant, tip),
                                          Q_ARG(QVariant, QVariant(cell)));
            return tip.toString();
        };
        auto libraryCellTip = [&](const QString& itemId) {
            app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
            window_->setProperty("homeShown", false);
            app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
            app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
            app_->librarySelect(itemId);
            settleR3(400);
            QString tip = QStringLiteral("(no cell)");
            findItemIf([&](QQuickItem* i) {
                if (i->objectName() != QLatin1String("libraryCell") ||
                    i->property("entryId").toString() != itemId)
                    return false;
                QObject* t = i->findChild<QObject*>(QStringLiteral("libraryCellTip"));
                tip = t ? t->property("text").toString() : QStringLiteral("(no tip)");
                return true;
            });
            QQuickItem* info = findItem(QStringLiteral("libraryInfo"));
            QQuickItem* row = info ? firstNamed(info, QStringLiteral("infoStatus")) : nullptr;
            const QString panel = row && row->isVisible() ? row->property("value").toString()
                                                          : QStringLiteral("(no status row)");
            app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
            app_->selectItem(itemId);
            settleR3(250);
            return QStringList{tip, panel};
        };
        auto editPanel = [&] {
            QQuickItem* t = findItem(QStringLiteral("confidenceText"));
            return t ? t->property("text").toString() : QStringLiteral("(no panel)");
        };
        app_->setReviewed(id, true);
        app_->setReviewed(id, false);
        app_->selectItem(ids[1]);
        app_->selectItem(id);
        settleR3(250);
        // (a) before export: accepted automatically everywhere
        const QStringList libBefore = libraryCellTip(id);
        const bool aOk = libBefore.value(0).contains(accepted) && libBefore.value(1).contains(accepted);
        // after export: still there, next to "Exported"
        app_->setExportFolder(QUrl::fromLocalFile(QDir(base).filePath(QStringLiteral("export"))));
        app_->exportImageAreas({id});
        app_->waitIdle(300000);
        settleR3(200);
        const QStringList libAfter = libraryCellTip(id);
        const bool exportedOk = libAfter.value(0).contains(accepted) &&
                                libAfter.value(1).contains(accepted) &&
                                libAfter.value(1).contains(tr("Exported"));
        app_->setReviewed(id, true);
        settleR3(150);
        const QStringList libReviewed = libraryCellTip(id);
        const bool reviewedOk = libReviewed.value(0).contains(reviewed) &&
                                libReviewed.value(1).contains(reviewed) &&
                                !libReviewed.value(1).contains(accepted);
        app_->setReviewed(id, false);
        check(
            QStringLiteral(
                "#70 the library shows the review state (\"Accepted automatically\" / "
                "\"Reviewed\") in the info panel and the grid cell's tip, before and after export"),
            aOk && exportedOk && reviewedOk,
            QStringLiteral("before: tip \"%1\", panel \"%2\"; exported: tip \"%3\", panel \"%4\"; reviewed: "
                           "tip \"%5\", panel \"%6\"")
                .arg(libBefore.value(0), libBefore.value(1), libAfter.value(0), libAfter.value(1),
                     libReviewed.value(0), libReviewed.value(1)));

        // (b) a corner moved by hand, nobody reviewed it: no longer "accepted automatically"
        const fk::Vec2 c = corner(id, 0);
        app_->setOuterNumeric(id, 0, c.x + 6, c.y + 2);
        settleR3(250);
        const QString panel = editPanel();
        const QString tip = stripTip(id);
        const QStringList lib = libraryCellTip(id);
        const QString loupe = app_->libraryLoupe(id).value("status").toString();
        app_->setReviewed(id, true);
        settleR3(200);
        const QString panelReviewed = editPanel();
        app_->setReviewed(id, false);
        app_->resetToDetected(id);
        settleR3(200);
        const QString panelReset = editPanel();
        if (rec) rec->confidence = was;
        const QString lowerEdited = tr("edited · not reviewed");
        check(QStringLiteral(
                  "#70 a print edited by hand and not reviewed reads \"Edited · not reviewed\" (not "
                  "\"Accepted automatically\") in the Edit panel, the filmstrip tip and the library; "
                  "reviewed it reads \"Reviewed\", put back it is accepted automatically again"),
              panel.contains(editedNot) && !panel.contains(accepted) && tip.contains(lowerEdited) &&
                  !tip.contains(tr("accepted automatically")) && lib.value(0).contains(editedNot) &&
                  lib.value(1).contains(editedNot) && !lib.value(1).contains(accepted) &&
                  loupe.contains(editedNot) && panelReviewed.contains(reviewed) &&
                  !panelReviewed.contains(editedNot) && panelReset.contains(accepted),
              QStringLiteral("panel \"%1\"; filmstrip \"%2\"; library tip \"%3\", panel \"%4\", single view "
                             "\"%5\"; reviewed \"%6\"; reset \"%7\"")
                  .arg(panel, tip, lib.value(0), lib.value(1), loupe, panelReviewed, panelReset));
    }

    for (const char* k : {"workspace", "rightTab", "showRightRail"})
        app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    app_->discardCurrentRecovery();
    app_->newProject();
    settleR3(150);
}

} // namespace fkapp
