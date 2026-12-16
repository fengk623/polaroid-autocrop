// Windows acceptance (2026-12-16, rc.2) follow-up checks that run on every OS (U056):
// W-12 (#70) prints nobody reviewed were shown "建议检查 · 已复核" with a tick (detection marked every print
// at or above 0.6 reviewed) and the export warning named only low-confidence prints;
// W-8 (#78) the zh_CN menu read "Ctrl+回导" for Ctrl+Return (Qt's key name "Return" took the app's wording).
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "Translator.hpp"
#include "util.hpp"

#include <QCoreApplication>
#include <QJsonObject>
#include <QKeySequence>

#include "fk/detection.hpp"

namespace fkapp {

void SelfTest::runReviewMarks() {
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    fk::Project& p = app_->project();
    QStringList ids;
    int reviewedAfterDetection = 0;
    for (const auto& s : p.scans)
        for (const auto& it : s.items) {
            ids << toQ(it.itemId);
            if (it.reviewed) ++reviewedAfterDetection;
        }
    check(QStringLiteral("W-12 detection marks no print reviewed (reviewed is a person's mark)"),
          ids.size() >= 3 && reviewedAfterDetection == 0,
          QStringLiteral("%1 prints, %2 marked reviewed").arg(ids.size()).arg(reviewedAfterDetection));
    if (ids.size() < 3) return;
    // one print of each kind, as the owner's scans had them: check recommended (80 %), review required
    // (36 %), high confidence (accepted automatically)
    auto rec = [&](const QString& id) -> fk::ItemRecord* {
        for (auto& s : p.scans)
            for (auto& it : s.items)
                if (toQ(it.itemId) == id) return &it;
        return nullptr;
    };
    rec(ids[0])->confidence = 0.80;
    rec(ids[1])->confidence = 0.36;
    rec(ids[2])->confidence = 0.95;
    const auto status = [&](const QString& id) { return app_->libraryLoupe(id).value("status").toString(); };
    auto listed = [&] {
        QStringList out;
        for (const QVariant& v : app_->prepareExport({}).value("unreviewed").toList())
            out << v.toMap().value("id").toString();
        return out;
    };
    const QStringList before = listed();
    const QString s0 = status(ids[0]), s1 = status(ids[1]), s2 = status(ids[2]);
    check(QStringLiteral(
              "W-12 the export warning names prints nobody reviewed that are \"check recommended\" or "
              "\"review required\", not those accepted automatically"),
          before.contains(ids[0]) && before.contains(ids[1]) && !before.contains(ids[2]),
          QStringLiteral("listed %1 of 3 (80 %: %2, 36 %: %3, 95 %: %4)")
              .arg(before.size())
              .arg(before.contains(ids[0]))
              .arg(before.contains(ids[1]))
              .arg(before.contains(ids[2])));
    check(QStringLiteral("W-12 an automatic acceptance reads differently from a person's review"),
          s2 == tr("Accepted automatically") && s0.contains(tr("Check recommended")) &&
              s1.contains(tr("Review required")) && !s0.contains(tr("Reviewed")),
          QStringLiteral("80 %: \"%1\" · 36 %: \"%2\" · 95 %: \"%3\"").arg(s0, s1, s2));
    app_->setReviewed(ids[0], true);
    const QStringList after = listed();
    check(QStringLiteral(
              "W-12 a print a person marked reviewed reads \"Reviewed\" and leaves the export warning"),
          !after.contains(ids[0]) && after.contains(ids[1]) && status(ids[0]).contains(tr("Reviewed")),
          QStringLiteral("listed %1; status \"%2\"").arg(after.size()).arg(status(ids[0])));
    app_->newProject();
}

void SelfTest::runShortcutKeyNames() {
    // the zh_CN table itself, whatever language this run uses
    JsonTranslator zh;
    const bool loaded = zh.loadJson(QStringLiteral(":/qt/qml/FrameKeeper/i18n/zh_CN.json"));
    QStringList leaked;
    for (const char* key : {"Return", "Enter", "Print", "Help", "Clear", "Select", "Cancel", "Search", "Open",
                            "Close", "Save", "Undo", "Redo", "Zoom In", "Zoom Out", "Home", "End", "Space"}) {
        const QString t = zh.translate("QShortcut", key);
        const bool own = QByteArray(key) == "Return" || QByteArray(key) == "Enter";
        if (own ? t != QStringLiteral("回车") : !t.isEmpty()) // 回车; others keep Qt's name
            leaked << QStringLiteral("%1 → \"%2\"").arg(QString::fromLatin1(key), t);
    }
    // the text a menu shows, with the zh_CN table installed
    QCoreApplication::installTranslator(&zh);
    const QString shown = app_->shortcutText(QStringLiteral("Ctrl+Return"));
    QCoreApplication::removeTranslator(&zh);
#ifdef Q_OS_MACOS
    const bool shownOk = shown.contains(QChar(0x2318)) && shown.contains(QChar(0x21a9)); // ⌘↩, unchanged
#else
    const bool shownOk = shown == QStringLiteral("Ctrl+回车"); // Ctrl+回车
#endif
    check(QStringLiteral(
              "W-8 zh_CN key names in shortcuts are Qt's (Ctrl+回车 on Windows and Linux, ⌘↩ on macOS), "
              "never the app's words (回导, 相片)"),
          loaded && leaked.isEmpty() && shownOk,
          QStringLiteral("Ctrl+Return shown as \"%1\"%2")
              .arg(shown, leaked.isEmpty() ? QString() : "; " + leaked.join(", ")));
}

} // namespace fkapp
