#include "Translator.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

namespace fkapp {

bool JsonTranslator::loadJson(const QString& resourcePath) {
    QFile f(resourcePath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    table_.clear();
    for (auto c = root.begin(); c != root.end(); ++c) {
        const QJsonObject ctx = c.value().toObject();
        for (auto s = ctx.begin(); s != ctx.end(); ++s) {
            const QString t = s.value().toString();
            if (t.isEmpty()) continue;
            table_.insert(c.key() + QChar(0x1f) + s.key(), t);
            // context-free fallback only from "*": a file's own wording (相纸 in the library) must not
            // replace the shared one for every other file
            if (c.key() == QLatin1String("*")) table_.insert(QChar(0x1f) + s.key(), t);
        }
    }
    return !table_.isEmpty();
}

void JsonTranslator::useMacSettingsWord() {
    table_.insert(QStringLiteral("MAC_APPLICATION_MENU") + QChar(0x1f) + QStringLiteral("Preferences..."),
                  QStringLiteral("Settings…"));
}

QString JsonTranslator::translate(const char* context, const char* sourceText, const char*, int n) const {
    if (!sourceText) return {};
    const QString src = QString::fromUtf8(sourceText);
    auto it = table_.constFind(QString::fromUtf8(context ? context : "") + QChar(0x1f) + src);
    // W-8 (#78): Qt's key names (context "QShortcut": Return, Print, …) never take the app's wording from "*"
    // ("Ctrl+Return" read "Ctrl+回导", the Print key would read "相片"); they have their own context
    if (it == table_.constEnd() && qstrcmp(context, "QShortcut") != 0)
        it = table_.constFind(QChar(0x1f) + src);
    if (it == table_.constEnd()) return {};
    QString out = *it;
    if (n >= 0) out.replace(QStringLiteral("%n"), QString::number(n));
    return out;
}

QStringList JsonTranslator::supportedLanguages() {
    return {QStringLiteral("en"), QStringLiteral("zh_CN"), QStringLiteral("zh_TW"), QStringLiteral("ja")};
}

QString JsonTranslator::languageForLocale(const QLocale& locale) {
    if (locale.language() == QLocale::Japanese) return QStringLiteral("ja");
    if (locale.language() == QLocale::Chinese) {
        const bool traditional =
            locale.script() == QLocale::TraditionalChineseScript || locale.territory() == QLocale::Taiwan ||
            locale.territory() == QLocale::HongKong || locale.territory() == QLocale::Macao;
        return traditional ? QStringLiteral("zh_TW") : QStringLiteral("zh_CN");
    }
    return QStringLiteral("en");
}

QString JsonTranslator::resolveLanguage(const QString& setting, const QStringList& systemUiLanguages) {
    if (supportedLanguages().contains(setting)) return setting;
    // "zh-Hant-TW", "zh-Hans-CN", "ja-JP", "en-US": the first entry is the user's UI language
    return languageForLocale(QLocale(systemUiLanguages.value(0, QStringLiteral("en"))));
}

QString JsonTranslator::tablePath(const QString& language) {
    if (language == QLatin1String("en") || !supportedLanguages().contains(language)) return {};
    return QStringLiteral(":/qt/qml/FrameKeeper/i18n/%1.json").arg(language);
}

QStringList JsonTranslator::fontFamilies(const QString& language, const QString& platformFamily) {
    QStringList cjk;
#if defined(Q_OS_WIN)
    if (language == QLatin1String("ja"))
        cjk = {QStringLiteral("Yu Gothic UI"), QStringLiteral("Meiryo UI"), QStringLiteral("Meiryo")};
    else if (language == QLatin1String("zh_TW"))
        cjk = {QStringLiteral("Microsoft JhengHei UI"), QStringLiteral("Microsoft JhengHei")};
    cjk << QStringLiteral("Microsoft YaHei UI") << QStringLiteral("Microsoft YaHei");
#elif defined(Q_OS_MACOS)
    if (language == QLatin1String("ja"))
        cjk = {QStringLiteral("Hiragino Sans")};
    else if (language == QLatin1String("zh_TW"))
        cjk = {QStringLiteral("PingFang TC")};
    cjk << QStringLiteral("PingFang SC");
#else
    if (language == QLatin1String("ja"))
        cjk = {QStringLiteral("Noto Sans CJK JP")};
    else if (language == QLatin1String("zh_TW"))
        cjk = {QStringLiteral("Noto Sans CJK TC")};
    cjk << QStringLiteral("Noto Sans CJK SC");
#endif
    QStringList out;
    if (!platformFamily.isEmpty()) out << platformFamily;
    for (const QString& f : cjk)
        if (!out.contains(f)) out << f;
    return out;
}

} // namespace fkapp
