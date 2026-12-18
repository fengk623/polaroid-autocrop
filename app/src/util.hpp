// App helpers: string/path/shape conversions between Qt and the core (CONTRACT-ui-core §1).
#pragma once

#include "fk/geometry.hpp"
#include "fk/util.hpp"

#include <QJSValue>
#include <QPointF>
#include <QString>
#include <QUrl>
#include <QVariant>

#include <filesystem>
#include <string>

namespace fkapp {

inline std::string toStd(const QString& s) {
    return s.toStdString();
}
inline QString toQ(const std::string& s) {
    return QString::fromStdString(s);
}
inline std::filesystem::path toPath(const QString& s) {
    return fk::pathFromUtf8(s.toStdString());
}
inline QString fromPath(const std::filesystem::path& p) {
    return QString::fromStdString(fk::pathToUtf8(p));
}
/// A Windows extended-length path (`\\?\C:\…`, `\\?\UNC\server\share\…`, also with forward slashes) as the
/// ordinary path Qt's file APIs take (W-M2); other paths unchanged.
QString withoutExtendedPrefix(const QString& path);
/// Accepts file URLs and plain paths, as QUrl, QString or a QML/JS value (M-2: a JS value's toString() is
/// empty). Windows-shaped URLs (`file:///C:/…`, `file://server/share/…`, percent-encoded names such as
/// `%E6%8B%B7%E8%B2%9D`) give the local path on every OS; a plain path is never parsed as a URL (`C:` is not
/// a scheme).
QString localPath(const QVariant& v);
/// W-M2, U067: what File ▸ Import Scans accepts: a TIFF, JPEG, PNG, WebP, HEIC or DNG name in any letter
/// case.
bool isScanName(const QString& path);
inline QPointF toQ(fk::Vec2 v) {
    return {v.x, v.y};
}
inline fk::Vec2 toFk(QPointF p) {
    return {p.x(), p.y()};
}

/// {kind: "quad", points: [[x,y]…]} or {kind: "ellipse", cx, cy, rx, ry, angle}.
QVariantMap shapeToVariant(const fk::Shape& s);
bool shapeFromVariant(const QVariantMap& m, fk::Shape& out);

} // namespace fkapp
