#include "util.hpp"

#include <QFileInfo>

namespace fkapp {

QString withoutExtendedPrefix(const QString& path) {
    for (const QString& unc : {QStringLiteral("\\\\?\\UNC\\"), QStringLiteral("//?/UNC/")})
        if (path.startsWith(unc, Qt::CaseInsensitive)) return path.left(2) + path.mid(unc.size());
    for (const QString& ext : {QStringLiteral("\\\\?\\"), QStringLiteral("//?/")})
        if (path.startsWith(ext)) return path.mid(ext.size());
    return path;
}

QString localPath(const QVariant& v) {
    QVariant x = v;
    if (x.metaType() == QMetaType::fromType<QJSValue>()) x = x.value<QJSValue>().toVariant();
    if (x.metaType() == QMetaType::fromType<QUrl>()) {
        const QUrl u = x.toUrl();
        return withoutExtendedPrefix(u.isLocalFile() ? u.toLocalFile() : u.toString());
    }
    const QString s = x.toString();
    // only a "file:" text is a URL; anything else is a path as typed (C:\…, \\server\…, a name with # or %)
    if (s.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)) {
        const QUrl u(s, QUrl::TolerantMode);
        if (u.isLocalFile()) return withoutExtendedPrefix(u.toLocalFile());
    }
    return withoutExtendedPrefix(s);
}

bool isScanName(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    for (const char* e : {"tif", "tiff", "jpg", "jpeg", "png", "webp", "heic", "heif", "dng",
                          // camera raw (LibRaw): Sony, Panasonic/Leica, Canon, Nikon, Fujifilm, Sigma, Leica,
                          // Olympus/OM, Phase One
                          "arw", "srf", "sr2", "rw2", "raw", "cr2", "cr3", "crw", "nef", "nrw", "raf", "x3f",
                          "rwl", "orf", "iiq"})
        if (suffix == QLatin1String(e)) return true;
    return false;
}

QVariantMap shapeToVariant(const fk::Shape& s) {
    QVariantMap m;
    if (s.kind == fk::ShapeKind::quad) {
        m["kind"] = QStringLiteral("quad");
        QVariantList pts;
        for (const auto& p : s.quad.p)
            pts << QVariant::fromValue(QVariantList{p.x, p.y});
        m["points"] = pts;
    } else {
        m["kind"] = QStringLiteral("ellipse");
        m["cx"] = s.ellipse.c.x;
        m["cy"] = s.ellipse.c.y;
        m["rx"] = s.ellipse.rx;
        m["ry"] = s.ellipse.ry;
        m["angle"] = s.ellipse.angleRad;
    }
    return m;
}

bool shapeFromVariant(const QVariantMap& m, fk::Shape& out) {
    if (m.value("kind").toString() == QLatin1String("ellipse")) {
        out = fk::Shape::fromEllipse({{m.value("cx").toDouble(), m.value("cy").toDouble()},
                                      m.value("rx").toDouble(),
                                      m.value("ry").toDouble(),
                                      m.value("angle").toDouble()});
        return out.ellipse.rx > 0 && out.ellipse.ry > 0;
    }
    const QVariantList pts = m.value("points").toList();
    if (pts.size() != 4) return false;
    std::array<fk::Vec2, 4> q;
    for (int i = 0; i < 4; ++i) {
        const QVariantList p = pts[i].toList();
        if (p.size() != 2) return false;
        q[i] = {p[0].toDouble(), p[1].toDouble()};
    }
    out = fk::Shape::fromQuad(fk::normalizeQuad(q));
    return fk::isConvex(out.quad);
}

} // namespace fkapp
