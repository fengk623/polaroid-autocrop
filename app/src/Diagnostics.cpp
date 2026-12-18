// Problem reports: rolling log, crash and freeze records, copyable report (see Diagnostics.hpp).
#include "Diagnostics.hpp"

#include "fk/version.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QLockFile>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define FK_HAVE_BACKTRACE 1
#endif
#endif

namespace fkapp {
namespace {

constexpr qint64 kLogLimit = 1024 * 1024; // bytes per log file; two older files are kept

Diagnostics* gInstance = nullptr;
std::mutex gLogMutex;
QString gLogPath;
QtMessageHandler gPreviousHandler = nullptr;

// crash handler state: prepared before anything can crash (a handler may only call async-signal-safe code)
char gCrashPath[4096] = {};
char gCrashHeader[512] = {};

int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void rotateIfNeeded() {
    QFileInfo fi(gLogPath);
    if (!fi.exists() || fi.size() < kLogLimit) return;
    QFile::remove(gLogPath + QStringLiteral(".2"));
    QFile::rename(gLogPath + QStringLiteral(".1"), gLogPath + QStringLiteral(".2"));
    QFile::rename(gLogPath, gLogPath + QStringLiteral(".1"));
}

void writeLine(const QString& level, const QString& text) {
    std::lock_guard<std::mutex> lock(gLogMutex);
    if (gLogPath.isEmpty()) return;
    rotateIfNeeded();
    QFile f(gLogPath);
    if (!f.open(QIODevice::Append | QIODevice::Text)) return;
    const QString line = QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QLatin1Char(' ') + level +
                         QLatin1Char(' ') + text + QLatin1Char('\n');
    f.write(line.toUtf8());
}

void messageHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg) {
    const char* level = "debug";
    switch (type) {
    case QtDebugMsg:
        level = "debug";
        break;
    case QtInfoMsg:
        level = "info";
        break;
    case QtWarningMsg:
        level = "warning";
        break;
    case QtCriticalMsg:
        level = "error";
        break;
    case QtFatalMsg:
        level = "fatal";
        break;
    }
    // debug lines stay on the console only: the log keeps what helps with a problem
    if (type != QtDebugMsg) writeLine(QString::fromLatin1(level), msg);
    if (gPreviousHandler) gPreviousHandler(type, ctx, msg);
}

// ---- crash handler (async-signal-safe: open, write, close, backtrace_symbols_fd only) ----

int openCrashFile() {
#ifdef _WIN32
    return _open(gCrashPath, _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, 0644);
#else
    return ::open(gCrashPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
#endif
}
void writeFd(int fd, const char* s) {
#ifdef _WIN32
    (void)_write(fd, s, static_cast<unsigned>(std::strlen(s)));
#else
    (void)!::write(fd, s, std::strlen(s));
#endif
}
void closeFd(int fd) {
#ifdef _WIN32
    _close(fd);
#else
    ::close(fd);
#endif
}

void writeCrash(const char* what) {
    const int fd = openCrashFile();
    if (fd < 0) return;
    writeFd(fd, gCrashHeader);
    writeFd(fd, what);
    writeFd(fd, "\n");
#ifdef FK_HAVE_BACKTRACE
    void* frames[64];
    const int n = backtrace(frames, 64);
    writeFd(fd, "Stack:\n");
    backtrace_symbols_fd(frames, n, fd);
#endif
    closeFd(fd);
}

const char* signalName(int sig) {
    switch (sig) {
    case SIGSEGV:
        return "Crash: invalid memory access (SIGSEGV)";
    case SIGABRT:
        return "Crash: aborted (SIGABRT)";
    case SIGFPE:
        return "Crash: arithmetic error (SIGFPE)";
    case SIGILL:
        return "Crash: illegal instruction (SIGILL)";
#ifdef SIGBUS
    case SIGBUS:
        return "Crash: bus error (SIGBUS)";
#endif
    default:
        return "Crash: fatal signal";
    }
}

std::atomic<bool> gCrashing{false};

void onSignal(int sig) {
    if (!gCrashing.exchange(true)) writeCrash(signalName(sig));
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

void onTerminate() {
    if (!gCrashing.exchange(true)) {
        const char* what = "Crash: unhandled C++ exception (std::terminate)";
        std::string text = what;
        try {
            if (auto e = std::current_exception()) std::rethrow_exception(e);
        } catch (const std::exception& e) {
            text += std::string(": ") + e.what();
        } catch (...) {
        }
        writeCrash(text.c_str());
    }
    std::signal(SIGABRT, SIG_DFL);
    std::abort();
}

#ifdef _WIN32
LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* info) {
    if (!gCrashing.exchange(true)) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "Crash: unhandled exception 0x%08lX at %p",
                      info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionCode : 0ul,
                      info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionAddress : nullptr);
        writeCrash(buf);
    }
    return EXCEPTION_CONTINUE_SEARCH; // Windows Error Reporting still runs
}
#endif

void installCrashHandlers() {
    for (int sig : {SIGSEGV, SIGABRT, SIGFPE, SIGILL})
        std::signal(sig, onSignal);
#ifdef SIGBUS
    std::signal(SIGBUS, onSignal);
#endif
    std::set_terminate(onTerminate);
#ifdef _WIN32
    SetUnhandledExceptionFilter(onUnhandledException);
#endif
}

QString readText(const QString& path, int lastLines = -1) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    QString s = QString::fromUtf8(f.readAll());
    if (lastLines < 0) return s;
    QStringList lines = s.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.size() > lastLines) lines = lines.mid(lines.size() - lastLines);
    return lines.join(QLatin1Char('\n'));
}

} // namespace

// ---- freeze watchdog: the UI thread beats every 500 ms; a gap over the threshold is a freeze ----

class Diagnostics::Watchdog {
  public:
    explicit Watchdog(Diagnostics* d) : d_(d) {
        beat_ = nowMs();
        timer_ = new QTimer(d);
        timer_->setInterval(500);
        QObject::connect(timer_, &QTimer::timeout, d, [this] { beat_ = nowMs(); });
        timer_->start();
        thread_ = std::thread([this] { run(); });
    }
    ~Watchdog() {
        {
            std::lock_guard<std::mutex> l(m_);
            stop_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

  private:
    void run() {
        bool frozen = false;
        int64_t frozenSince = 0;
        std::unique_lock<std::mutex> l(m_);
        while (!stop_) {
            cv_.wait_for(l, std::chrono::milliseconds(1000));
            if (stop_) break;
            const int64_t gap = nowMs() - beat_.load();
            if (!frozen && gap > d_->freezeMs_) {
                frozen = true;
                frozenSince = beat_.load();
                Diagnostics::log(QStringLiteral("freeze"),
                                 QStringLiteral("The window has not responded for %1 s").arg(gap / 1000));
            } else if (frozen && gap < 1000) {
                frozen = false;
                Diagnostics::log(QStringLiteral("freeze"),
                                 QStringLiteral("The window responded again after %1 s")
                                     .arg((nowMs() - frozenSince) / 1000));
            }
        }
    }
    Diagnostics* d_;
    QTimer* timer_ = nullptr;
    std::atomic<int64_t> beat_{0};
    std::thread thread_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stop_ = false;
};

Diagnostics::Diagnostics(const QString& dir) : logDir_(dir) {}

Diagnostics::~Diagnostics() {
    delete watchdog_;
    if (gInstance == this) gInstance = nullptr;
}

Diagnostics* Diagnostics::instance() {
    return gInstance;
}

Diagnostics* Diagnostics::install(const QString& dataDir) {
    if (gInstance) return gInstance;
    const QString dir = QDir(dataDir).filePath(QStringLiteral("logs"));
    QDir().mkpath(dir);
    auto* d = new Diagnostics(dir);
    gInstance = d;
    {
        std::lock_guard<std::mutex> lock(gLogMutex);
        gLogPath = QDir(dir).filePath(QStringLiteral("framekeeper.log"));
    }
    const QString version = QCoreApplication::applicationVersion();
    // crash handler: the path and header are fixed now, so the handler only writes bytes
    const QByteArray crashPath =
        QDir::toNativeSeparators(QDir(dir).filePath(QStringLiteral("last-crash.txt"))).toLocal8Bit();
    std::snprintf(gCrashPath, sizeof gCrashPath, "%s", crashPath.constData());
    const QByteArray header =
        QStringLiteral("FrameKeeper %1 on %2 (%3), session started %4\n")
            .arg(version, QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(),
                 QDateTime::currentDateTime().toString(Qt::ISODate))
            .toUtf8();
    std::snprintf(gCrashHeader, sizeof gCrashHeader, "%s", header.constData());
    installCrashHandlers();
    gPreviousHandler = qInstallMessageHandler(messageHandler);

    log(QStringLiteral("info"),
        QStringLiteral("Session start: FrameKeeper %1, %2 (%3), Qt %4")
            .arg(version, QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(),
                 QString::fromLatin1(qVersion())));
    d->watchdog_ = new Watchdog(d);
    return d;
}

void Diagnostics::beginSession() {
    if (session_) return;
    // #125: a QLockFile holds the owner's pid and program name. Left behind by a process that is gone = the
    // last session did not end normally; held by a running FrameKeeper = a second window, which neither
    // reports an abnormal end nor takes the lock over. Never stale by age: a session may run for days.
    const QString lockPath = QDir(logDir_).filePath(QStringLiteral("session.lock"));
    const bool leftBehind = QFileInfo::exists(lockPath);
    qint64 pid = 0;
    QString host, appName;
    const bool hasInfo = leftBehind && QLockFile(lockPath).getLockInfo(&pid, &host, &appName);
    // an unreadable lock (empty, or the plain text of builds before #125) has no owner to ask: it is a
    // session that did not end, and is replaced; QLockFile would take it for a live owner forever
    if (leftBehind && !hasInfo) QFile::remove(lockPath);
    auto lock = std::make_unique<QLockFile>(lockPath);
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0)) {
        log(QStringLiteral("info"),
            QStringLiteral("Another FrameKeeper is running (pid %1): this session does not track its end")
                .arg(pid));
        return;
    }
    session_ = std::move(lock);
    if (leftBehind) {
        previousAbnormal_ = true;
        previousSessionInfo_ = hasInfo ? QStringLiteral("pid %1 on %2").arg(pid).arg(host)
                                       : QStringLiteral("an older lock file");
        log(QStringLiteral("warning"),
            QStringLiteral("The previous session did not end normally (%1)").arg(previousSessionInfo_));
    }
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { endSession(); });
}

void Diagnostics::endSession() {
    if (!session_) return;
    log(QStringLiteral("info"), QStringLiteral("Session end"));
    session_->unlock();
    session_.reset();
}

void Diagnostics::log(const QString& level, const QString& text) {
    writeLine(level, text);
}

QString Diagnostics::report(int lastLines) const {
    QStringList out;
    out << QStringLiteral("FrameKeeper %1").arg(QCoreApplication::applicationVersion());
    out << QStringLiteral("System: %1 (%2, kernel %3), Qt %4, language %5")
               .arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(),
                    QSysInfo::kernelVersion(), QString::fromLatin1(qVersion()),
                    QLocale().uiLanguages().value(0));
    out << QStringLiteral("Report made %1").arg(QDateTime::currentDateTime().toString(Qt::ISODate));
    if (previousAbnormal_)
        out << QStringLiteral("Previous session did not end normally: %1").arg(previousSessionInfo_);
    const QString crashPath = QDir(logDir_).filePath(QStringLiteral("last-crash.txt"));
    if (QFile::exists(crashPath)) {
        out << QString();
        out << QStringLiteral("== Last crash (%1) ==")
                   .arg(QFileInfo(crashPath).lastModified().toString(Qt::ISODate));
        out << readText(crashPath, 60).trimmed();
    }
    out << QString();
    out << QStringLiteral("== Log (last %1 lines) ==").arg(lastLines);
    QString logText;
    {
        std::lock_guard<std::mutex> lock(gLogMutex);
        logText = readText(gLogPath, lastLines);
    }
    out << (logText.isEmpty() ? QStringLiteral("(empty)") : logText);
    return out.join(QLatin1Char('\n'));
}

void Diagnostics::copyReport() const {
    if (auto* cb = QGuiApplication::clipboard()) cb->setText(report());
}

void Diagnostics::openLogFolder() const {
    QDesktopServices::openUrl(QUrl::fromLocalFile(logDir_));
}

} // namespace fkapp
