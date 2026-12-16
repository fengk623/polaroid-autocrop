// M-2 (owner's Mac acceptance, 2026-12-16): relinking several graded files through the native macOS panel
// listed rows with no file name ("找不到文件"); one file at a time worked. The panel's `selectedFiles` (a QML
// list<url>) reached C++ as values whose text was empty. The dialogs now pass `win.urlStrings(list)`. This
// check goes through a real QML list<url> and the same expression the dialogs use, so every platform's CI
// runs that path.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QUrl>

#include <memory>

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

} // namespace fkapp
