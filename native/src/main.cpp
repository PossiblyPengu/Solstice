#include "battery.h"
#include "config.h"
#include "controller.h"
#include "engine.h"
#include "host.h"
#include "hotkeys.h"
#include "mainwindow.h"
#include "moonlightengine.h"
#include "moonconfig.h"
#include "overlay.h"
#include "streamlog.h"
#include "streamwatch.h"
#include "tests.h"
#include "theme.h"
#include "version.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QTimer>
#include <QWidget>
#include <cstdio>
#include <memory>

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
  options.statusEvents = true;
  options.videoRenderer = QStringLiteral("vulkan");
  const QStringList args = Engine::streamArgs(options);
  const QStringList expected = {
    QStringLiteral("stream"), QStringLiteral("--no-quit-after"), QStringLiteral("--game-optimization"),
    QStringLiteral("192.168.1.20"), QStringLiteral("Hades"),
    QStringLiteral("--resolution"), QStringLiteral("1280x800"), QStringLiteral("--fps"), QStringLiteral("60"),
    QStringLiteral("--bitrate"), QStringLiteral("15000"), QStringLiteral("--video-codec"), QStringLiteral("HEVC"),
    QStringLiteral("--no-hdr"), QStringLiteral("--swap-gamepad-buttons"), QStringLiteral("--capture-system-keys"),
    QStringLiteral("never"), QStringLiteral("--absolute-mouse"),
    QStringLiteral("--status-json"), QStringLiteral("--control-stdin"), QStringLiteral("--no-yuv444"), QStringLiteral("--no-frame-pacing"),
    QStringLiteral("--audio-config"), QStringLiteral("stereo"), QStringLiteral("--video-decoder"), QStringLiteral("auto"),
    QStringLiteral("--renderer"), QStringLiteral("vulkan"),
    QStringLiteral("--no-reverse-scroll-direction"), QStringLiteral("--keep-awake"), QStringLiteral("--multi-controller"),
    QStringLiteral("--no-mute-on-focus-loss"), QStringLiteral("--no-background-gamepad"),
    QStringLiteral("--no-touchscreen-trackpad"),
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
  if (formatStreamTime(-5) != QLatin1String("0:00")
      || formatStreamTime(59) != QLatin1String("0:59")
      || formatStreamTime(3599) != QLatin1String("59:59")
      || formatStreamTime(3661) != QLatin1String("1:01:01")) {
    qCritical() << "stream timer formatting failed";
    return 1;
  }
  const QString logRoot = QDir::tempPath() + QStringLiteral("/solstice-streamlog-test");
  QDir(logRoot).removeRecursively();
  qputenv("XDG_CONFIG_HOME", QDir(logRoot).filePath(QStringLiteral("config")).toUtf8());
  qputenv("APPDATA", QDir(logRoot).filePath(QStringLiteral("appdata")).toUtf8());
  StreamLog::begin();
  if (!StreamLog::exists() || !StreamLog::read().isEmpty() || !StreamLog::endReason().isEmpty()) {
    qCritical() << "stream log did not start fresh";
    return 1;
  }
  StreamLog::append(QByteArrayLiteral("first line\nsecond line\n"));
  if (StreamLog::read() != QStringLiteral("first line\nsecond line\n")) {
    qCritical() << "stream log did not keep engine output";
    return 1;
  }
  StreamLog::finish(QStringLiteral("The streaming engine exited with code 1."));
  if (StreamLog::endReason() != QStringLiteral("The streaming engine exited with code 1.")) {
    qCritical() << "stream log did not keep the end reason";
    return 1;
  }
  StreamLog::begin();
  if (!StreamLog::read().isEmpty() || !StreamLog::endReason().isEmpty()) {
    qCritical() << "stream log did not reset for a new stream";
    return 1;
  }
  StreamLog::append(QByteArray(static_cast<int>(StreamLog::MaxBytes), 'a') + QByteArrayLiteral("\ntail line\n"));
  if (QFileInfo(StreamLog::path()).size() > StreamLog::MaxBytes
      || !StreamLog::read().endsWith(QStringLiteral("tail line\n"))) {
    qCritical() << "stream log exceeded its size limit";
    return 1;
  }
  QDir(logRoot).removeRecursively();
  const QString batteryRoot = QDir::tempPath() + QStringLiteral("/solstice-battery-test");
  QDir(batteryRoot).removeRecursively();
  auto writeBattery = [](const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write(data);
  };
  writeBattery(batteryRoot + QStringLiteral("/AC/type"), "Mains\n");
  BatteryReading reading = Battery::readDirectory(batteryRoot);
  if (reading.present || !reading.valid) {
    qCritical() << "a machine without a battery should have no reading";
    return 1;
  }
  writeBattery(batteryRoot + QStringLiteral("/BAT0/type"), "Battery\n");
  reading = Battery::readDirectory(batteryRoot);
  if (!reading.present || reading.valid) {
    qCritical() << "an unreadable battery should say the read failed";
    return 1;
  }
  writeBattery(batteryRoot + QStringLiteral("/BAT0/capacity"), "76\n");
  writeBattery(batteryRoot + QStringLiteral("/BAT0/status"), "Charging\n");
  reading = Battery::readDirectory(batteryRoot);
  if (!reading.present || !reading.valid || reading.percent != 76 || !reading.charging) {
    qCritical() << "battery capacity reading failed";
    return 1;
  }
  writeBattery(batteryRoot + QStringLiteral("/BAT0/status"), "Discharging\n");
  reading = Battery::readDirectory(batteryRoot);
  if (!reading.valid || reading.percent != 76 || reading.charging) {
    qCritical() << "battery charging state reading failed";
    return 1;
  }
  QFile::remove(batteryRoot + QStringLiteral("/BAT0/capacity"));
  writeBattery(batteryRoot + QStringLiteral("/BAT0/energy_now"), "300\n");
  writeBattery(batteryRoot + QStringLiteral("/BAT0/energy_full"), "1000\n");
  reading = Battery::readDirectory(batteryRoot);
  if (!reading.valid || reading.percent != 30) {
    qCritical() << "battery energy reading failed";
    return 1;
  }
  if (Battery::summary(76, false) != QLatin1String("76%")
      || Battery::summary(76, true) != QLatin1String("76%, charging")) {
    qCritical() << "battery summary formatting failed";
    return 1;
  }
#ifdef Q_OS_LINUX
  qputenv("SOLSTICE_POWER_SUPPLY_DIR", batteryRoot.toUtf8());
  BatteryMonitor monitor;
  int batteryChanges = 0;
  int batteryPercent = 0;
  QObject::connect(&monitor, &BatteryMonitor::changed, [&](bool present, int percent, bool) {
    if (!present) return;
    batteryChanges += 1;
    batteryPercent = percent;
  });
  monitor.refresh();
  QFile::remove(batteryRoot + QStringLiteral("/BAT0/energy_now"));
  QFile::remove(batteryRoot + QStringLiteral("/BAT0/energy_full"));
  monitor.refresh();
  if (batteryChanges != 1 || batteryPercent != 30) {
    qCritical() << "battery monitor dropped its last reading";
    return 1;
  }
  writeBattery(batteryRoot + QStringLiteral("/BAT0/capacity"), "50\n");
  monitor.refresh();
  if (batteryChanges != 2 || batteryPercent != 50) {
    qCritical() << "battery monitor did not pick up a new reading";
    return 1;
  }
  qunsetenv("SOLSTICE_POWER_SUPPLY_DIR");
#endif
  QDir(batteryRoot).removeRecursively();
  {
    StreamWatch watch;
    auto at = [&watch](qint64 ms, bool hasLoss, double loss, bool hasMs, double rtt) {
      return watch.feed(1000000 + ms, hasLoss, loss, hasMs, rtt);
    };
    // Above the loss limit for under five seconds, then good: no warning.
    if (at(0, true, 2.5, true, 20) || at(4000, true, 2.5, true, 20) || at(5000, true, 0.2, true, 20)) {
      qCritical() << "connection watch warned before five poor seconds";
      return 1;
    }
    // Slow for five seconds warns once, and stays quiet while poor.
    for (qint64 ms : {6000, 9000, 10999}) {
      if (at(ms, true, 0.2, true, 90)) {
        qCritical() << "connection watch warned before five slow seconds";
        return 1;
      }
    }
    if (!at(11000, true, 0.2, true, 90)) {
      qCritical() << "connection watch did not warn after five slow seconds";
      return 1;
    }
    if (at(12000, true, 0.2, true, 90) || at(13000, true, 0.2, true, 90)) {
      qCritical() << "connection watch warned twice for one poor stretch";
      return 1;
    }
    // Good values re-arm it only after ten seconds, and then a new poor
    // stretch of five seconds warns again.
    for (qint64 ms : {14000, 23999}) {
      if (at(ms, true, 0.2, true, 20)) {
        qCritical() << "connection watch warned while values were good";
        return 1;
      }
    }
    if (at(24000, true, 0.2, true, 20) || at(25000, true, 2.1, true, 20) || at(29999, true, 2.1, true, 20)) {
      qCritical() << "connection watch warned again too soon";
      return 1;
    }
    if (!at(30000, true, 2.1, true, 20)) {
      qCritical() << "connection watch did not warn again after ten good seconds";
      return 1;
    }
    // A reset drops the stretch in progress, as a reconnect does.
    watch.reset();
    if (at(31000, true, 5.0, true, 200) || at(35000, true, 5.0, true, 200)) {
      qCritical() << "connection watch warned before five poor seconds after a reset";
      return 1;
    }
    if (!at(36000, true, 5.0, true, 200)) {
      qCritical() << "connection watch did not warn after a reset";
      return 1;
    }
    // A missing RTT is not evidence of recovery, even with low loss.
    if (at(37000, true, 0, false, 0) || at(47000, true, 0, false, 0)
        || at(48000, true, 3, true, 20) || at(53000, true, 3, true, 20)) {
      qCritical() << "connection watch rearmed without both readings";
      return 1;
    }
    // Exactly at the limits is good, and nothing reported is never poor.
    watch.reset();
    if (at(40000, true, 2.0, true, 80) || at(46000, true, 2.0, true, 80)
        || at(53000, false, 99.0, false, 999.0)) {
      qCritical() << "connection watch warned on good or missing values";
      return 1;
    }
  }
  Theme::setLook(QStringLiteral("dusk"));
  if (!Theme::isDusk() || Theme::Ground.name() != QLatin1String("#1f1d2e")
      || !Theme::resolveColors(QStringLiteral("color: @accent;")).contains(Theme::Accent.name())) {
    qCritical() << "dusk colour scheme failed";
    return 1;
  }
  Theme::setLook(QStringLiteral("cloud"));
  if (Theme::isDusk() || Theme::Ground.name() != QLatin1String("#f4eff8")) {
    qCritical() << "cloud colour scheme failed";
    return 1;
  }
  qInfo() << "self-test passed";
  return 0;
}

void writeFile(const QString &path, const QByteArray &data) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
  file.write(data);
}

// A configuration and host engine for the UI test, made beside the run: a
// saved PC with a few games, and a host engine that looks installed and
// running on every platform so the host pages are built as on Windows.
void prepareUiTest() {
  const QString root = QDir::tempPath() + QStringLiteral("/solstice-ui-test");
  QDir(root).removeRecursively();
  const QString config = root + QStringLiteral("/config");
  const QString appdata = root + QStringLiteral("/appdata");
  const QString local = root + QStringLiteral("/local");
  qputenv("XDG_CONFIG_HOME", config.toUtf8());
  qputenv("APPDATA", appdata.toUtf8());
  qputenv("LOCALAPPDATA", local.toUtf8());

  const QJsonObject host{{QStringLiteral("id"), QStringLiteral("h1")},
                         {QStringLiteral("name"), QStringLiteral("Living room PC")},
                         {QStringLiteral("address"), QStringLiteral("127.0.0.1")},
                         {QStringLiteral("mac"), QStringLiteral("AA:BB:CC:DD:EE:FF")},
                         {QStringLiteral("uid"), QStringLiteral("u1")},
                         {QStringLiteral("app"), QStringLiteral("Hades")}};
  const QJsonObject saved{
    {QStringLiteral("hosts"), QJsonArray{host}},
    {QStringLiteral("hostId"), QStringLiteral("h1")},
    {QStringLiteral("role"), QStringLiteral("host")},
    {QStringLiteral("games"), QJsonObject{{QStringLiteral("h1"), QJsonArray{QStringLiteral("Hades"), QStringLiteral("Celeste"), QStringLiteral("Hollow Knight")}}}},
    {QStringLiteral("pins"), QJsonObject{{QStringLiteral("h1"), QJsonArray{QStringLiteral("Celeste")}}}},
    {QStringLiteral("gamePresets"), QJsonObject{{QStringLiteral("h1"), QJsonObject{{QStringLiteral("Hades"), QStringLiteral("docked")}}}}},
  };
  const QByteArray savedJson = QJsonDocument(saved).toJson(QJsonDocument::Indented);
  writeFile(config + QStringLiteral("/Solstice/solstice.json"), savedJson);
  writeFile(appdata + QStringLiteral("/Solstice/solstice.json"), savedJson);

  const QJsonObject hostSettings{
    {QStringLiteral("credentials"), QJsonObject{{QStringLiteral("username"), QStringLiteral("solstice")},
                                                {QStringLiteral("password"), QStringLiteral("secret")}}},
    {QStringLiteral("trusted"), QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("Deck")},
                                                       {QStringLiteral("address"), QStringLiteral("192.168.1.50")}}}},
  };
  const QByteArray hostSettingsJson = QJsonDocument(hostSettings).toJson(QJsonDocument::Indented);
  writeFile(config + QStringLiteral("/Solstice/solstice-host.json"), hostSettingsJson);
  writeFile(appdata + QStringLiteral("/Solstice/solstice-host.json"), hostSettingsJson);

  const QByteArray streamLog = "test engine output\n";
  const QByteArray streamReason = QJsonDocument(QJsonObject{
    {QStringLiteral("reason"), QStringLiteral("The streaming engine exited with code 1.")}}).toJson(QJsonDocument::Compact);
  writeFile(config + QStringLiteral("/Solstice/last-stream.log"), streamLog);
  writeFile(appdata + QStringLiteral("/Solstice/last-stream.log"), streamLog);
  writeFile(config + QStringLiteral("/Solstice/last-stream.json"), streamReason);
  writeFile(appdata + QStringLiteral("/Solstice/last-stream.json"), streamReason);

  const QString engine = root + QStringLiteral("/host");
  QDir().mkpath(engine + QStringLiteral("/config"));
  writeFile(engine + QStringLiteral("/version.txt"), "test\n");
  writeFile(engine + QStringLiteral("/solstice-host.exe"), "");
  writeFile(engine + QStringLiteral("/config/sunshine.conf"), "gamepad = auto\n");
  writeFile(engine + QStringLiteral("/config/apps.json"),
            QJsonDocument(QJsonObject{{QStringLiteral("apps"), QJsonArray{
              QJsonObject{{QStringLiteral("name"), QStringLiteral("Hades")}, {QStringLiteral("solstice-id"), QStringLiteral("steam:1")}},
              QJsonObject{{QStringLiteral("name"), QStringLiteral("Celeste")}, {QStringLiteral("solstice-id"), QStringLiteral("steam:2")}},
            }}}).toJson(QJsonDocument::Compact));
  writeFile(engine + QStringLiteral("/config/sunshine_state.json"),
            QJsonDocument(QJsonObject{{QStringLiteral("root"), QJsonObject{{QStringLiteral("named_devices"), QJsonArray{
              QJsonObject{{QStringLiteral("uuid"), QStringLiteral("u1")}, {QStringLiteral("name"), QStringLiteral("Deck")}},
            }}}}}).toJson(QJsonDocument::Compact));
  qputenv("SOLSTICE_HOST_TEST", "1");
  qputenv("SOLSTICE_HOST_DIR", engine.toUtf8());
  qputenv("SOLSTICE_HOST_STATE", "running");
  const QString powerSupply = root + QStringLiteral("/power_supply");
  writeFile(powerSupply + QStringLiteral("/BAT1/type"), "Battery\n");
  writeFile(powerSupply + QStringLiteral("/BAT1/capacity"), "76\n");
  writeFile(powerSupply + QStringLiteral("/BAT1/status"), "Charging\n");
  qputenv("SOLSTICE_POWER_SUPPLY_DIR", powerSupply.toUtf8());
  const QString version = QString::fromLatin1(SOLSTICE_VERSION);
  const QJsonObject testRelease{
    {QStringLiteral("tag_name"), QStringLiteral("v%1").arg(version)},
    {QStringLiteral("html_url"), QStringLiteral("https://github.com/PossiblyPengu/Solstice/releases/tag/v%1").arg(version)},
    {QStringLiteral("body"), QStringLiteral("## Fixed\n\n- The library remembers each game's cover.\n- The stream overlay shows the battery.")},
  };
  qputenv("SOLSTICE_UPDATE_TEST", QJsonDocument(testRelease).toJson(QJsonDocument::Compact));
}

void uiTestLog(QtMsgType, const QMessageLogContext &, const QString &message) {
  QFile file(QDir::tempPath() + QStringLiteral("/solstice-ui-test.log"));
  if (file.open(QIODevice::Append | QIODevice::Text)) file.write(message.toUtf8() + '\n');
  fprintf(stderr, "%s\n", message.toUtf8().constData());
  fflush(stderr);
}

// Steps through the window's screens and writes a picture of each to the
// folder given after --shots, so the layout can be looked at without a screen.
void runShotTest(MainWindow &window, QApplication &app, const QString &folder) {
  QDir().mkpath(folder);
  auto *step = new QTimer(&app);
  step->setInterval(400);
  auto index = std::make_shared<int>(0);
  const QList<QPair<QString, QString>> script = {
    {QStringLiteral("wait"), QStringLiteral("host-overview")},
    {QStringLiteral("tab"), QStringLiteral("Games")},
    {QStringLiteral("wait"), QStringLiteral("library")},
    {QStringLiteral("tab"), QStringLiteral("PCs")},
    {QStringLiteral("wait"), QStringLiteral("pcs")},
    {QStringLiteral("tab"), QStringLiteral("Settings")},
    {QStringLiteral("wait"), QStringLiteral("settings-quality")},
    {QStringLiteral("pane"), QStringLiteral("Controls")},
    {QStringLiteral("wait"), QStringLiteral("settings-controls")},
    {QStringLiteral("pane"), QStringLiteral("Look and feel")},
    {QStringLiteral("wait"), QStringLiteral("settings-look")},
    {QStringLiteral("pane"), QStringLiteral("While streaming")},
    {QStringLiteral("wait"), QStringLiteral("settings-stream")},
    {QStringLiteral("pane"), QStringLiteral("Backup")},
    {QStringLiteral("wait"), QStringLiteral("settings-backup")},
    {QStringLiteral("pane"), QStringLiteral("Updates")},
    {QStringLiteral("wait"), QStringLiteral("settings-updates")},
    {QStringLiteral("pane"), QStringLiteral("Diagnostics")},
    {QStringLiteral("wait"), QStringLiteral("settings-diagnostics")},
    {QStringLiteral("tab"), QStringLiteral("This PC")},
    {QStringLiteral("wait"), QStringLiteral("host-overview")},
    {QStringLiteral("subtab"), QStringLiteral("Games")},
    {QStringLiteral("wait"), QStringLiteral("host-games")},
    {QStringLiteral("subtab"), QStringLiteral("Devices")},
    {QStringLiteral("wait"), QStringLiteral("host-devices")},
    {QStringLiteral("subtab"), QStringLiteral("Settings")},
    {QStringLiteral("wait"), QStringLiteral("host-settings")},
    {QStringLiteral("tab"), QStringLiteral("Games")},
    {QStringLiteral("wait"), QStringLiteral("library")},
    {QStringLiteral("open"), QStringLiteral("Hades")},
    {QStringLiteral("wait"), QStringLiteral("detail")},
    {QStringLiteral("press"), QStringLiteral("down")},
    {QStringLiteral("wait"), QStringLiteral("detail-controller")},
    {QStringLiteral("press"), QStringLiteral("start")},
    {QStringLiteral("wait"), QStringLiteral("controller-guide")},
    {QStringLiteral("press"), QStringLiteral("b")},
    {QStringLiteral("option"), QStringLiteral("Quality: Docked")},
    {QStringLiteral("wait"), QStringLiteral("sheet-quality")},
    {QStringLiteral("press"), QStringLiteral("b")},
  };
  auto snap = [&](const QString &name) {
    QWidget *front = QApplication::activeModalWidget();
    if (!front || !front->isVisible()) {
      for (QWidget *top : QApplication::topLevelWidgets()) {
        if (top && top->isVisible() && dynamic_cast<Theme::Sheet *>(top)) { front = top; break; }
      }
    }
    QPixmap shot;
    if (front && front->isVisible()) {
      // The window grab leaves the sheet out: take the whole screen, which
      // shows the dimmed app behind the sheet as it really appears.
      if (QScreen *screen = QGuiApplication::primaryScreen()) shot = screen->grabWindow(0);
      if (shot.isNull()) {
        shot = window.grab();
        const QPixmap layer = front->grab();
        if (!layer.isNull()) {
          QPainter painter(&shot);
          painter.drawPixmap(front->mapToGlobal(QPoint(0, 0)) - window.mapToGlobal(QPoint(0, 0)), layer);
        }
      }
    }
    if (shot.isNull()) shot = window.grab();
    shot.save(QDir(folder).filePath(name + QStringLiteral(".png")));
  };
  QObject::connect(step, &QTimer::timeout, &app, [&window, &app, step, index, script, folder, snap]() {
    const int at = (*index)++;
    if (at >= script.size()) {
      step->stop();
      qInfo().noquote() << QStringLiteral("shots done");
      app.quit();
      return;
    }
    const auto &plan = script.at(at);
    if (plan.first == QLatin1String("wait") || plan.first == QLatin1String("shot")) { snap(plan.second); return; }
    if (plan.first == QLatin1String("press")) {
      window.controllerPress(plan.second);
      return;
    }
    if (plan.first == QLatin1String("open")) {
      Theme::CoverTile *fallback = nullptr;
      for (QAbstractButton *button : window.findChildren<QAbstractButton *>()) {
        if (auto *tile = dynamic_cast<Theme::CoverTile *>(button)) {
          if (tile->name() != plan.second) continue;
          if (tile->isVisible()) { tile->click(); return; }
          if (!fallback) fallback = tile;
        }
      }
      if (fallback) fallback->click();
      return;
    }
    const QString kind = plan.first;
    for (QPushButton *button : window.findChildren<QPushButton *>()) {
      if (!button->isVisible() || !button->isEnabled()) continue;
      if (button->objectName() != kind) continue;
      if (button->text() != plan.second) {
        // A choice carries its words in the labels inside it.
        bool named = false;
        for (QLabel *inside : button->findChildren<QLabel *>()) {
          if (inside->text() == plan.second) { named = true; break; }
        }
        if (!named) continue;
      }
      button->click();
      return;
    }
  });
  step->start();
  QTimer::singleShot(60000, &app, []() {
    qCritical() << "shots timed out";
    QCoreApplication::exit(3);
  });
}

// Changing tabs and panes, by the window's own buttons and by the controller,
// with everything each screen builds happening in between. A crash ends the
// run before it reports; the last screen reached is written to the log so a
// failure says where it was.
void runUiTest(MainWindow &window, QApplication &app) {
  QFile::remove(QDir::tempPath() + QStringLiteral("/solstice-ui-test.log"));
  qInstallMessageHandler(uiTestLog);
  auto *step = new QTimer(&app);
  step->setInterval(60);
  auto started = std::make_shared<QElapsedTimer>();
  started->start();
  auto index = std::make_shared<int>(0);
  auto last = std::make_shared<QString>(QStringLiteral("start"));
  const QList<QPair<QString, QString>> script = {
    {QStringLiteral("tab"), QStringLiteral("Settings")},
    {QStringLiteral("pane"), QStringLiteral("Updates")},
    {QStringLiteral("pane"), QStringLiteral("Stream quality")},
    {QStringLiteral("pane"), QStringLiteral("Controls")},
    {QStringLiteral("pane"), QStringLiteral("Look and feel")},
    {QStringLiteral("pick"), QStringLiteral("Cloud  \u203a")},
    {QStringLiteral("choice"), QStringLiteral("Dusk — pastels in the dark")},
    {QStringLiteral("pane"), QStringLiteral("Look and feel")},
    {QStringLiteral("pick"), QStringLiteral("Dusk  \u203a")},
    {QStringLiteral("choice"), QStringLiteral("Cloud — light pastels")},
    {QStringLiteral("pane"), QStringLiteral("While streaming")},
    {QStringLiteral("pane"), QStringLiteral("Backup")},
    {QStringLiteral("pane"), QStringLiteral("Diagnostics")},
    {QStringLiteral("small"), QStringLiteral("Copy log")},
    {QStringLiteral("tab"), QStringLiteral("Games")},
    {QStringLiteral("tab"), QStringLiteral("PCs")},
    {QStringLiteral("tab"), QStringLiteral("This PC")},
    {QStringLiteral("tab"), QStringLiteral("Settings")},
    {QStringLiteral("pane"), QStringLiteral("Updates")},
    {QStringLiteral("press"), QStringLiteral("down")},
    {QStringLiteral("tab"), QStringLiteral("Games")},
    {QStringLiteral("press"), QStringLiteral("l1")},
    {QStringLiteral("press"), QStringLiteral("l2")},
    {QStringLiteral("press"), QStringLiteral("b")},
    {QStringLiteral("tab"), QStringLiteral("PCs")},
    {QStringLiteral("press"), QStringLiteral("r1")},
    {QStringLiteral("press"), QStringLiteral("r2")},
    {QStringLiteral("press"), QStringLiteral("right")},
    {QStringLiteral("tab"), QStringLiteral("Settings")},
    {QStringLiteral("pane"), QStringLiteral("This PC")},
    {QStringLiteral("tab"), QStringLiteral("This PC")},
    {QStringLiteral("press"), QStringLiteral("start")},
    {QStringLiteral("press"), QStringLiteral("down")},
    {QStringLiteral("press"), QStringLiteral("b")},
    {QStringLiteral("tab"), QStringLiteral("Settings")},
    {QStringLiteral("press"), QStringLiteral("l2")},
    {QStringLiteral("press"), QStringLiteral("a")},
    {QStringLiteral("press"), QStringLiteral("down")},
    {QStringLiteral("press"), QStringLiteral("b")},
    {QStringLiteral("press"), QStringLiteral("b")},
    {QStringLiteral("tab"), QStringLiteral("Games")},
    {QStringLiteral("open"), QStringLiteral("Hades")},
    {QStringLiteral("press"), QStringLiteral("down")},
    {QStringLiteral("press"), QStringLiteral("y")},
    {QStringLiteral("press"), QStringLiteral("l2")},
    {QStringLiteral("press"), QStringLiteral("b")},
  };
  const QStringList presses = {QStringLiteral("down"), QStringLiteral("right"), QStringLiteral("l1"),
                               QStringLiteral("r1"), QStringLiteral("up"), QStringLiteral("left"),
                               QStringLiteral("l2"), QStringLiteral("r2"), QStringLiteral("b")};
  QObject::connect(step, &QTimer::timeout, &app, [&window, &app, step, index, last, script, presses, started]() {
    const int at = (*index)++;
    auto note = [&](const QString &what) {
      *last = what;
      qInfo().noquote() << QStringLiteral("ui-test %1 ms step %2: %3").arg(started->elapsed()).arg(at).arg(what);
    };
    if (at >= 110) {
      step->stop();
      qInfo().noquote() << QStringLiteral("ui-test passed (%1 steps, last: %2)").arg(at).arg(*last);
      app.quit();
      return;
    }
    if (at < script.size()) {
      const auto &plan = script.at(at);
      if (plan.first == QLatin1String("press")) {
        note(QStringLiteral("press %1").arg(plan.second));
        window.controllerPress(plan.second);
        note(QStringLiteral("press %1 done").arg(plan.second));
        return;
      }
      if (plan.first == QLatin1String("open")) {
        note(QStringLiteral("open %1").arg(plan.second));
        Theme::CoverTile *fallback = nullptr;
        for (QAbstractButton *button : window.findChildren<QAbstractButton *>()) {
          if (auto *tile = dynamic_cast<Theme::CoverTile *>(button)) {
            if (tile->name() != plan.second) continue;
            if (tile->isVisible()) { tile->click(); return; }
            if (!fallback) fallback = tile;
          }
        }
        if (fallback) fallback->click();
        return;
      }
      for (QPushButton *button : window.findChildren<QPushButton *>()) {
        if (!button->isVisible() || !button->isEnabled()) continue;
        if (button->objectName() != plan.first) continue;
        if (button->text() != plan.second) {
          // A choice button carries its words in the label inside it.
          bool named = false;
          for (QLabel *inside : button->findChildren<QLabel *>()) {
            if (inside->text() == plan.second) { named = true; break; }
          }
          if (!named) continue;
        }
        note(QStringLiteral("click %1").arg(plan.second));
        button->click();
        note(QStringLiteral("click %1 done").arg(plan.second));
        return;
      }
      note(QStringLiteral("missing %1 %2").arg(plan.first, plan.second));
      return;
    }
    QList<QPushButton *> controls;
    for (QPushButton *button : window.findChildren<QPushButton *>()) {
      if (!button->isVisible() || !button->isEnabled()) continue;
      if (button->objectName() == QLatin1String("tab") || button->objectName() == QLatin1String("pane")) controls.append(button);
    }
    if (at % 2 == 0) {
      const int i = ((at - script.size()) / 2);
      if (!controls.isEmpty()) {
        QPushButton *button = controls.at(i % controls.size());
        note(QStringLiteral("click %1").arg(button->text()));
        button->click();
        note(QStringLiteral("click %1 done").arg(button->text()));
      }
    } else {
      const QString press = presses.at((at / 2) % presses.size());
      note(QStringLiteral("press %1").arg(press));
      window.controllerPress(press);
      note(QStringLiteral("press %1 done").arg(press));
    }
  });
  step->start();
  // The Windows runner rebuilds each screen slowly, so the steps can take far
  // longer there than on Linux. This only has to catch a hang or a crash.
  QTimer::singleShot(180000, &app, []() {
    qCritical() << "ui-test timed out";
    QCoreApplication::exit(3);
  });
}

QString singleInstanceName() {
  QString user = qEnvironmentVariable("USERNAME");
  if (user.isEmpty()) user = qEnvironmentVariable("USER");
  user.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.-]")));
  if (user.isEmpty()) user = QStringLiteral("user");
  return QStringLiteral("solstice-%1").arg(user);
}
} // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  app.setApplicationName(QStringLiteral("Solstice"));
  app.setOrganizationName(QStringLiteral("PossiblyPengu"));
  app.setApplicationDisplayName(QStringLiteral("Solstice"));
  const QStringList arguments = QCoreApplication::arguments();
  // Solstice's own streaming engine: the Moonlight core compiled into this
  // executable runs in a process of its own, so its SDL window and event loop
  // stay out of the app window's way.
  if (isMoonlightEngineArgs(arguments)) {
    return runMoonlightEngine(arguments);
  }
  Theme::apply(&app);
  if (arguments.contains(QStringLiteral("--self-test"))) {
    const int basic = selfTest();
    if (basic != 0) return basic;
    return runExtendedTests();
  }
  if (arguments.contains(QStringLiteral("--version"))) {
    qInfo().noquote() << QStringLiteral("Solstice %1").arg(QString::fromLatin1(SOLSTICE_VERSION));
    return 0;
  }
  const bool smoke = arguments.contains(QStringLiteral("--smoke-test"));
  const bool uiTest = arguments.contains(QStringLiteral("--ui-test"));
  const bool hidden = arguments.contains(QStringLiteral("--hidden"));
  if (smoke) {
    const QString root = QDir::tempPath() + QStringLiteral("/solstice-smoke-config");
    QDir(root).removeRecursively();
    qputenv("XDG_CONFIG_HOME", root.toUtf8());
  }
  if (uiTest) prepareUiTest();
  const int shotsAt = arguments.indexOf(QStringLiteral("--shots"));
  const QString shotsFolder = shotsAt >= 0 && shotsAt + 1 < arguments.size() ? arguments.at(shotsAt + 1) : QString();
  const bool shots = !shotsFolder.isEmpty();
  if (shots) prepareUiTest();

  // One Solstice at a time: on a PC a second copy would stop the host engine
  // of the first when it closed, and on the Deck two copies would both stream
  // onto the same screen. The window already open comes forward instead, and
  // opens whatever this copy was started to open.
  const bool testRun = smoke || uiTest || shots;
  const QString singleName = singleInstanceName();
  if (!testRun) {
    QLocalSocket probe;
    probe.connectToServer(singleName);
    if (probe.waitForConnected(250)) {
      if (!hidden) {
        QStringList forward;
        for (const QString &arg : arguments) {
          if (arg.startsWith(QStringLiteral("--solstice-"))) forward.append(arg);
        }
        probe.write(forward.join(QLatin1Char('\n')).toUtf8());
        probe.flush();
        probe.waitForBytesWritten(300);
      }
      return 0;
    }
  }

  // Listening starts before the window is built: building it asks the host
  // engine things that can take a moment, and a copy started in that time
  // has to find this one instead of opening a second window.
  QLocalServer single;
  bool listening = false;
  if (!testRun) {
    QLocalServer::removeServer(singleName);
    listening = single.listen(singleName);
  }

  Config config;
  const QString lookOverride = qEnvironmentVariable("SOLSTICE_LOOK");
  if (lookOverride == QLatin1String("cloud") || lookOverride == QLatin1String("dusk")) config.look = lookOverride;
  Theme::setLook(config.look);
  Theme::apply(&app);
  Engine engine;
  HostManager host;
  GlobalHotkeys hotkeys;
  MainWindow window(&config, &engine, &host, &hotkeys);
  hotkeys.bind(QStringLiteral("overlay"), [&window]() { window.toggleOverlay(); });
  hotkeys.bind(QStringLiteral("stats"), [&window]() { window.toggleStats(); });

  if (listening) {
    auto accept = [&single, &window]() {
      while (QLocalSocket *socket = single.nextPendingConnection()) {
        QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        QPointer<QLocalSocket> guard(socket);
        auto done = std::make_shared<bool>(false);
        auto receive = [&window, guard, done]() {
          if (*done || !guard) return;
          *done = true;
          const QStringList forwarded = QString::fromUtf8(guard->readAll())
            .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
          guard->disconnectFromServer();
          window.showNormal();
          window.raise();
          window.activateWindow();
          if (!forwarded.isEmpty()) window.handleStartupArgs(forwarded);
        };
        QObject::connect(socket, &QLocalSocket::readyRead, &window, receive);
        QObject::connect(socket, &QLocalSocket::disconnected, &window, receive);
        // What was written before this side got to the socket is already here.
        QTimer::singleShot(0, &window, [guard, receive]() {
          if (guard && (guard->bytesAvailable() > 0 || guard->state() == QLocalSocket::UnconnectedState)) receive();
        });
      }
    };
    QObject::connect(&single, &QLocalServer::newConnection, &app, accept);
    // A copy that started while the window was being built already waited here.
    if (single.hasPendingConnections()) accept();
  }

  if (smoke || uiTest || shots) {
    window.show();
  } else if (!hidden) {
    window.show();
  }
  if (smoke) {
    QTimer::singleShot(600, &app, &QCoreApplication::quit);
  } else if (uiTest) {
    runUiTest(window, app);
  } else if (shots) {
    runShotTest(window, app, shotsFolder);
  } else {
    window.handleStartupArgs(arguments);
    QTimer::singleShot(800, &window, &MainWindow::startHostingOnLaunch);
  }

  ControllerWatcher controller;
  QObject::connect(&controller, &ControllerWatcher::pressed, &window, &MainWindow::controllerPress);
  controller.start();
  return app.exec();
}
