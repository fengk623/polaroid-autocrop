// FrameKeeper desktop app entry point (RFC-0011).
#include "AppController.hpp"
#include "Diagnostics.hpp"
#include "ImageProvider.hpp"
#include "SelfTest.hpp"
#include "Translator.hpp"

#include "fk/version.hpp"

#include <algorithm>

#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>

#include <cstdio>
#include <cstring>

int main(int argc, char* argv[]) {
    // Self-test runs headless (offscreen platform, software scene graph: no GPU needed in CI) unless --live
    // is given, which keeps the real window and graphics backend for captures on a person's machine
    // (HV-02/03).
    bool selfTest = false, live = false;
    const char* selfTestDir = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--self-test") == 0) {
            selfTest = true;
            if (i + 1 < argc) selfTestDir = argv[i + 1];
        }
        if (std::strcmp(argv[i], "--live") == 0) live = true;
    }
    if (selfTest && !live) {
        if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
#ifdef Q_OS_WIN
        // FK-009: on Windows the offscreen platform reads fonts with FreeType from QT_QPA_FONTDIR (else Qt's
        // own lib/fonts, which a Qt install does not have): without this the self-test drew boxes and
        // measured text with fallback metrics far wider than any real font. Point it at the system's fonts.
        if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) {
            const QByteArray windir = qgetenv("WINDIR");
            qputenv("QT_QPA_FONTDIR", (windir.isEmpty() ? QByteArray("C:\\Windows") : windir) + "\\Fonts");
        }
#endif
    }
    // The self-test changes settings (export folder, formats); keep them away from the user's own settings.
    if (selfTest && selfTestDir && qEnvironmentVariableIsEmpty("FK_SETTINGS_DIR"))
        qputenv("FK_SETTINGS_DIR", QByteArray(selfTestDir) + "/settings");
    // Windows test finding (2026-12-18): with FK_SETTINGS_DIR (tests, portable runs) nothing goes to the
    // user's cache folders either: the QML disk cache moves into that folder and Qt Quick's pipeline cache is
    // off (it went to %LOCALAPPDATA%\FrameKeeper\FrameKeeper\cache, shared with an installed copy).
    if (const QByteArray settingsDir = qgetenv("FK_SETTINGS_DIR"); !settingsDir.isEmpty()) {
        if (qEnvironmentVariableIsEmpty("QML_DISK_CACHE_PATH"))
            qputenv("QML_DISK_CACHE_PATH", settingsDir + "/qmlcache");
        qputenv("QSG_RHI_DISABLE_DISK_CACHE", "1");
        qputenv("QT_DISABLE_SHADER_DISK_CACHE", "1");
    }

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("FrameKeeper"));
#ifdef Q_OS_WIN
    // FK-009: the offscreen platform's FreeType font database has no font fallback, so Chinese text in the
    // default Latin font draws boxes there (a real window falls back to Microsoft YaHei). Give the self-test
    // the same fallback order Windows uses for the UI font. That database reads only .ttf/.otf files from
    // the font folder, and Windows' Chinese UI fonts are collections (.ttc), so they are added here.
    if (selfTest && !live) {
        const QString fontDir = QString::fromLocal8Bit(qgetenv("QT_QPA_FONTDIR"));
        QStringList added;
        for (const char* file : {"msyh.ttc", "msyhbd.ttc", "simsun.ttc"}) {
            const QString path = QDir(fontDir).filePath(QLatin1String(file));
            if (QFile::exists(path) && QFontDatabase::addApplicationFont(path) >= 0)
                added << QLatin1String(file);
        }
        const QString report = added.isEmpty() ? QStringLiteral("no Chinese font collection in ") + fontDir
                                               : QStringLiteral("added ") + added.join(QStringLiteral(", "));
        std::fprintf(stderr, "self-test fonts: %s\n", qPrintable(report));
        QFont f = QGuiApplication::font();
        // symbols such as ⚠ inside Chinese text come from Segoe UI Symbol, as in a real window
        f.setFamilies({QStringLiteral("Segoe UI"), QStringLiteral("Microsoft YaHei UI"),
                       QStringLiteral("Microsoft YaHei"), QStringLiteral("SimSun"),
                       QStringLiteral("Segoe UI Symbol")});
        QGuiApplication::setFont(f);
    }
#endif
    QGuiApplication::setOrganizationName(QStringLiteral("FrameKeeper"));
    QGuiApplication::setApplicationVersion(
        QString::fromStdString(fk::productVersion()) + QStringLiteral(" (commit ") +
        QString::fromStdString(fk::buildCommit()) + QStringLiteral(", build ") +
        QString::fromStdString(fk::buildId()) + QStringLiteral(")"));
    // problem reports (Scott 2026-12-18): log, crash and freeze records in <data>/logs; with FK_SETTINGS_DIR
    // (portable runs, tests) inside that folder only
    {
        const QByteArray settingsDir = qgetenv("FK_SETTINGS_DIR");
        fkapp::Diagnostics::install(settingsDir.isEmpty()
                                        ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                        : QString::fromLocal8Bit(settingsDir));
    }
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/qt/qml/FrameKeeper/resources/icon.png")));
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("FrameKeeper — instant-print scans: crop, edit round trip, frame"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption selfTestOpt(QStringLiteral("self-test"),
                                   QStringLiteral("Run the self-test, writing results into <dir>."),
                                   QStringLiteral("dir"));
    QCommandLineOption scanOpt(QStringLiteral("scan"), QStringLiteral("Scan used by the self-test."),
                               QStringLiteral("tif"));
    QCommandLineOption liveOpt(QStringLiteral("live"),
                               QStringLiteral("Run the self-test in a real window with the GPU backend."));
    parser.addOption(selfTestOpt);
    parser.addOption(scanOpt);
    parser.addOption(liveOpt);
    QCommandLineOption scenarioOpt(
        QStringLiteral("scenario"),
        QStringLiteral(
            "With --self-test: reproduce a reported flow (relink, count, upright, miniswhite), run "
            "one section (text, freeze, library, lifecycle, perspective) or measure memory over a batch "
            "(memory; "
            "--scan <directory>)."),
        QStringLiteral("name"));
    parser.addOption(scenarioOpt);
    parser.addPositionalArgument(QStringLiteral("files"),
                                 QStringLiteral("Scans (.tif) or a project (.fkproj) to open."));
    QStringList arguments = QCoreApplication::arguments();
#ifdef Q_OS_MACOS
    // #169: macOS reads "-AppleLanguages '(ja)'" and the like itself (NSUserDefaults); they are no files
    for (qsizetype i = 1; i < arguments.size();) {
        if (arguments[i].startsWith(QLatin1String("-Apple")))
            arguments.remove(i, std::min<qsizetype>(2, arguments.size() - i));
        else
            ++i;
    }
#endif
    parser.process(arguments);
    // #125: only now, past --version, --help and a bad option (each exits inside process()), does a session
    // start whose end is tracked
    fkapp::Diagnostics::instance()->beginSession();

    fkapp::AppController controller;

    // F18 language: the setting (en, zh_CN, zh_TW, ja), else the system's first UI language
    fkapp::JsonTranslator translator;
    // #111: the self-test compares English texts; it follows the system's language only when its settings
    // name one (the language scenarios do)
    const QString langSetting = controller.settings().value(QStringLiteral("language")).toString();
    const QStringList systemLanguages =
        selfTest && !fkapp::JsonTranslator::supportedLanguages().contains(langSetting)
            ? QStringList{QStringLiteral("en")}
            : QLocale::system().uiLanguages();
    const QString lang = fkapp::JsonTranslator::resolveLanguage(langSetting, systemLanguages);
    const QString table = fkapp::JsonTranslator::tablePath(lang);
    if (!table.isEmpty() && translator.loadJson(table)) {
        QCoreApplication::installTranslator(&translator);
        controller.newProject(); // the empty project was named before the translator existed
    }
#ifdef Q_OS_MACOS
    else {
        translator.useMacSettingsWord();
        QCoreApplication::installTranslator(&translator);
    }
#endif
    // CJK glyph forms of the UI language (骨 / 直 differ between ja, zh_TW and zh_CN). Number and date
    // formats keep following the system. The offscreen self-test on Windows sets its own families above.
    if (!(selfTest && !live)) {
        QFont f = QGuiApplication::font();
        f.setFamilies(fkapp::JsonTranslator::fontFamilies(lang, f.family()));
        QGuiApplication::setFont(f);
    }

    qmlRegisterSingletonInstance("FrameKeeper.Core", 1, 0, "App", &controller);
    qmlRegisterSingletonInstance("FrameKeeper.Core", 1, 0, "Diag", fkapp::Diagnostics::instance());
    QQmlApplicationEngine engine;
    auto* thumbs = new fkapp::ThumbProvider(&controller); // owned by the engine
    engine.addImageProvider(QStringLiteral("fk"), thumbs);
    // Destroyed before the engine (declared after it), on every way out of main: a thumbnail request still
    // waiting for the UI thread gives up, so the engine's image loader thread can stop — the engine's
    // destructor waits for that thread on the UI thread (a hang on quit while library thumbnails loaded, PR
    // #34).
    struct StopThumbs {
        fkapp::ThumbProvider* p;
        ~StopThumbs() { p->stopServing(); }
    } stopThumbs{thumbs};
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(2); },
        Qt::QueuedConnection);
    engine.loadFromModule("FrameKeeper", "Main");
    if (engine.rootObjects().isEmpty()) return 2;
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());

    // FK-011: the display profile follows the window's monitor — another screen, screens added or removed,
    // and every 5 s for an ICC changed in the system settings (Windows sends no notification for that)
    if (window) {
        auto refreshDisplay = [&controller, window] { controller.refreshDisplayProfile(window->screen()); };
        refreshDisplay();
        QObject::connect(window, &QWindow::screenChanged, &controller, refreshDisplay);
        QObject::connect(&app, &QGuiApplication::screenAdded, &controller, refreshDisplay);
        QObject::connect(&app, &QGuiApplication::screenRemoved, &controller, refreshDisplay);
        QObject::connect(&app, &QGuiApplication::primaryScreenChanged, &controller, refreshDisplay);
        auto* displayPoll = new QTimer(&controller);
        displayPoll->setInterval(5000);
        QObject::connect(displayPoll, &QTimer::timeout, &controller, refreshDisplay);
        displayPoll->start();
    }

    // audit M5: a document double-clicked in Finder arrives as QEvent::FileOpen, also at launch
    app.installEventFilter(&controller);

    if (parser.isSet(selfTestOpt)) {
        fkapp::SelfTest t(&controller, window, parser.value(selfTestOpt), parser.value(scanOpt));
        const int rc = parser.isSet(scenarioOpt) ? t.runScenario(parser.value(scenarioOpt)) : t.run();
        std::fprintf(stderr, "self-test results: %s\n", qPrintable(t.summary()));
        std::fprintf(stderr, "self-test %s\n", rc == 0 ? "passed" : "FAILED");
        fkapp::Diagnostics::instance()->endSession(); // #125: main returns without aboutToQuit
        return rc;
    }

    // files given on the command line (or by the OS file association): the same path as a drop (audit L4: a
    // project opens in Edit Photos after the unsaved-changes question, a library in the Library workspace,
    // any letter case)
    controller.openSystemFiles(parser.positionalArguments());
    return app.exec();
}
