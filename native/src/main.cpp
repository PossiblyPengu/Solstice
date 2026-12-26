#include "config.h"
#include "engine.h"
#include "host.h"
#include "hotkeys.h"
#include "mainwindow.h"
#include "version.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QKeyEvent>
#include <QTimer>
#include <QWidget>

#ifdef Q_OS_LINUX
#include <SDL.h>
#endif

namespace {
int selfTest() {
  StreamOptions options;
  options.address = QStringLiteral("192.168.1.20");
  options.appName = QStringLiteral("Hades");
  options.hasPreset = true;
  options.preset = Preset{QStringLiteral("1280x800"), 60, 15000, QStringLiteral("HEVC"), false};
  options.input.swapButtons = true;
  options.input.captureSystemKeys = QStringLiteral("never");
  options.input.absoluteMouse = true;
  const QStringList args = Engine::streamArgs(options);
  const QStringList expected = {
    QStringLiteral("stream"), QStringLiteral("--no-quit-after"), QStringLiteral("--game-optimization"),
    QStringLiteral("192.168.1.20"), QStringLiteral("Hades"),
    QStringLiteral("--resolution"), QStringLiteral("1280x800"), QStringLiteral("--fps"), QStringLiteral("60"),
    QStringLiteral("--bitrate"), QStringLiteral("15000"), QStringLiteral("--video-codec"), QStringLiteral("HEVC"),
    QStringLiteral("--no-hdr"), QStringLiteral("--swap-gamepad-buttons"), QStringLiteral("--capture-system-keys"),
    QStringLiteral("never"), QStringLiteral("--absolute-mouse"),
  };
  if (args != expected) {
    qCritical() << "stream args mismatch" << args;
    return 1;
  }
  const Preset preset = Preset::fromJson(QJsonObject{{QStringLiteral("resolution"), QStringLiteral("1600x900")},
                                                     {QStringLiteral("fps"), 45}}, Preset{});
  if (preset.resolution != QLatin1String("1600x900") || preset.fps != 45) {
    qCritical() << "preset parsing failed";
    return 1;
  }
  qInfo() << "self-test passed";
  return 0;
}

#ifdef Q_OS_LINUX
void sendKey(QWidget *target, int key) {
  if (!target) return;
  QWidget *focus = QApplication::focusWidget();
  if (!focus || !focus->isVisible()) focus = target;
  QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
  QCoreApplication::sendEvent(focus, &press);
  QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
  QCoreApplication::sendEvent(focus, &release);
}
#endif
} // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  app.setApplicationName(QStringLiteral("Solstice"));
  app.setOrganizationName(QStringLiteral("PossiblyPengu"));
  app.setApplicationDisplayName(QStringLiteral("Solstice"));
  const QStringList arguments = QCoreApplication::arguments();
  if (arguments.contains(QStringLiteral("--self-test"))) {
    return selfTest();
  }
  if (arguments.contains(QStringLiteral("--version"))) {
    qInfo().noquote() << QStringLiteral("Solstice %1").arg(QString::fromLatin1(SOLSTICE_VERSION));
    return 0;
  }
  const bool smoke = arguments.contains(QStringLiteral("--smoke-test"));
  if (smoke) {
    const QString root = QDir::tempPath() + QStringLiteral("/solstice-smoke-config");
    QDir(root).removeRecursively();
    qputenv("XDG_CONFIG_HOME", root.toUtf8());
  }

  Config config;
  Engine engine;
  HostManager host;
  GlobalHotkeys hotkeys;
  MainWindow window(&config, &engine, &host, &hotkeys);
  hotkeys.bind(QStringLiteral("overlay"), [&window]() { window.toggleOverlay(); });
  hotkeys.bind(QStringLiteral("stats"), [&window]() { window.toggleStats(); });
  const bool hidden = arguments.contains(QStringLiteral("--hidden"));
  if (smoke || hidden) {
    if (smoke) window.show();
  } else {
    window.show();
  }
  if (smoke) {
    QTimer::singleShot(600, &app, &QCoreApplication::quit);
  } else {
    window.handleStartupArgs(arguments);
    QTimer::singleShot(800, &window, &MainWindow::startHostingOnLaunch);
  }

#ifdef Q_OS_LINUX
  if (SDL_Init(SDL_INIT_GAMECONTROLLER) == 0) {
    auto *controller = new QTimer(&app);
    controller->setInterval(16);
    QObject::connect(controller, &QTimer::timeout, &app, [&window]() {
      SDL_Event event;
      while (SDL_PollEvent(&event)) {
        if (event.type == SDL_CONTROLLERDEVICEADDED) {
          SDL_GameControllerOpen(event.cdevice.which);
        } else if (event.type == SDL_CONTROLLERBUTTONDOWN) {
          int key = 0;
          switch (event.cbutton.button) {
          case SDL_CONTROLLER_BUTTON_A: key = Qt::Key_Return; break;
          case SDL_CONTROLLER_BUTTON_B: key = Qt::Key_Escape; break;
          case SDL_CONTROLLER_BUTTON_DPAD_UP: key = Qt::Key_Up; break;
          case SDL_CONTROLLER_BUTTON_DPAD_DOWN: key = Qt::Key_Down; break;
          case SDL_CONTROLLER_BUTTON_DPAD_LEFT: key = Qt::Key_Left; break;
          case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: key = Qt::Key_Right; break;
          case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: key = Qt::Key_Tab; break;
          case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: key = Qt::Key_Backtab; break;
          case SDL_CONTROLLER_BUTTON_START: key = Qt::Key_Escape; break;
          default: break;
          }
          if (key) {
            QWidget *target = QApplication::activeWindow();
            sendKey(target ? target : &window, key);
          }
        }
      }
    });
    controller->start();
  }
#endif
  return app.exec();
}
