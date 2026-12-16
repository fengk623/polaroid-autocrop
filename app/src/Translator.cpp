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

} // namespace fkapp
