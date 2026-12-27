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
          !ids.isEmpty() && reviewedAfterDetection == 0,
          QStringLiteral("%1 prints, %2 marked reviewed").arg(ids.size()).arg(reviewedAfterDetection));
    if (ids.isEmpty()) return;
    // one print given each kind of confidence in turn, as the owner's scans had them (any scan with a print
    // works: the Windows package job's scan has two): check recommended (80 %), review required (36 %), high
    // (accepted automatically)
    const QString id = ids.first();
    fk::ItemRecord* rec = nullptr;
    for (auto& s : p.scans)
        for (auto& it : s.items)
            if (toQ(it.itemId) == id) rec = &it;
    const auto status = [&] { return app_->libraryLoupe(id).value("status").toString(); };
    const auto listed = [&] {
        for (const QVariant& v : app_->prepareExport({}).value("unreviewed").toList())
            if (v.toMap().value("id").toString() == id) return true;
        return false;
    };
    QStringList st;
    QList<bool> in;
    for (const double c : {0.80, 0.36, 0.95}) {
        rec->confidence = c;
        st << status();
        in << listed();
    }
    check(QStringLiteral(
              "W-12 the export warning names prints nobody reviewed that are \"check recommended\" or "
              "\"review required\", not those accepted automatically"),
          in[0] && in[1] && !in[2],
          QStringLiteral("listed at 80 %: %1, 36 %: %2, 95 %: %3").arg(in[0]).arg(in[1]).arg(in[2]));
    check(QStringLiteral("W-12 an automatic acceptance reads differently from a person's review"),
          st[2] == tr("Accepted automatically") && st[0].contains(tr("Check recommended")) &&
              st[1].contains(tr("Review required")) && !st[0].contains(tr("Reviewed")),
          QStringLiteral("80 %: \"%1\" · 36 %: \"%2\" · 95 %: \"%3\"").arg(st[0], st[1], st[2]));
    rec->confidence = 0.80;
    app_->setReviewed(id, true);
    check(QStringLiteral(
              "W-12 a print a person marked reviewed reads \"Reviewed\" and leaves the export warning"),
          !listed() && status().contains(tr("Reviewed")),
          QStringLiteral("listed %1; status \"%2\"").arg(listed()).arg(status()));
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
    // ⌘ and Qt's Return arrow (↵; the native menu bar draws its own ↩), never a translated word
    const bool shownOk =
        shown.contains(QChar(0x2318)) && (shown.contains(QChar(0x21b5)) || shown.contains(QChar(0x21a9)));
#else
    const bool shownOk = shown == QStringLiteral("Ctrl+回车"); // Ctrl+回车
#endif
    check(QStringLiteral(
              "W-8 zh_CN key names in shortcuts are Qt's (Ctrl+回车 on Windows and Linux, ⌘↩ on macOS), "
              "never the app's words (回导, 相片)"),
          loaded && leaked.isEmpty() && shownOk,
          QStringLiteral("Ctrl+Return shown as \"%1\"%2")
              .arg(shown, leaked.isEmpty() ? QString() : "; " + leaked.join(", ")));
    runLanguageTables();
}

void SelfTest::runLanguageTables() {
    // F18 A1: each table is in the build, loads and translates; Qt's key names keep their own wording
    QStringList bad;
    const QList<QPair<QString, QString>> settingsWord = {{QStringLiteral("zh_CN"), QStringLiteral("设置")},
                                                         {QStringLiteral("zh_TW"), QStringLiteral("設定")},
                                                         {QStringLiteral("ja"), QStringLiteral("設定")}};
    for (const auto& [lang, word] : settingsWord) {
        JsonTranslator t;
        const QString path = JsonTranslator::tablePath(lang);
        if (path.isEmpty() || !t.loadJson(path)) {
            bad << lang + QStringLiteral(": table not loaded");
            continue;
        }
        if (t.translate("SettingsDialog", "Settings") != word)
            bad << QStringLiteral("%1: Settings → \"%2\"")
                       .arg(lang, t.translate("SettingsDialog", "Settings"));
        if (lang != QLatin1String("zh_CN") && t.translate("QShortcut", "Return") != QLatin1String("Return"))
            bad << QStringLiteral("%1: Return → \"%2\"").arg(lang, t.translate("QShortcut", "Return"));
        // #169: Qt's own items of the application menu on macOS
        for (const char* item :
             {"About %1", "Preferences...", "Services", "Hide %1", "Hide Others", "Show All", "Quit %1"})
            if (const QString own = t.translate("MAC_APPLICATION_MENU", item);
                own.isEmpty() || own == QLatin1String(item))
                bad << QStringLiteral("%1: no text for \"%2\"").arg(lang, QLatin1String(item));
    }
    if (!JsonTranslator::tablePath(QStringLiteral("en")).isEmpty()) bad << QStringLiteral("en has a table");
    check(QStringLiteral("F18 A1 the zh_CN, zh_TW and ja tables load and translate; English uses the source"),
          bad.isEmpty(), bad.join(QStringLiteral("; ")));

    // F18 A2: "system" follows the first UI language; a chosen language wins
    struct Case {
        const char* setting;
        const char* ui;
        const char* expected;
    };
    const Case cases[] = {{"system", "zh-Hans-CN", "zh_CN"},
                          {"system", "zh-Hant-TW", "zh_TW"},
                          {"system", "zh-HK", "zh_TW"},
                          {"system", "zh-CN", "zh_CN"},
                          {"system", "ja-JP", "ja"},
                          {"system", "de-DE", "en"},
                          {"", "ja-JP", "ja"},
                          {"en", "zh-Hans-CN", "en"},
                          {"ja", "en-US", "ja"},
                          {"zh_TW", "zh-Hans-CN", "zh_TW"}};
    QStringList wrong;
    for (const Case& c : cases) {
        const QString got =
            JsonTranslator::resolveLanguage(QString::fromLatin1(c.setting), {QString::fromLatin1(c.ui)});
        if (got != QLatin1String(c.expected))
            wrong << QStringLiteral("%1/%2 → %3").arg(QLatin1String(c.setting), QLatin1String(c.ui), got);
    }
    check(QStringLiteral("F18 A2 the language setting: System follows the first UI language (zh-Hant, "
                         "HK → 繁體中文; ja → 日本語; others → English); a chosen language wins"),
          wrong.isEmpty(), wrong.join(QStringLiteral("; ")));
}

} // namespace fkapp
