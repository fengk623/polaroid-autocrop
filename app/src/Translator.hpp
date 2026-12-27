// Translations from JSON tables (app/i18n/<lang>.json: {"context": {"source": "translation"}}).
// No Qt Linguist toolchain needed at build time; tools/check-i18n.py fails CI on missing strings.
#pragma once

#include <QHash>
#include <QLocale>
#include <QStringList>
#include <QTranslator>

namespace fkapp {

class JsonTranslator : public QTranslator {
  public:
    bool loadJson(const QString& resourcePath);
    /// #169: the one text of the English interface that differs from Qt's: since macOS 13 the application
    /// menu says Settings…, Qt says Preferences...
    void useMacSettingsWord();
    QString translate(const char* context, const char* sourceText, const char* disambiguation = nullptr,
                      int n = -1) const override;
    bool isEmpty() const override { return table_.isEmpty(); }

    // F18: UI languages. Codes are the setting's values and the table names (app/i18n/<code>.json).
    static QStringList supportedLanguages(); ///< "en", "zh_CN", "zh_TW", "ja" (en = the source strings)
    /// The language to use for a "language" setting: a supported code as is; "system" (or anything else)
    /// follows the system's first UI language (macOS: the language list, not the region format).
    static QString resolveLanguage(const QString& setting, const QStringList& systemUiLanguages);
    static QString
    languageForLocale(const QLocale& locale);          ///< zh Hant / TW / HK / MO → zh_TW, zh → zh_CN, ja
    static QString tablePath(const QString& language); ///< resource path; empty for "en"
    /// UI font families for a language (platform UI font first, then the CJK face whose glyph forms fit the
    /// language, so 骨 / 直 / 写 are drawn in Japanese, Traditional or Simplified forms as the language
    /// expects).
    static QStringList fontFamilies(const QString& language, const QString& platformFamily);

  private:
    QHash<QString, QString> table_; ///< "context\x1fsource" → translation; "\x1fsource" for any context
};

} // namespace fkapp
