// F01 (U067): JPEG and PNG scans import like TIFF scans, through every way in (Import Scans, a dropped file,
// Import Folder), and names in Chinese, Japanese, Traditional Chinese and English load without errors. The
// fixture scan is written again as an 8-bit JPEG and a 16-bit PNG; detection must find the same number of
// prints as in the TIFF.

#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QDir>
#include <QFileInfo>
#include <QUrl>

#include <cstdint>
#include <utility>

#include "fk/image_io.hpp"

namespace {
bool writeAs(const fk::ImageBuffer& src, const fk::ImageInfo& info, const QString& path,
             fk::FileFormat format) {
    fk::ImageBuffer eight;
    if (format == fk::FileFormat::jpeg && src.bits() == 16) {
        auto made = fk::ImageBuffer::create(src.width(), src.height(), src.channels(), 8);
        if (!made) return false;
        eight = std::move(*made);
        for (int64_t y = 0; y < src.height(); ++y) {
            const auto* s = reinterpret_cast<const uint16_t*>(src.row(y));
            uint8_t* d = eight.row(y);
            for (int64_t i = 0; i < src.width() * src.channels(); ++i)
                d[i] = static_cast<uint8_t>((s[i] + 128) / 257);
        }
    }
    const fk::ImageBuffer& img = eight.width() > 0 ? eight : src;
    fk::WriteOptions o;
    o.format = format;
    o.bits = img.bits();
    o.jpegQuality = 95;
    o.icc = info.icc;
    auto sink = fk::createSink(toPath(path), o);
    if (!sink) return false;
    if (!(*sink)->begin(img.size(), img.channels(), img.bits()).ok()) return false;
    if (!(*sink)->writeRows(img.data(), img.height(), img.rowBytes()).ok()) return false;
    return (*sink)->finish().ok();
}
} // namespace

void SelfTest::runScanFormats() {
    const QString base = QDir(dir_).filePath(QStringLiteral("scanformats"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);

    QStringList errors;
    auto c = connect(app_, &AppController::notification, this, [&](const QString& text, const QString& kind) {
        if (kind == QStringLiteral("error")) errors << text;
    });

    // the TIFF's print count is the reference
    app_->newProject();
    app_->importScans({QUrl::fromLocalFile(scan_)});
    app_->waitIdle(300000);
    const size_t expected = app_->project().scans.empty() ? 0 : app_->project().scans.front().items.size();

    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(scan_), &info);
    struct Case {
        QString name;
        fk::FileFormat format;
        int way; // 0 import scans, 1 dropped, 2 import folder
    };
    const Case cases[] = {
        {QStringLiteral("夏の写真 スキャン.jpg"), fk::FileFormat::jpeg, 0},
        {QStringLiteral("中文扫描 01.png"), fk::FileFormat::png, 0},
        {QStringLiteral("繁體中文 掃描.JPEG"), fk::FileFormat::jpeg, 1},
        {QStringLiteral("English scan.png"), fk::FileFormat::png, 2},
    };
    QStringList bad;
    for (const Case& k : cases) {
        const QString folder = QDir(base).filePath(QString::number(k.way) + QStringLiteral("_") +
                                                   QString::number(static_cast<int>(k.format)));
        QDir().mkpath(folder);
        const QString path = QDir(folder).filePath(k.name);
        if (!img || !writeAs(*img, info, path, k.format)) {
            bad << k.name + QStringLiteral(": not written");
            continue;
        }
        app_->newProject();
        app_->waitIdle(300000);
        errors.clear();
        const QUrl url = QUrl::fromLocalFile(path);
        if (k.way == 0)
            app_->importScans({url});
        else if (k.way == 1)
            app_->dropFiles({url});
        else
            app_->importFolder(QUrl::fromLocalFile(folder));
        app_->waitIdle(300000);
        const auto& scans = app_->project().scans;
        const fk::ScanRecord* s = nullptr;
        for (const auto& r : scans)
            if (QFileInfo(toQ(r.path)).fileName() == k.name) s = &r;
        if (!s)
            bad << k.name + QStringLiteral(": not imported");
        else if (s->items.size() != expected)
            bad << k.name + QStringLiteral(": %1 prints, the TIFF has %2").arg(s->items.size()).arg(expected);
        if (!errors.isEmpty()) bad << k.name + QStringLiteral(": ") + errors.join(QStringLiteral(" | "));
    }
    disconnect(c);
    check(QStringLiteral("F01 U067 JPEG and PNG scans named in Chinese, Japanese, Traditional Chinese and "
                         "English import through Import Scans, a drop and Import Folder, with no error, and "
                         "detection finds as many prints as in the TIFF"),
          img && expected > 0 && bad.isEmpty(),
          QStringLiteral("expected %1; %2").arg(expected).arg(bad.join(QStringLiteral("; "))));
}
