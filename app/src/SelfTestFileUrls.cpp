// M-2 (owner's Mac acceptance, 2026-12-16): relinking several graded files through the native macOS panel
// listed rows with no file name ("找不到文件"); one file at a time worked. The panel's `selectedFiles` (a QML
// list<url>) reached C++ as values whose text was empty. The dialogs now pass `win.urlStrings(list)`. This
// check goes through a real QML list<url> and the same expression the dialogs use, so every platform's CI
// runs that path.
// W-M2 (#68, Windows acceptance): File ▸ Import Scans refused even one ordinary TIFF ("已跳过：只能导入 TIFF
// 扫描件。", with no name: the path had come through empty). The same list<url> now goes through
// `win.importChosenScans` (the dialog's own function) with one and with two files whose names carry Chinese,
// a space, % and #; Windows-shaped URLs and paths (drive letters, UNC, \\?\ long paths, percent-encoded
// names) go through the dialogs' urlStrings and localPath on every OS.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QUrl>

#include <memory>
#include <utility>
#include <vector>

namespace fkapp {

void SelfTest::runFileUrls() {
    const QString base = QDir(dir_).filePath(QStringLiteral("fileurls"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    app_->setExportFolder(QUrl::fromLocalFile(base));
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    const QStringList edits =
        QDir(base).entryList({QStringLiteral("*_EDIT_v001.tif")}, QDir::Files, QDir::Name);
    QList<QUrl> urls;
    for (const QString& e : edits)
        urls << QUrl::fromLocalFile(QDir(base).filePath(e));

    QQmlEngine* engine = qmlEngine(window_);
    std::unique_ptr<QObject> holder;
    if (engine) {
        QQmlComponent comp(engine);
        comp.setData("import QtQml\nimport FrameKeeper.Core\n"
                     "QtObject {\n"
                     "  property list<url> files\n"
                     "  function viaDialogs(w) { App.relinkFiles(w.urlStrings(files), \"\") }\n"
                     "  function direct() { App.relinkFiles(files, \"\") }\n"
                     "}\n",
                     QUrl(QStringLiteral("qrc:/selftest/FileUrls.qml")));
        holder.reset(comp.create());
        if (!holder) qWarning().noquote() << "self-test fileurls:" << comp.errorString();
    }
    if (holder) holder->setProperty("files", QVariant::fromValue(urls));
    runImportScanUrls(engine, base);

    auto rowsOf = [&](const char* method) {
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        if (holder) {
            if (QByteArray(method) == "viaDialogs")
                QMetaObject::invokeMethod(holder.get(), method,
                                          Q_ARG(QVariant, QVariant::fromValue<QObject*>(window_)));
            else
                QMetaObject::invokeMethod(holder.get(), method);
        }
        app_->waitIdle(300000);
        QCoreApplication::processEvents();
        disconnect(c);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        return rows;
    };
    auto namedRows = [&](const QVariantList& rows) {
        int named = 0;
        for (const auto& r : rows) {
            const QString f = r.toMap().value("file").toString();
            if (!f.isEmpty() && QFileInfo::exists(f) && edits.contains(QFileInfo(f).fileName())) ++named;
        }
        return named;
    };
    // what a list<url> passed straight to C++ gives on this platform (kept as evidence; the dialogs no longer
    // do it)
    const QVariantList direct = rowsOf("direct");
    observe(QStringLiteral("M-2 list<url> passed straight to C++"),
            QJsonObject{{"rows", direct.size()}, {"named", namedRows(direct)}});
    const QVariantList via = rowsOf("viaDialogs");
    check(QStringLiteral(
              "M-2 relinking several files chosen in a file panel (a QML list<url>) lists every file "
              "by name"),
          holder && edits.size() >= 2 && via.size() == edits.size() && namedRows(via) == edits.size(),
          QStringLiteral("exports %1, rows %2, named %3 (passed straight: rows %4, named %5)")
              .arg(edits.size())
              .arg(via.size())
              .arg(namedRows(via))
              .arg(direct.size())
              .arg(namedRows(direct)));
}

void SelfTest::runImportScanUrls(QQmlEngine* engine, const QString& base) {
    // ---- W-M2: Windows-shaped file URLs and paths, through the dialogs' urlStrings (a real QML list<url>)
    // and localPath, on every OS
    struct Shape {
        QString what;
        QVariant value;  // as a panel or the system gives it
        QString name;    // the file name localPath must give
        QString winPath; // on Windows, the whole path
    };
    const QString cn = QStringLiteral("\u62f7\u8c9d"); // 拷貝
    const std::vector<Shape> shapes{
        {QStringLiteral("file:///C:/ with Chinese and a space"),
         QUrl::fromLocalFile(QStringLiteral("C:/Users/x/%1 scan.tif").arg(cn)),
         QStringLiteral("%1 scan.tif").arg(cn), QStringLiteral("C:/Users/x/%1 scan.tif").arg(cn)},
        {QStringLiteral("percent-encoded text"),
         QStringLiteral("file:///C:/Users/x/%E6%8B%B7%E8%B2%9D%20100%25%231.TIF"),
         QStringLiteral("%1 100%#1.TIF").arg(cn), QStringLiteral("C:/Users/x/%1 100%#1.TIF").arg(cn)},
        {QStringLiteral("UNC URL"), QStringLiteral("file://server/share/%1.tiff").arg(cn),
         QStringLiteral("%1.tiff").arg(cn), QStringLiteral("//server/share/%1.tiff").arg(cn)},
        {QStringLiteral("typed path with backslashes"), QStringLiteral("C:\\scans\\%1 #1.tif").arg(cn),
         QString(), QStringLiteral("C:\\scans\\%1 #1.tif").arg(cn)},
        {QStringLiteral("\\\\?\\ long path"), QStringLiteral("\\\\?\\C:\\long\\%1.tif").arg(cn), QString(),
         QStringLiteral("C:\\long\\%1.tif").arg(cn)},
        {QStringLiteral("\\\\?\\UNC\\ long path"),
         QStringLiteral("\\\\?\\UNC\\server\\share\\%1.tif").arg(cn), QString(),
         QStringLiteral("\\\\server\\share\\%1.tif").arg(cn)},
    };
    std::unique_ptr<QObject> conv;
    if (engine) {
        QQmlComponent comp(engine);
        comp.setData("import QtQml\n"
                     "QtObject {\n"
                     "  property list<url> files\n"
                     "  function strings(w) { return w.urlStrings(files) }\n"
                     "}\n",
                     QUrl(QStringLiteral("qrc:/selftest/FileUrlShapes.qml")));
        conv.reset(comp.create());
        if (!conv) qWarning().noquote() << "self-test fileurls:" << comp.errorString();
    }
    QStringList bad;
    for (const Shape& sh : shapes) {
        QStringList got{localPath(sh.value)};
        if (sh.value.metaType() == QMetaType::fromType<QUrl>() ||
            sh.value.toString().startsWith(QLatin1String("file:"))) {
            // the QML route: a list<url> element made into text by the dialogs' urlStrings
            QString viaQml;
            if (conv) {
                conv->setProperty("files", QVariant::fromValue(QList<QUrl>{QUrl(sh.value.toString())}));
                if (sh.value.metaType() == QMetaType::fromType<QUrl>())
                    conv->setProperty("files", QVariant::fromValue(QList<QUrl>{sh.value.toUrl()}));
                QVariant out;
                QMetaObject::invokeMethod(conv.get(), "strings", Q_RETURN_ARG(QVariant, out),
                                          Q_ARG(QVariant, QVariant::fromValue<QObject*>(window_)));
                const QVariantList l = out.toList();
                viaQml = l.isEmpty() ? QString() : localPath(l.first());
            }
            got << viaQml;
        }
        for (const QString& p : got) {
            bool ok = isTiffScanName(p);
#ifdef Q_OS_WIN
            ok = ok && QDir::fromNativeSeparators(p) == QDir::fromNativeSeparators(sh.winPath);
#else
            if (!sh.name.isEmpty()) ok = ok && QFileInfo(p).fileName() == sh.name;
#endif
            if (!ok) bad << QStringLiteral("%1 → \"%2\"").arg(sh.what, p);
        }
    }
    check(QStringLiteral("W-M2 Windows-shaped file URLs and paths (C:, UNC, \\\\?\\, percent-encoded Chinese "
                         "names) give the file's path and pass the TIFF check"),
          conv && bad.isEmpty(),
          bad.isEmpty() ? QStringLiteral("%1 shapes").arg(shapes.size()) : bad.join("; "));

    // ---- W-M2: Import Scans with one and with several files, through the dialog's own function
    const QString dir = QDir(base).filePath(QStringLiteral("import %1").arg(cn));
    QDir().mkpath(dir);
    const QStringList names{QStringLiteral("%1 scan 100%#1.tif").arg(cn),
                            QStringLiteral("Image_%1.TIFF").arg(cn)};
    QList<QUrl> files;
    for (const QString& n : names) {
        const QString to = QDir(dir).filePath(n);
        QFile::remove(to);
        QFile::copy(scan_, to);
        files << QUrl::fromLocalFile(to);
    }
    std::unique_ptr<QObject> picker;
    if (engine) {
        QQmlComponent comp(engine);
        comp.setData("import QtQml\n"
                     "QtObject {\n"
                     "  property list<url> files\n"
                     "  function choose(w) { w.importChosenScans(files) }\n"
                     "}\n",
                     QUrl(QStringLiteral("qrc:/selftest/ImportScans.qml")));
        picker.reset(comp.create());
        if (!picker) qWarning().noquote() << "self-test fileurls:" << comp.errorString();
    }
    auto importThrough = [&](const QList<QUrl>& chosen) {
        app_->newProject();
        QStringList warnings;
        auto c = connect(app_, &AppController::notification, this,
                         [&](const QString& text, const QString&) { warnings << text; });
        if (picker) {
            picker->setProperty("files", QVariant::fromValue(chosen));
            QMetaObject::invokeMethod(picker.get(), "choose",
                                      Q_ARG(QVariant, QVariant::fromValue<QObject*>(window_)));
        }
        app_->waitIdle(300000);
        disconnect(c);
        QStringList imported;
        for (const auto& s : app_->project().scans)
            imported << QFileInfo(toQ(s.path)).fileName();
        return std::make_pair(imported, warnings);
    };
    for (const int n : {1, 2}) {
        const auto [imported, warnings] = importThrough(files.mid(0, n));
        bool ok = picker && imported.size() == n;
        for (int k = 0; k < n; ++k)
            ok = ok && imported.contains(names.at(k));
        check(
            QStringLiteral("W-M2 File > Import Scans with %1 chosen in the panel (a QML list<url>; Chinese, "
                           "space, %, # in the name) imports %2")
                .arg(n == 1 ? QStringLiteral("one TIFF") : QStringLiteral("two TIFFs"))
                .arg(n == 1 ? QStringLiteral("it") : QStringLiteral("both")),
            ok,
            QStringLiteral("imported [%1]; messages [%2]").arg(imported.join(", "), warnings.join(" | ")));
    }
    app_->newProject();
}

} // namespace fkapp
