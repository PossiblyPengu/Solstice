#include "config.h"
#include "controller.h"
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
#include <QTimer>
#include <QWidget>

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

  ControllerWatcher controller;
  QObject::connect(&controller, &ControllerWatcher::pressed, &window, &MainWindow::controllerPress);
  controller.start();
  return app.exec();
}
