#include "config.h"
#include "engine.h"
#include "host.h"
#include "hotkeys.h"
#include "mainwindow.h"
#include "moonconfig.h"
#include "theme.h"
#include "version.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <memory>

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
  // Moonlight's own settings file keeps each value quoted: what Solstice
  // writes into it has to read back the same, escapes and all.
  const QByteArray certificate = "-----BEGIN CERTIFICATE-----\nQUJD\n-----END CERTIFICATE-----\n";
  if (MoonConfig::decode(MoonConfig::encodeBytes(certificate)) != certificate) {
    qCritical() << "engine settings encoding failed";
    return 1;
  }
  const QByteArray tricky = QByteArray("A \"quoted\" \\ value\nline two");
  if (MoonConfig::decode(MoonConfig::encode(tricky)) != tricky) {
    qCritical() << "engine settings quoting failed";
    return 1;
  }
  qInfo() << "self-test passed";
  return 0;
}
} // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  app.setApplicationName(QStringLiteral("Solstice"));
  app.setOrganizationName(QStringLiteral("PossiblyPengu"));
  app.setApplicationDisplayName(QStringLiteral("Solstice"));
  Theme::apply(&app);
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
    auto moved = std::make_shared<QElapsedTimer>();
    moved->start();
    QObject::connect(controller, &QTimer::timeout, &app, [&window, moved]() {
      SDL_Event event;
      while (SDL_PollEvent(&event)) {
        auto send = [&window](const char *name) { window.controllerPress(QString::fromLatin1(name)); };
        if (event.type == SDL_CONTROLLERDEVICEADDED) {
          SDL_GameControllerOpen(event.cdevice.which);
        } else if (event.type == SDL_CONTROLLERBUTTONDOWN) {
          switch (event.cbutton.button) {
          case SDL_CONTROLLER_BUTTON_A: send("a"); break;
          case SDL_CONTROLLER_BUTTON_B: send("b"); break;
          case SDL_CONTROLLER_BUTTON_X: send("x"); break;
          case SDL_CONTROLLER_BUTTON_Y: send("y"); break;
          case SDL_CONTROLLER_BUTTON_DPAD_UP: send("up"); break;
          case SDL_CONTROLLER_BUTTON_DPAD_DOWN: send("down"); break;
          case SDL_CONTROLLER_BUTTON_DPAD_LEFT: send("left"); break;
          case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: send("right"); break;
          case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: send("l1"); break;
          case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: send("r1"); break;
          case SDL_CONTROLLER_BUTTON_START: send("start"); break;
          case SDL_CONTROLLER_BUTTON_BACK: send("select"); break;
          default: break;
          }
        } else if (event.type == SDL_CONTROLLERAXISMOTION) {
          const int value = event.caxis.value;
          const char *direction = nullptr;
          if (event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX || event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
            if (moved->elapsed() < 260) continue;
            if (event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
              if (value > 16000) direction = "right";
              else if (value < -16000) direction = "left";
            } else {
              if (value > 16000) direction = "down";
              else if (value < -16000) direction = "up";
            }
          } else if (event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT && value > 12000) {
            if (moved->elapsed() >= 420) direction = "l2";
          } else if (event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT && value > 12000) {
            if (moved->elapsed() >= 420) direction = "r2";
          }
          if (direction) {
            moved->restart();
            window.controllerPress(QString::fromLatin1(direction));
          }
        }
      }
    });
    controller->start();
  }
#endif
  return app.exec();
}
