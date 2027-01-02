#include "moonlightengine.h"

#include "version.h"

#define SDL_MAIN_HANDLED
#include "SDL_compat.h"

#include "backend/computermanager.h"
#include "backend/identitymanager.h"
#include "backend/nvapp.h"
#include "cli/commandlineparser.h"
#include "cli/listapps.h"
#include "cli/pair.h"
#include "cli/quitstream.h"
#include "cli/startstream.h"
#include "path.h"
#include "settings/streamingpreferences.h"
#include "streaming/session.h"

extern "C" {
#include <libavutil/log.h>
}

#include <QApplication>
#include <QAtomicInt>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaType>
#include <QNetworkProxy>
#include <QNetworkProxyFactory>
#include <QThreadPool>
#include <QTime>
#include <QTimer>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <memory>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

// Moonlight's core references this flag from StreamUtils, but its definition
// lived in Moonlight's own main.cpp, which Solstice does not link. The engine
// mode of Solstice provides it instead.
QAtomicInt g_AsyncLoggingEnabled;

namespace {

QElapsedTimer gLogClock;

QString logTime() {
  return QTime::fromMSecsSinceStartOfDay(static_cast<int>(gLogClock.elapsed())).toString();
}

void writeLog(const QString &text) {
  const QByteArray bytes = text.toUtf8();
  fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stderr);
  fflush(stderr);
}

void qtLogHandler(QtMsgType type, const QMessageLogContext &, const QString &msg) {
  const char *kind = "Debug";
  switch (type) {
  case QtDebugMsg: kind = "Debug"; break;
  case QtInfoMsg: kind = "Info"; break;
  case QtWarningMsg: kind = "Warning"; break;
  case QtCriticalMsg: kind = "Critical"; break;
  case QtFatalMsg: kind = "Fatal"; break;
  }
  writeLog(QStringLiteral("%1 - Qt %2: %3\n").arg(logTime(), QLatin1String(kind), msg));
}

void sdlLogHandler(void *, int category, SDL_LogPriority priority, const char *message) {
  const char *kind = "Unknown";
  switch (priority) {
  case SDL_LOG_PRIORITY_VERBOSE: kind = "Verbose"; break;
  case SDL_LOG_PRIORITY_DEBUG: kind = "Debug"; break;
  case SDL_LOG_PRIORITY_INFO: kind = "Info"; break;
  case SDL_LOG_PRIORITY_WARN: kind = "Warn"; break;
  case SDL_LOG_PRIORITY_ERROR: kind = "Error"; break;
  case SDL_LOG_PRIORITY_CRITICAL: kind = "Critical"; break;
  default: break;
  }
  writeLog(QStringLiteral("%1 - SDL %2 (%3): %4\n")
    .arg(logTime(), QLatin1String(kind)).arg(category).arg(QString::fromUtf8(message)));
}

void ffmpegLogHandler(void *ptr, int level, const char *fmt, va_list vl) {
  char line[1024];
  static int printPrefix = 1;
  if ((level & 0xFF) > av_log_get_level()) return;
  const bool prefix = printPrefix != 0;
  av_log_format_line(ptr, level, fmt, vl, line, sizeof(line), &printPrefix);
  if (prefix) writeLog(QStringLiteral("%1 - FFmpeg: %2").arg(logTime(), QString::fromUtf8(line)));
  else writeLog(QString::fromUtf8(line));
}

void emitStatusEvent(const QString &event, const QJsonObject &fields = QJsonObject()) {
  QJsonObject object = fields;
  object.insert(QStringLiteral("event"), event);
  const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact);
  fprintf(stdout, "SOLSTICE_EVENT %s\n", line.constData());
  fflush(stdout);
}

// The parts of Moonlight's startup that do not involve its QML interface:
// logging, file locations, credentials and the SDL hints its stream window
// relies on.
void prepareCommon() {
  gLogClock.start();
  Path::initialize(false);
  av_log_set_callback(ffmpegLogHandler);
#if SDL_VERSION_ATLEAST(3, 0, 0)
  SDL_SetLogOutputFunction(sdlLogHandler, nullptr);
#else
  SDL_LogSetOutputFunction(sdlLogHandler, nullptr);
#endif
  qInstallMessageHandler(qtLogHandler);
  // Moonlight's core expects the local network to be reached directly, not
  // through a system proxy, and delivers NvApp across threads in box art
  // signals.
  QNetworkProxyFactory::setUseSystemConfiguration(false);
  QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));
  qRegisterMetaType<NvApp>("NvApp");
  IdentityManager::get();
}

#ifdef Q_OS_UNIX
int gSignalFds[2];

void handleSignal(int sig) {
  ssize_t ignored = send(gSignalFds[0], &sig, sizeof(sig), 0);
  Q_UNUSED(ignored);
}

int SDLCALL signalHandlerThread(void *) {
  Session *lastSession = nullptr;
  bool requestedQuit = false;
  int sig;
  while (recv(gSignalFds[1], &sig, sizeof(sig), MSG_WAITALL) == sizeof(sig)) {
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Received signal: %d", sig);
    switch (sig) {
    case SIGINT:
    case SIGTERM:
      if (Session *session = Session::get()) {
        if (session == lastSession || requestedQuit) {
          SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Exiting immediately on second signal");
          _exit(1);
        }
        if (sig == SIGTERM) {
          session->setShouldExit();
          requestedQuit = true;
        }
        session->interrupt();
        lastSession = session;
      } else {
        if (requestedQuit) {
          SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Exiting immediately on second signal");
          _exit(1);
        }
        if (QCoreApplication::instance()) QCoreApplication::instance()->quit();
        requestedQuit = true;
      }
      break;
    default:
      break;
    }
  }
  return 0;
}

// Solstice stops a stream with SIGTERM on Unix. Moonlight's own signal handler
// turns that into a clean session stop instead of killing the process mid-frame.
void configureSignalHandlers() {
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, gSignalFds) == -1) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "socketpair() failed: %d", errno);
    return;
  }
  SDL_Thread *thread = SDL_CreateThread(signalHandlerThread, "Signal Handler", nullptr);
  SDL_DetachThread(thread);
  struct sigaction sa = {};
  sa.sa_handler = handleSignal;
  sa.sa_flags = SA_RESTART;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
}
#endif

void prepareSdl() {
  SDL_SetMainReady();
  SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
  SDL_SetHint(SDL_HINT_KMSDRM_REQUIRE_DRM_MASTER, "0");
  SDL_SetHint(SDL_HINT_WINDOWS_USE_D3D9EX, "1");
  SDL_SetHint(SDL_HINT_TIMER_RESOLUTION, "0");
  SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
  SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
  SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SCALING, "0");
  SDL_SetHint(SDL_HINT_AUDIO_DEVICE_APP_NAME, "Solstice");
  SDL_SetHint(SDL_HINT_APP_NAME, "Solstice");
  qputenv("SDL_VIDEO_X11_WMCLASS", "solstice");
  qputenv("SDL_VIDEO_WAYLAND_WMCLASS", "solstice");
  SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_EMULATE_MOUSE_WARP, "0");
  SDL_SetHint(SDL_HINT_VIDEO_X11_FORCE_EGL, "1");
  SDL_SetHint("SDL_INVALID_PARAM_CHECKS", "1");
  SDL_SetHint("SDL_WINDOWS_DETECT_DEVICE_HOTPLUG", "0");
  const QString platform = QGuiApplication::platformName();
  if (platform == QLatin1String("xcb")) {
    qputenv("SDL_VIDEODRIVER", "x11");
  } else if (platform.startsWith(QLatin1String("wayland"))) {
    qputenv("SDL_VIDEODRIVER", "wayland");
  } else if (platform == QLatin1String("eglfs") || platform == QLatin1String("linuxfb")) {
    qputenv("SDL_VIDEODRIVER", "kmsdrm");
  }
  if (SDL_InitSubSystem(SDL_INIT_TIMER) != 0) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_InitSubSystem(SDL_INIT_TIMER) failed: %s", SDL_GetError());
  }
  std::atexit(SDL_Quit);
}

int runStream(const QStringList &arguments, QApplication *app) {
  StreamingPreferences *preferences = StreamingPreferences::get();
  StreamCommandLineParser parser;
  parser.parse(arguments, preferences);
  prepareSdl();
#ifdef Q_OS_UNIX
  configureSignalHandlers();
#endif
  auto manager = std::make_unique<ComputerManager>(preferences);
  auto *launcher = new CliStartStream::Launcher(parser.getHost(), parser.getAppName(), preferences,
                                                parser.isStatusJson(), parser.isControlStdin(), app);
  QObject::connect(launcher, &CliStartStream::Launcher::sessionCreated, app,
                   [app, launcher](const QString &, Session *session) {
    auto errorShown = std::make_shared<bool>(false);
    QObject::connect(session, &Session::displayLaunchError, app, [errorShown](const QString &) {
      *errorShown = true;
    }, Qt::DirectConnection);
    QObject::connect(session, &Session::sessionFinished, app, [app, launcher](int) {
      if (!launcher->isRestarting()) {
        QTimer::singleShot(0, app, [app]() { app->quit(); });
      }
    }, Qt::QueuedConnection);
    QObject::connect(session, &Session::readyForDeletion, session, &QObject::deleteLater, Qt::QueuedConnection);
    QObject::connect(session, &Session::launchWarningsChanged, app, [session]() {
      for (const QString &warning : session->property("launchWarnings").toStringList()) {
        qWarning().noquote() << warning;
      }
    });
    if (!session->initialize(nullptr)) {
      if (!*errorShown) {
        emitStatusEvent(QStringLiteral("error"),
                        QJsonObject{{QStringLiteral("message"), QStringLiteral("The streaming engine could not start the video window.")}});
      }
      QTimer::singleShot(0, app, [app]() { app->exit(1); });
      session->deleteLater();
      return;
    }
    session->start();
  });
  QObject::connect(launcher, &CliStartStream::Launcher::failed, app, [app](const QString &text) {
    emitStatusEvent(QStringLiteral("error"), QJsonObject{{QStringLiteral("message"), text.left(400)}});
    QTimer::singleShot(0, app, [app]() { app->exit(1); });
  }, Qt::QueuedConnection);
  QObject::connect(launcher, &CliStartStream::Launcher::appQuitRequired, app, [launcher](const QString &appName) {
    qInfo().noquote() << QStringLiteral("Closing %1 on the PC before starting the stream").arg(appName);
    QTimer::singleShot(0, launcher, [launcher]() { launcher->quitRunningApp(); });
  }, Qt::QueuedConnection);
  launcher->execute(manager.get());
  const int code = app->exec();
  QThreadPool::globalInstance()->waitForDone(30000);
  return code;
}

int runPair(const QStringList &arguments, QApplication *app) {
  PairCommandLineParser parser;
  parser.parse(arguments);
  StreamingPreferences *preferences = StreamingPreferences::get();
  auto manager = std::make_unique<ComputerManager>(preferences);
  auto *launcher = new CliPair::Launcher(parser.getHost(), parser.getPredefinedPin(), app);
  QObject::connect(launcher, &CliPair::Launcher::success, app, [app]() {
    QTimer::singleShot(0, app, [app]() { app->exit(0); });
  }, Qt::QueuedConnection);
  QObject::connect(launcher, &CliPair::Launcher::failed, app, [app](const QString &text) {
    writeLog(text + QLatin1Char('\n'));
    QTimer::singleShot(0, app, [app]() { app->exit(1); });
  }, Qt::QueuedConnection);
  launcher->execute(manager.get());
  const int code = app->exec();
  QThreadPool::globalInstance()->waitForDone(30000);
  return code;
}

int runList(const QStringList &arguments, QApplication *app) {
  ListCommandLineParser parser;
  parser.parse(arguments);
  StreamingPreferences *preferences = StreamingPreferences::get();
  auto manager = std::make_unique<ComputerManager>(preferences);
  auto *launcher = new CliListApps::Launcher(parser.getHost(), parser, app);
  launcher->execute(manager.get());
  const int code = app->exec();
  QThreadPool::globalInstance()->waitForDone(30000);
  return code;
}

int runQuit(const QStringList &arguments, QApplication *app) {
  QuitCommandLineParser parser;
  parser.parse(arguments);
  StreamingPreferences *preferences = StreamingPreferences::get();
  auto manager = std::make_unique<ComputerManager>(preferences);
  auto *launcher = new CliQuitStream::Launcher(parser.getHost(), app);
  QObject::connect(launcher, &CliQuitStream::Launcher::quittingApp, app, []() {
    qInfo() << "Asking the PC to close its running game";
  }, Qt::QueuedConnection);
  QObject::connect(launcher, &CliQuitStream::Launcher::failed, app, [app](const QString &text) {
    writeLog(text + QLatin1Char('\n'));
    QTimer::singleShot(0, app, [app]() { app->exit(1); });
  }, Qt::QueuedConnection);
  launcher->execute(manager.get());
  const int code = app->exec();
  QThreadPool::globalInstance()->waitForDone(30000);
  return code;
}

} // namespace

bool isMoonlightEngineArgs(const QStringList &arguments) {
  return arguments.contains(QStringLiteral("--solstice-moonlight-engine"));
}

int runMoonlightEngine(const QStringList &arguments) {
  auto *app = qobject_cast<QApplication *>(QCoreApplication::instance());
  if (!app) return 2;
  const int flag = arguments.indexOf(QStringLiteral("--solstice-moonlight-engine"));
  if (flag < 0 || flag + 1 >= arguments.size()) {
    writeLog(QStringLiteral("Solstice engine: no action given.\n"));
    return 2;
  }
  const QString action = arguments.at(flag + 1).toLower();
  QStringList moonArgs;
  moonArgs << arguments.at(0);
  for (int i = flag + 1; i < arguments.size(); ++i) moonArgs << arguments.at(i);
  QCoreApplication::setApplicationVersion(QStringLiteral(SOLSTICE_MOONLIGHT_VERSION));
  prepareCommon();
  if (action == QLatin1String("stream")) return runStream(moonArgs, app);
  if (action == QLatin1String("pair")) return runPair(moonArgs, app);
  if (action == QLatin1String("list")) return runList(moonArgs, app);
  if (action == QLatin1String("quit")) return runQuit(moonArgs, app);
  writeLog(QStringLiteral("Solstice engine: unknown action %1.\n").arg(action));
  return 2;
}
