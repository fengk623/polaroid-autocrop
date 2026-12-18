// Problem reports (Scott 2026-12-18): a rolling log, crash and freeze records, and a report a person can
// copy.
//
// Everything goes into <data>/logs, where <data> is FK_SETTINGS_DIR when set (portable runs, tests: nothing
// outside that folder) and the app's own data folder otherwise:
//   framekeeper.log (+ .1, .2)  rolling log, 1 MB each: Qt warnings and errors, freezes, session start/end
//   session.lock                present while the app runs; found at start = the last session did not end
//   last-crash.txt              written by the crash handler (signal / unhandled exception / terminate)
#pragma once

#include <QLockFile>
#include <QObject>
#include <QString>

#include <memory>

namespace fkapp {

class Diagnostics : public QObject {
    Q_OBJECT
    /// The last session ended without a normal quit (a crash, a forced quit, a freeze ended by the user).
    Q_PROPERTY(bool previousSessionAbnormal READ previousSessionAbnormal CONSTANT)
    Q_PROPERTY(QString logFolder READ logFolder CONSTANT)

  public:
    /// Installs the log, the crash handlers and the freeze watchdog. Call once, after QGuiApplication exists.
    static Diagnostics* install(const QString& dataDir);
    static Diagnostics* instance();
    ~Diagnostics() override;

    bool previousSessionAbnormal() const { return previousAbnormal_; }
    QString logFolder() const { return logDir_; }

    /// Everything a person can paste into a report: version, system, the last crash, the log's last lines.
    Q_INVOKABLE QString report(int lastLines = 200) const;
    Q_INVOKABLE void copyReport() const;
    Q_INVOKABLE void openLogFolder() const;
    /// Starts tracking this session's end (session.lock): only a window that runs, not --version, --help, a
    /// bad option or a second instance (#125). Reads whether the last tracked session ended abnormally.
    void beginSession();
    /// Marks the session as ended normally (removes session.lock); called on quit and after the self-test.
    void endSession();
    /// Writes one line to the log (thread safe).
    static void log(const QString& level, const QString& text);
    /// Test hooks: the freeze threshold, and a fake abnormal previous session.
    void setFreezeThresholdMs(int ms) { freezeMs_ = ms; }

  private:
    explicit Diagnostics(const QString& dir);
    void startWatchdog();
    QString logDir_;
    QString previousSessionInfo_;
    bool previousAbnormal_ = false;
    int freezeMs_ = 8000;
    class Watchdog;
    Watchdog* watchdog_ = nullptr;
    std::unique_ptr<QLockFile> session_;
};

} // namespace fkapp
