#include "tests.h"

#include "config.h"
#include "covers.h"
#include "engine.h"
#include "host.h"
#include "moonconfig.h"
#include "moonlightsettings.h"
#include "steam.h"
#include "theme.h"

#include <QBuffer>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStringList>
#include <functional>

// Gives the self-test access to the engine's output handling, so status
// events and stats lines can be checked without running a stream.
struct EngineProbe {
  static void feed(Engine &engine, const QByteArray &chunk) { engine.feedStats(chunk); }
  static void statsLine(Engine &engine, const QString &line) { engine.parseStatsLine(line); }
  static QString lastError(const Engine &engine) { return engine.lastStreamError_; }
  static QString cleanupError(const Engine &engine) { return engine.cleanupError_; }
  static bool onScreen(const Engine &engine) { return engine.onScreen_; }
  static bool cleanupSeen(const Engine &engine) { return engine.cleanupSeen_; }
  static QString sdlFailure(const Engine &engine) { return engine.sdlFailure_; }
  static QString qmlError(const Engine &engine) { return engine.qmlError_; }
};

namespace {

struct Check {
  explicit Check(const QString &name) : test(name) {}
  QString test;
  bool ok = true;
  QStringList errors;
  void expect(bool condition, const QString &what, int line) {
    if (condition) return;
    ok = false;
    errors << QStringLiteral("line %1: %2").arg(line).arg(what);
  }
};

#define EXPECT(condition) check.expect(static_cast<bool>(condition), QStringLiteral(#condition), __LINE__)
#define EXPECT_MSG(condition, message) check.expect(static_cast<bool>(condition), QStringLiteral(#condition) + QStringLiteral(" — ") + (message), __LINE__)
#define REQUIRE(condition) do { \
    if (!(condition)) { \
      check.expect(false, QStringLiteral(#condition), __LINE__); \
      return; \
    } \
  } while (false)

struct TempDir {
  explicit TempDir(const QString &name) {
    path = QDir::tempPath() + QStringLiteral("/solstice-test-") + name;
    QDir(path).removeRecursively();
    QDir().mkpath(path);
  }
  ~TempDir() { QDir(path).removeRecursively(); }
  QString file(const QString &relative) const { return QDir(path).filePath(relative); }
  QString path;
};

class EnvGuard {
public:
  void set(const QString &name, const QByteArray &value) {
    if (!saved_.contains(name)) {
      const QByteArray key = name.toUtf8();
      saved_.insert(name, {qEnvironmentVariableIsSet(key.constData()), qgetenv(key.constData())});
    }
    const QByteArray key = name.toUtf8();
    if (value.isNull()) qunsetenv(key.constData());
    else qputenv(key.constData(), value);
  }
  void clear(const QString &name) { set(name, QByteArray()); }
  ~EnvGuard() {
    for (auto it = saved_.cbegin(); it != saved_.cend(); ++it) {
      const QByteArray key = it.key().toUtf8();
      if (it.value().wasSet) qputenv(key.constData(), it.value().value);
      else qunsetenv(key.constData());
    }
  }
private:
  struct Saved { bool wasSet = false; QByteArray value; };
  QHash<QString, Saved> saved_;
};

// Isolated config, app data and local data folders for one test.
struct TestPaths {
  explicit TestPaths(const QString &name) : dir(name) {
    env.set(QStringLiteral("XDG_CONFIG_HOME"), dir.file(QStringLiteral("xdg")).toUtf8());
    env.set(QStringLiteral("APPDATA"), dir.file(QStringLiteral("appdata")).toUtf8());
    env.set(QStringLiteral("LOCALAPPDATA"), dir.file(QStringLiteral("local")).toUtf8());
  }
  TempDir dir;
  EnvGuard env;
};

bool writeFile(const QString &path, const QByteArray &data) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  return file.write(data) == data.size();
}

QByteArray readFile(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return QByteArray();
  return file.readAll();
}

bool writeJson(const QString &path, const QJsonObject &object) {
  return writeFile(path, QJsonDocument(object).toJson(QJsonDocument::Indented));
}

QJsonObject readJson(const QString &path) {
  return QJsonDocument::fromJson(readFile(path)).object();
}

QByteArray pngBytes(const QImage &image) {
  QByteArray out;
  QBuffer buffer(&out);
  if (!buffer.open(QIODevice::WriteOnly)) return QByteArray();
  image.save(&buffer, "PNG");
  return out;
}

int countBytes(const QByteArray &haystack, const QByteArray &needle) {
  if (needle.isEmpty()) return 0;
  int count = 0;
  int at = 0;
  while ((at = haystack.indexOf(needle, at)) >= 0) {
    count += 1;
    at += needle.size();
  }
  return count;
}

QByteArray statusEvent(const QJsonObject &fields) {
  return QByteArray("SOLSTICE_EVENT ") + QJsonDocument(fields).toJson(QJsonDocument::Compact) + '\n';
}

// ---- engine arguments and output handling ------------------------------------------------------

void testEngineArguments(Check &check) {
  StreamOptions options;
  options.address = QStringLiteral("10.0.0.2");
  options.appName = QStringLiteral("Celeste");
  QStringList args = Engine::streamArgs(options);
  EXPECT(args.contains(QStringLiteral("stream")));
  EXPECT(args.contains(QStringLiteral("--no-quit-after")));
  EXPECT(args.contains(QStringLiteral("10.0.0.2")));
  EXPECT(args.contains(QStringLiteral("Celeste")));
  EXPECT(!args.contains(QStringLiteral("--resolution")));
  EXPECT(!args.contains(QStringLiteral("--fps")));
  EXPECT(!args.contains(QStringLiteral("--bitrate")));
  EXPECT(!args.contains(QStringLiteral("--hdr")));
  EXPECT(!args.contains(QStringLiteral("--no-hdr")));
  EXPECT(!args.contains(QStringLiteral("--performance-overlay")));
  EXPECT(!args.contains(QStringLiteral("--status-json")));
  EXPECT(!args.contains(QStringLiteral("--control-stdin")));
  EXPECT(!args.contains(QStringLiteral("--packet-size")));
  EXPECT(args.contains(QStringLiteral("--swap-gamepad-buttons")) == false);
  EXPECT(args.contains(QStringLiteral("--no-swap-gamepad-buttons")));
  EXPECT(args.contains(QStringLiteral("--no-absolute-mouse")));
  EXPECT(args.contains(QStringLiteral("--no-yuv444")));
  EXPECT(args.contains(QStringLiteral("--no-frame-pacing")));
  EXPECT(args.contains(QStringLiteral("--keep-awake")));
  EXPECT(args.contains(QStringLiteral("--multi-controller")));
  EXPECT(args.contains(QStringLiteral("--no-mute-on-focus-loss")));
  EXPECT(args.contains(QStringLiteral("--no-background-gamepad")));
  EXPECT(args.contains(QStringLiteral("--no-touchscreen-trackpad")));
  EXPECT(args.indexOf(QStringLiteral("10.0.0.2")) < args.indexOf(QStringLiteral("Celeste")));

  options.launchName = QStringLiteral("  Celeste (Mod)  ");
  args = Engine::streamArgs(options);
  EXPECT(args.contains(QStringLiteral("Celeste (Mod)")));
  EXPECT(!args.contains(QStringLiteral("Celeste")));

  options.launchName.clear();
  options.performanceOverlay = true;
  options.hasPreset = true;
  options.preset = Preset{QStringLiteral("1920x1080"), 90, 30000, QStringLiteral("AV1"), true};
  options.input = InputChoice{true, QStringLiteral("always"), true};
  options.statusEvents = true;
  options.yuv444 = true;
  options.framePacing = true;
  options.audioConfig = QStringLiteral("5.1-surround");
  options.videoDecoder = QStringLiteral("hardware");
  options.videoRenderer = QStringLiteral("opengl");
  options.reverseScroll = true;
  options.keepAwake = false;
  options.multiController = false;
  options.muteOnFocusLoss = true;
  options.backgroundGamepad = true;
  options.touchscreenTrackpad = true;
  options.packetSize = 1392;
  args = Engine::streamArgs(options);
  EXPECT(args.first() == QStringLiteral("--performance-overlay"));
  EXPECT(args.at(1) == QStringLiteral("stream"));
  EXPECT(args.contains(QStringLiteral("--resolution")));
  EXPECT(args.contains(QStringLiteral("1920x1080")));
  EXPECT(args.contains(QStringLiteral("--fps")));
  EXPECT(args.contains(QStringLiteral("90")));
  EXPECT(args.contains(QStringLiteral("--bitrate")));
  EXPECT(args.contains(QStringLiteral("30000")));
  EXPECT(args.contains(QStringLiteral("--video-codec")));
  EXPECT(args.contains(QStringLiteral("AV1")));
  EXPECT(args.contains(QStringLiteral("--hdr")));
  EXPECT(!args.contains(QStringLiteral("--no-hdr")));
  EXPECT(args.contains(QStringLiteral("--swap-gamepad-buttons")));
  EXPECT(args.contains(QStringLiteral("--absolute-mouse")));
  EXPECT(args.contains(QStringLiteral("--capture-system-keys")));
  EXPECT(args.contains(QStringLiteral("always")));
  EXPECT(args.contains(QStringLiteral("--status-json")));
  EXPECT(args.contains(QStringLiteral("--control-stdin")));
  EXPECT(args.contains(QStringLiteral("--yuv444")));
  EXPECT(args.contains(QStringLiteral("--frame-pacing")));
  EXPECT(args.contains(QStringLiteral("--audio-config")));
  EXPECT(args.contains(QStringLiteral("5.1-surround")));
  EXPECT(args.contains(QStringLiteral("--video-decoder")));
  EXPECT(args.contains(QStringLiteral("hardware")));
  EXPECT(args.contains(QStringLiteral("--renderer")));
  EXPECT(args.contains(QStringLiteral("opengl")));
  EXPECT(args.contains(QStringLiteral("--reverse-scroll-direction")));
  EXPECT(args.contains(QStringLiteral("--no-keep-awake")));
  EXPECT(args.contains(QStringLiteral("--no-multi-controller")));
  EXPECT(args.contains(QStringLiteral("--mute-on-focus-loss")));
  EXPECT(args.contains(QStringLiteral("--background-gamepad")));
  EXPECT(args.contains(QStringLiteral("--touchscreen-trackpad")));
  EXPECT(args.contains(QStringLiteral("--packet-size")));
  EXPECT(args.contains(QStringLiteral("1392")));

  options.packetSize = 1024;
  EXPECT(Engine::streamArgs(options).contains(QStringLiteral("--packet-size")));
  options.packetSize = 1023;
  EXPECT(!Engine::streamArgs(options).contains(QStringLiteral("--packet-size")));

  EXPECT(Engine::pairArgs(QStringLiteral("10.0.0.2"), QStringLiteral("1234"))
         == QStringList({QStringLiteral("pair"), QStringLiteral("10.0.0.2"), QStringLiteral("--pin"), QStringLiteral("1234")}));
  EXPECT(Engine::quitArgs(QStringLiteral("10.0.0.2"))
         == QStringList({QStringLiteral("quit"), QStringLiteral("10.0.0.2")}));
  EXPECT(Engine::listingArgs(QStringLiteral("10.0.0.2"))
         == QStringList({QStringLiteral("list"), QStringLiteral("10.0.0.2")}));
  EXPECT(Engine::listingArgs(QStringLiteral("10.0.0.2"), true)
         == QStringList({QStringLiteral("list"), QStringLiteral("10.0.0.2"), QStringLiteral("--csv")}));
}

void testEngineStatusEvents(Check &check) {
  TestPaths paths(QStringLiteral("engine-events"));
  const QByteArray chunk = statusEvent(QJsonObject{
    {QStringLiteral("event"), QStringLiteral("stats")},
    {QStringLiteral("fps"), 59.5},
    {QStringLiteral("received_fps"), 60},
    {QStringLiteral("mbps"), 18.5},
    {QStringLiteral("rtt_ms"), 12.5},
    {QStringLiteral("loss_percent"), 0.25},
    {QStringLiteral("codec"), QStringLiteral("HEVC")},
  });
  {
    Engine engine;
    int statsChanges = 0;
    int sessionChanges = 0;
    StatsInfo lastStats;
    QObject::connect(&engine, &Engine::statsChanged, [&](const StatsInfo &info) {
      statsChanges += 1;
      lastStats = info;
    });
    QObject::connect(&engine, &Engine::sessionChanged, [&]() { sessionChanges += 1; });
    REQUIRE(chunk.size() > 30);
    EngineProbe::feed(engine, chunk.left(20));
    EXPECT(statsChanges == 0);
    EngineProbe::feed(engine, chunk.mid(20));
    EXPECT(statsChanges == 1);
    EXPECT(lastStats.hasFps && lastStats.fps == 59.5);
    EXPECT(lastStats.hasMbps && lastStats.mbps == 18.5);
    EXPECT(lastStats.hasRtt && lastStats.hasMs && lastStats.ms == 12.5);
    EXPECT(lastStats.hasLoss && lastStats.loss == 0.25);
    EXPECT(lastStats.codec == QStringLiteral("HEVC"));
    EXPECT(lastStats.reportedAt > 0);
    EXPECT(EngineProbe::onScreen(engine));
    EXPECT(sessionChanges == 1);
  }
  {
    Engine engine;
    int sessionChanges = 0;
    StatsInfo lastStats;
    QObject::connect(&engine, &Engine::statsChanged, [&](const StatsInfo &info) { lastStats = info; });
    QObject::connect(&engine, &Engine::sessionChanged, [&]() { sessionChanges += 1; });
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("stats")},
      {QStringLiteral("fps"), 0},
      {QStringLiteral("mbps"), 0},
      {QStringLiteral("rtt_ms"), 0},
      {QStringLiteral("host_latency_ms"), 8.5},
      {QStringLiteral("loss_percent"), 0},
      {QStringLiteral("codec"), QStringLiteral("")},
    }));
    EXPECT(!lastStats.hasFps);
    EXPECT(lastStats.hasMbps && lastStats.mbps == 0);
    EXPECT(!lastStats.hasRtt);
    EXPECT(lastStats.hasMs && lastStats.ms == 8.5);
    EXPECT(lastStats.hasLoss && lastStats.loss == 0);
    EXPECT(lastStats.codec.isEmpty());
    EXPECT(!EngineProbe::onScreen(engine));
    EXPECT(sessionChanges == 0);
  }
  {
    Engine engine;
    StatsInfo lastStats;
    QObject::connect(&engine, &Engine::statsChanged, [&](const StatsInfo &info) { lastStats = info; });
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("stats")},
      {QStringLiteral("rtt_ms"), 5},
      {QStringLiteral("host_latency_ms"), 99},
    }));
    EXPECT(lastStats.hasRtt && lastStats.hasMs && lastStats.ms == 5);
  }
  {
    Engine engine;
    int sessionChanges = 0;
    QObject::connect(&engine, &Engine::sessionChanged, [&]() { sessionChanges += 1; });
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("stage_failed")},
      {QStringLiteral("stage"), QStringLiteral("RTSP handshake")},
      {QStringLiteral("code"), -3},
    }));
    const QString error = EngineProbe::lastError(engine);
    EXPECT(error.contains(QStringLiteral("RTSP handshake")));
    EXPECT(error.contains(QStringLiteral("-3")));
    EXPECT(sessionChanges == 1);
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("stage_failed")},
      {QStringLiteral("stage"), QStringLiteral("Second")},
      {QStringLiteral("code"), -4},
    }));
    EXPECT(EngineProbe::lastError(engine) == error);
  }
  {
    Engine engine;
    int sessionChanges = 0;
    QObject::connect(&engine, &Engine::sessionChanged, [&]() { sessionChanges += 1; });
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("error")},
      {QStringLiteral("message"), QStringLiteral("  The PC refused the request.  ")},
    }));
    EXPECT(EngineProbe::lastError(engine) == QStringLiteral("The PC refused the request."));
    EXPECT(EngineProbe::cleanupError(engine) == QStringLiteral("The PC refused the request."));
    EXPECT(sessionChanges == 1);
    const QString longMessage = QString(500, QLatin1Char('x'));
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("error")},
      {QStringLiteral("message"), longMessage},
    }));
    EXPECT(EngineProbe::lastError(engine).size() == 400);
  }
  {
    Engine engine;
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("ended")},
      {QStringLiteral("fatal"), true},
      {QStringLiteral("message"), QStringLiteral("Lost the PC")},
    }));
    EXPECT(EngineProbe::lastError(engine) == QStringLiteral("Lost the PC"));
    EXPECT(EngineProbe::cleanupError(engine) == QStringLiteral("Lost the PC"));
  }
  {
    Engine engine;
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("ended")},
      {QStringLiteral("fatal"), false},
      {QStringLiteral("message"), QStringLiteral("Not fatal")},
    }));
    EXPECT(EngineProbe::lastError(engine).isEmpty());
  }
  {
    Engine engine;
    QString result;
    bool truncated = false;
    int limit = 0;
    int pasteChanges = 0;
    QObject::connect(&engine, &Engine::pasteFinished, [&](const QString &r, bool t, int l) {
      result = r;
      truncated = t;
      limit = l;
      pasteChanges += 1;
    });
    EngineProbe::feed(engine, statusEvent(QJsonObject{
      {QStringLiteral("event"), QStringLiteral("paste")},
      {QStringLiteral("result"), QStringLiteral("sent")},
      {QStringLiteral("truncated"), true},
      {QStringLiteral("limit"), 2000},
    }));
    EXPECT(pasteChanges == 1);
    EXPECT(result == QStringLiteral("sent"));
    EXPECT(truncated);
    EXPECT(limit == 2000);
  }
  {
    Engine engine;
    int statsChanges = 0;
    QObject::connect(&engine, &Engine::statsChanged, [&]() { statsChanges += 1; });
    EngineProbe::feed(engine, QByteArrayLiteral("SOLSTICE_EVENT {not json\n"));
    EXPECT(statsChanges == 0);
  }
}

void testEngineLegacyStats(Check &check) {
  TestPaths paths(QStringLiteral("engine-legacy-stats"));
  {
    Engine engine;
    int statsChanges = 0;
    StatsInfo stats;
    QObject::connect(&engine, &Engine::statsChanged, [&](const StatsInfo &info) {
      statsChanges += 1;
      stats = info;
    });
    EngineProbe::statsLine(engine, QStringLiteral("Video stream: 1920x1080 60 FPS (Codec: HEVC)"));
    EXPECT(stats.hasFps && stats.fps == 60);
    EXPECT(stats.codec == QStringLiteral("HEVC"));
    EXPECT(statsChanges == 1);
    EngineProbe::statsLine(engine, QStringLiteral("Rendering frame rate: 30 FPS"));
    EXPECT(stats.fps == 60);
    EngineProbe::statsLine(engine, QStringLiteral("Bitrate: 18.5 Mbps"));
    EXPECT(stats.hasMbps && stats.mbps == 18.5);
    EngineProbe::statsLine(engine, QStringLiteral("Average network latency: 22.5 ms"));
    EXPECT(stats.hasRtt && stats.hasMs && stats.ms == 22.5);
    EngineProbe::statsLine(engine, QStringLiteral("Host processing latency min/max/average: 1.0/2.0/3.0 ms"));
    EXPECT(stats.ms == 22.5);
    EngineProbe::statsLine(engine, QStringLiteral("Frames dropped by your network connection: 1.25 %"));
    EXPECT(stats.hasLoss && stats.loss == 1.25);
  }
  {
    Engine engine;
    StatsInfo stats;
    QObject::connect(&engine, &Engine::statsChanged, [&](const StatsInfo &info) { stats = info; });
    EngineProbe::statsLine(engine, QStringLiteral("Rendering frame rate: 30 FPS"));
    EXPECT(stats.hasFps && stats.fps == 30);
    EngineProbe::statsLine(engine, QStringLiteral("Host processing latency min/max/average: 1.0/2.0/3.5 ms"));
    EXPECT(!stats.hasRtt && stats.hasMs && stats.ms == 3.5);
  }
}

void testEngineOutput(Check &check) {
  TestPaths paths(QStringLiteral("engine-output"));
  {
    Engine engine;
    int sessionChanges = 0;
    QObject::connect(&engine, &Engine::sessionChanged, [&]() { sessionChanges += 1; });
    EngineProbe::feed(engine, QByteArrayLiteral("12:00:00 - Qt Critical: The PC is not paired\n"));
    EXPECT(EngineProbe::lastError(engine) == QStringLiteral("The PC is not paired"));
    EXPECT(EngineProbe::cleanupError(engine) == QStringLiteral("The PC is not paired"));
    EXPECT(sessionChanges == 1);
    EngineProbe::feed(engine, QByteArrayLiteral("12:00:01 - Qt Critical: QObject::connect: No such signal\n"));
    EXPECT(EngineProbe::lastError(engine) == QStringLiteral("The PC is not paired"));
  }
  {
    Engine engine;
    EngineProbe::feed(engine, QByteArrayLiteral("qml: Computer not paired\n"));
    EXPECT(EngineProbe::qmlError(engine) == QStringLiteral("Computer not paired"));
    EXPECT(EngineProbe::lastError(engine).isEmpty());
  }
  {
    Engine engine;
    EngineProbe::feed(engine, QByteArrayLiteral("x - SDL Info (0): Starting RTSP handshake...\n"));
    EXPECT(EngineProbe::sdlFailure(engine).isEmpty());
    EngineProbe::feed(engine, QByteArrayLiteral("x - SDL Error (0): failed: -1\n"));
    const QString failure = EngineProbe::sdlFailure(engine);
    EXPECT(failure.contains(QStringLiteral("Starting RTSP handshake")));
    EXPECT(failure.contains(QStringLiteral("failed: -1")));
    EXPECT(EngineProbe::lastError(engine) == failure);
    EngineProbe::feed(engine, QByteArrayLiteral("x - SDL Info (0): Cleaning up platform\n"));
    EXPECT(EngineProbe::cleanupSeen(engine));
  }
  {
    Engine engine;
    int sessionChanges = 0;
    QObject::connect(&engine, &Engine::sessionChanged, [&]() { sessionChanges += 1; });
    EngineProbe::feed(engine, QByteArrayLiteral("x - SDL Info (0): Received first video packet\n"));
    EXPECT(EngineProbe::onScreen(engine));
    EXPECT(sessionChanges == 1);
  }
  {
    Engine engine;
    EngineProbe::feed(engine, QByteArrayLiteral("x - SDL Info (0): Starting input stream...\n"));
    EngineProbe::feed(engine, QByteArrayLiteral("x - SDL Error (0): failed: -2\n"));
    EXPECT(EngineProbe::sdlFailure(engine).contains(QStringLiteral("Starting input stream")));
    EngineProbe::feed(engine, QByteArrayLiteral("x - SDL Info (0): Cleaning up platform\n"));
    EXPECT(EngineProbe::lastError(engine) == EngineProbe::sdlFailure(engine));
  }
}

// ---- config, backups and selection -------------------------------------------------------------

void testConfigJsonPieces(Check &check) {
  const Preset fallback{QStringLiteral("1280x800"), 60, 15000, QStringLiteral("HEVC"), false};
  const Preset parsed = Preset::fromJson(QJsonObject{
    {QStringLiteral("resolution"), QStringLiteral(" 1920X1080 ")},
    {QStringLiteral("fps"), 120},
    {QStringLiteral("bitrate"), 45000},
    {QStringLiteral("videoCodec"), QStringLiteral("av1")},
    {QStringLiteral("hdr"), true},
  }, fallback);
  EXPECT(parsed.resolution == QStringLiteral("1920x1080"));
  EXPECT(parsed.fps == 120);
  EXPECT(parsed.bitrate == 45000);
  EXPECT(parsed.videoCodec == QStringLiteral("AV1"));
  EXPECT(parsed.hdr);
  const Preset bad = Preset::fromJson(QJsonObject{
    {QStringLiteral("resolution"), QStringLiteral("huge")},
    {QStringLiteral("fps"), 0},
    {QStringLiteral("bitrate"), -20},
    {QStringLiteral("videoCodec"), QStringLiteral("mpeg2")},
    {QStringLiteral("hdr"), QStringLiteral("yes")},
  }, fallback);
  EXPECT(bad.resolution == fallback.resolution);
  EXPECT(bad.fps == fallback.fps);
  EXPECT(bad.bitrate == fallback.bitrate);
  EXPECT(bad.videoCodec == fallback.videoCodec);
  EXPECT(bad.hdr == fallback.hdr);
  EXPECT(Preset::fromJson(QJsonObject{{QStringLiteral("videoCodec"), QStringLiteral("h264")}}, fallback).videoCodec == QStringLiteral("H.264"));
  EXPECT(Preset::fromJson(QJsonObject{{QStringLiteral("videoCodec"), QStringLiteral("avc")}}, fallback).videoCodec == QStringLiteral("H.264"));
  EXPECT(Preset::fromJson(QJsonObject{{QStringLiteral("videoCodec"), QStringLiteral("hevc")}}, fallback).videoCodec == QStringLiteral("HEVC"));
  const QJsonObject presetObject = parsed.toJson();
  EXPECT(presetObject.value(QStringLiteral("resolution")).toString() == QStringLiteral("1920x1080"));
  EXPECT(presetObject.value(QStringLiteral("hdr")).toBool());

  const InputChoice inputDefault = InputChoice::fromJson(QJsonObject{});
  EXPECT(!inputDefault.swapButtons);
  EXPECT(inputDefault.captureSystemKeys == QStringLiteral("fullscreen"));
  EXPECT(!inputDefault.absoluteMouse);
  const InputChoice input = InputChoice::fromJson(QJsonObject{
    {QStringLiteral("swapButtons"), true},
    {QStringLiteral("captureSystemKeys"), QStringLiteral("nonsense")},
    {QStringLiteral("absoluteMouse"), true},
  });
  EXPECT(input.swapButtons);
  EXPECT(input.captureSystemKeys == QStringLiteral("fullscreen"));
  EXPECT(input.absoluteMouse);
  EXPECT(InputChoice::fromJson(input.toJson()).swapButtons);
  EXPECT(InputChoice::fromJson(QJsonObject{{QStringLiteral("captureSystemKeys"), QStringLiteral("always")}}).captureSystemKeys == QStringLiteral("always"));

  const Host host = Host::fromJson(QJsonObject{
    {QStringLiteral("address"), QStringLiteral(" 10.0.0.8 ")},
    {QStringLiteral("name"), QStringLiteral("   ")},
    {QStringLiteral("mac"), QStringLiteral(" AA:BB:CC:DD:EE:FF ")},
    {QStringLiteral("presetMode"), QStringLiteral("bogus")},
    {QStringLiteral("app"), QStringLiteral("")},
  });
  EXPECT(!host.id.isEmpty());
  EXPECT(host.name == QStringLiteral("10.0.0.8"));
  EXPECT(host.address == QStringLiteral("10.0.0.8"));
  EXPECT(host.mac == QStringLiteral("AA:BB:CC:DD:EE:FF"));
  EXPECT(host.presetMode.isEmpty());
  EXPECT(host.app.isEmpty());
  const Host named = Host::fromJson(QJsonObject{
    {QStringLiteral("id"), QStringLiteral("h9")},
    {QStringLiteral("name"), QStringLiteral("Den")},
    {QStringLiteral("presetMode"), QStringLiteral("docked")},
  });
  EXPECT(named.id == QStringLiteral("h9"));
  EXPECT(named.name == QStringLiteral("Den"));
  EXPECT(named.presetMode == QStringLiteral("docked"));
  EXPECT(named.app == QStringLiteral("Desktop"));
  EXPECT(Host::fromJson(QJsonObject{{QStringLiteral("presetMode"), QStringLiteral("auto")}}).presetMode == QStringLiteral("auto"));
}

void testConfigDefaultsAndRoundtrip(Check &check) {
  TestPaths paths(QStringLiteral("config-roundtrip"));
  {
    Config fresh;
    EXPECT(fresh.hosts.isEmpty());
    EXPECT(fresh.selectedHost() == nullptr);
    EXPECT(fresh.hostId.isEmpty());
    const Preset handheld = fresh.preset(QStringLiteral("handheld"));
    EXPECT(handheld.resolution == QStringLiteral("1280x800"));
    EXPECT(handheld.fps == 60);
    EXPECT(handheld.bitrate == 15000);
    EXPECT(handheld.videoCodec == QStringLiteral("HEVC"));
    EXPECT(!handheld.hdr);
    const Preset docked = fresh.preset(QStringLiteral("docked"));
    EXPECT(docked.resolution == QStringLiteral("1920x1080"));
    EXPECT(docked.bitrate == 30000);
    const Preset custom = fresh.preset(QStringLiteral("custom"));
    EXPECT(custom.resolution == QStringLiteral("1920x1080"));
    EXPECT(custom.bitrate == 20000);
    const Preset unknown = fresh.preset(QStringLiteral("unknown"));
    EXPECT(unknown.bitrate == 20000);
    EXPECT(!fresh.statsOnStart);
    EXPECT(fresh.confirmQuit);
    EXPECT(!fresh.yuv444);
    EXPECT(!fresh.framePacing);
    EXPECT(fresh.audioConfig == QStringLiteral("stereo"));
    EXPECT(fresh.videoDecoder == QStringLiteral("auto"));
    EXPECT(fresh.videoRenderer == QStringLiteral("auto"));
    EXPECT(!fresh.reverseScroll);
    EXPECT(fresh.keepAwake);
    EXPECT(fresh.multiController);
    EXPECT(!fresh.muteOnFocusLoss);
    EXPECT(!fresh.backgroundGamepad);
    EXPECT(!fresh.touchscreenTrackpad);
    EXPECT(fresh.packetSize == 0);
    EXPECT(fresh.role.isEmpty());
    EXPECT(fresh.look == QStringLiteral("cloud"));
  }
  {
    Config config;
    REQUIRE(config.upsertHost(QString(), QStringLiteral("Living Room"), QStringLiteral("192.168.1.10"),
                              QStringLiteral("aa:bb:cc:dd:ee:ff"), QStringLiteral("uid-1")));
    REQUIRE(config.hosts.size() == 1);
    const QString hostId = config.hosts.first().id;
    EXPECT(!hostId.isEmpty());
    config.hosts[0].presetMode = QStringLiteral("docked");
    config.hosts[0].input = InputChoice{true, QStringLiteral("never"), true};
    config.presets[QStringLiteral("handheld")] = Preset{QStringLiteral("1600x900"), 45, 12000, QStringLiteral("H.264"), true};
    config.games[hostId] = QStringList{QStringLiteral("Hades"), QStringLiteral("Celeste")};
    config.art[hostId] = {{QStringLiteral("Hades"), QStringLiteral("/tmp/hades.jpg")}};
    config.covers[hostId] = {{QStringLiteral("Hades"), QStringLiteral("/tmp/chosen.png")}};
    config.gameIds[hostId] = {{QStringLiteral("Hades"), 42}};
    config.recent[hostId] = {{QStringLiteral("Hades"), 1700000000123LL}};
    config.gamePresets[hostId] = {{QStringLiteral("Hades"), QStringLiteral("custom")}};
    config.pins[hostId] = QStringList{QStringLiteral("Celeste"), QStringLiteral("Hades")};
    config.gameInputs[hostId] = {{QStringLiteral("Hades"), InputChoice{false, QStringLiteral("always"), true}}};
    config.gameCommands[hostId] = {{QStringLiteral("Hades"), QStringLiteral("Hades.exe --safe")}};
    config.statsOnStart = true;
    config.confirmQuit = false;
    config.yuv444 = true;
    config.framePacing = true;
    config.audioConfig = QStringLiteral("7.1-surround");
    config.videoDecoder = QStringLiteral("software");
    config.videoRenderer = QStringLiteral("vulkan");
    config.reverseScroll = true;
    config.keepAwake = false;
    config.multiController = false;
    config.muteOnFocusLoss = true;
    config.backgroundGamepad = true;
    config.touchscreenTrackpad = true;
    config.packetSize = 1392;
    config.role = QStringLiteral("host");
    config.look = QStringLiteral("dusk");
    REQUIRE(config.save());
    EXPECT(QFileInfo(config.filePath()).exists());

    Config loaded;
    REQUIRE(loaded.hosts.size() == 1);
    EXPECT(loaded.hosts.first().id == hostId);
    EXPECT(loaded.selectedHost() != nullptr);
    EXPECT(loaded.selectedHost()->name == QStringLiteral("Living Room"));
    EXPECT(loaded.selectedHost()->address == QStringLiteral("192.168.1.10"));
    EXPECT(loaded.selectedHost()->mac == QStringLiteral("AA:BB:CC:DD:EE:FF"));
    EXPECT(loaded.selectedHost()->uid == QStringLiteral("uid-1"));
    EXPECT(loaded.selectedHost()->presetMode == QStringLiteral("docked"));
    EXPECT(loaded.selectedHost()->input.swapButtons);
    EXPECT(loaded.selectedHost()->input.captureSystemKeys == QStringLiteral("never"));
    EXPECT(loaded.selectedHost()->input.absoluteMouse);
    const Preset handheld = loaded.preset(QStringLiteral("handheld"));
    EXPECT(handheld.resolution == QStringLiteral("1600x900"));
    EXPECT(handheld.fps == 45);
    EXPECT(handheld.bitrate == 12000);
    EXPECT(handheld.videoCodec == QStringLiteral("H.264"));
    EXPECT(handheld.hdr);
    EXPECT(loaded.games.value(hostId) == QStringList({QStringLiteral("Hades"), QStringLiteral("Celeste")}));
    EXPECT(loaded.art.value(hostId).value(QStringLiteral("Hades")) == QStringLiteral("/tmp/hades.jpg"));
    EXPECT(loaded.covers.value(hostId).value(QStringLiteral("Hades")) == QStringLiteral("/tmp/chosen.png"));
    EXPECT(loaded.gameIds.value(hostId).value(QStringLiteral("Hades")) == 42);
    EXPECT(loaded.recent.value(hostId).value(QStringLiteral("Hades")) == 1700000000123LL);
    EXPECT(loaded.gamePresets.value(hostId).value(QStringLiteral("Hades")) == QStringLiteral("custom"));
    EXPECT(loaded.pins.value(hostId) == QStringList({QStringLiteral("Celeste"), QStringLiteral("Hades")}));
    const InputChoice gameInput = loaded.gameInputs.value(hostId).value(QStringLiteral("Hades"));
    EXPECT(!gameInput.swapButtons);
    EXPECT(gameInput.captureSystemKeys == QStringLiteral("always"));
    EXPECT(gameInput.absoluteMouse);
    EXPECT(loaded.gameCommands.value(hostId).value(QStringLiteral("Hades")) == QStringLiteral("Hades.exe --safe"));
    EXPECT(loaded.statsOnStart);
    EXPECT(!loaded.confirmQuit);
    EXPECT(loaded.yuv444);
    EXPECT(loaded.framePacing);
    EXPECT(loaded.audioConfig == QStringLiteral("7.1-surround"));
    EXPECT(loaded.videoDecoder == QStringLiteral("software"));
    EXPECT(loaded.videoRenderer == QStringLiteral("vulkan"));
    EXPECT(loaded.reverseScroll);
    EXPECT(!loaded.keepAwake);
    EXPECT(!loaded.multiController);
    EXPECT(loaded.muteOnFocusLoss);
    EXPECT(loaded.backgroundGamepad);
    EXPECT(loaded.touchscreenTrackpad);
    EXPECT(loaded.packetSize == 1392);
    EXPECT(loaded.role == QStringLiteral("host"));
    EXPECT(loaded.look == QStringLiteral("dusk"));
  }
}

void testConfigNormalisation(Check &check) {
  TestPaths paths(QStringLiteral("config-normalise"));
  const QJsonObject host1{
    {QStringLiteral("address"), QStringLiteral(" 10.0.0.5 ")},
    {QStringLiteral("name"), QStringLiteral("   ")},
    {QStringLiteral("presetMode"), QStringLiteral("bogus")},
    {QStringLiteral("mac"), QStringLiteral(" AA ")},
    {QStringLiteral("uid"), QStringLiteral("u")},
    {QStringLiteral("app"), QStringLiteral("")},
  };
  const QJsonObject host2{
    {QStringLiteral("id"), QStringLiteral("h2")},
    {QStringLiteral("address"), QStringLiteral("10.0.0.6")},
    {QStringLiteral("name"), QStringLiteral("PC2")},
    {QStringLiteral("presetMode"), QStringLiteral("auto")},
  };
  const QJsonObject raw{
    {QStringLiteral("hosts"), QJsonArray{host1, QJsonValue(5), host2}},
    {QStringLiteral("hostId"), QStringLiteral("missing")},
    {QStringLiteral("presetMode"), QStringLiteral("docked")},
    {QStringLiteral("presets"), QJsonObject{
      {QStringLiteral("handheld"), QJsonObject{
        {QStringLiteral("resolution"), QStringLiteral("bogus")},
        {QStringLiteral("fps"), 0},
        {QStringLiteral("bitrate"), -5},
        {QStringLiteral("videoCodec"), QStringLiteral("weird")},
        {QStringLiteral("hdr"), QStringLiteral("yes")},
      }},
      {QStringLiteral("docked"), QJsonObject{
        {QStringLiteral("resolution"), QStringLiteral("1920X1080")},
        {QStringLiteral("fps"), QStringLiteral("bad")},
        {QStringLiteral("bitrate"), 30000},
        {QStringLiteral("videoCodec"), QStringLiteral("h264")},
        {QStringLiteral("hdr"), true},
      }},
    }},
    {QStringLiteral("games"), QJsonObject{
      {QStringLiteral("h1"), QJsonArray{QStringLiteral("Hades"), QStringLiteral(""), 7, QStringLiteral("Hades")}},
      {QStringLiteral("h2"), QJsonValue(5)},
    }},
    {QStringLiteral("pins"), QJsonObject{{QStringLiteral("h1"), QJsonArray{QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("A"), QStringLiteral(""), 3}}}},
    {QStringLiteral("gamePresets"), QJsonObject{{QStringLiteral("h1"), QJsonObject{
      {QStringLiteral("Hades"), QStringLiteral("docked")},
      {QStringLiteral("Celeste"), QStringLiteral("bogus")},
      {QStringLiteral("Hollow Knight"), QStringLiteral("custom")},
    }}}},
    {QStringLiteral("gameInputs"), QJsonObject{{QStringLiteral("h1"), QJsonObject{
      {QStringLiteral("Hades"), QJsonObject{
        {QStringLiteral("swapButtons"), true},
        {QStringLiteral("captureSystemKeys"), QStringLiteral("weird")},
        {QStringLiteral("absoluteMouse"), true},
      }},
      {QStringLiteral("Celeste"), QStringLiteral("nope")},
    }}}},
    {QStringLiteral("gameCommands"), QJsonObject{{QStringLiteral("h1"), QJsonObject{
      {QStringLiteral("Hades"), QStringLiteral("  Hades.exe  ")},
      {QStringLiteral("Celeste"), QStringLiteral("   ")},
    }}}},
    {QStringLiteral("recent"), QJsonObject{{QStringLiteral("h1"), QJsonObject{
      {QStringLiteral("Hades"), 1234.0},
      {QStringLiteral("Celeste"), QStringLiteral("abc")},
    }}}},
    {QStringLiteral("audioConfig"), QStringLiteral("bogus")},
    {QStringLiteral("videoDecoder"), QStringLiteral("bogus")},
    {QStringLiteral("videoRenderer"), QStringLiteral("bogus")},
    {QStringLiteral("packetSize"), 70000},
    {QStringLiteral("role"), QStringLiteral("weird")},
    {QStringLiteral("look"), QStringLiteral("bogus")},
    {QStringLiteral("confirmQuit"), false},
    {QStringLiteral("keepAwake"), false},
    {QStringLiteral("multiController"), false},
    {QStringLiteral("statsOnStart"), true},
  };
  Config writer;
  REQUIRE(writeJson(writer.filePath(), raw));
  Config loaded;
  REQUIRE(loaded.hosts.size() == 2);
  const QString firstId = loaded.hosts.at(0).id;
  EXPECT(!firstId.isEmpty());
  EXPECT(loaded.hosts.at(0).name == QStringLiteral("10.0.0.5"));
  EXPECT(loaded.hosts.at(0).address == QStringLiteral("10.0.0.5"));
  EXPECT(loaded.hosts.at(0).presetMode == QStringLiteral("docked"));
  EXPECT(loaded.hosts.at(0).app.isEmpty());
  EXPECT(loaded.hosts.at(1).id == QStringLiteral("h2"));
  EXPECT(loaded.hosts.at(1).presetMode == QStringLiteral("auto"));
  EXPECT(loaded.hostId == firstId);
  EXPECT(loaded.selectedHost() != nullptr && loaded.selectedHost()->id == firstId);
  EXPECT(loaded.preset(QStringLiteral("handheld")).resolution == QStringLiteral("1280x800"));
  EXPECT(loaded.preset(QStringLiteral("handheld")).fps == 60);
  EXPECT(loaded.preset(QStringLiteral("handheld")).bitrate == 15000);
  EXPECT(loaded.preset(QStringLiteral("handheld")).videoCodec == QStringLiteral("HEVC"));
  EXPECT(!loaded.preset(QStringLiteral("handheld")).hdr);
  EXPECT(loaded.preset(QStringLiteral("docked")).resolution == QStringLiteral("1920x1080"));
  EXPECT(loaded.preset(QStringLiteral("docked")).fps == 60);
  EXPECT(loaded.preset(QStringLiteral("docked")).bitrate == 30000);
  EXPECT(loaded.preset(QStringLiteral("docked")).videoCodec == QStringLiteral("H.264"));
  EXPECT(loaded.preset(QStringLiteral("docked")).hdr);
  EXPECT(loaded.games.value(QStringLiteral("h1")).size() == 2);
  EXPECT(loaded.games.value(QStringLiteral("h1")).first() == QStringLiteral("Hades"));
  EXPECT(!loaded.games.contains(QStringLiteral("h2")));
  EXPECT(loaded.pins.value(QStringLiteral("h1")) == QStringList({QStringLiteral("A"), QStringLiteral("B")}));
  EXPECT(loaded.gamePresets.value(QStringLiteral("h1")).size() == 2);
  EXPECT(loaded.gamePresets.value(QStringLiteral("h1")).value(QStringLiteral("Hades")) == QStringLiteral("docked"));
  EXPECT(loaded.gamePresets.value(QStringLiteral("h1")).value(QStringLiteral("Hollow Knight")) == QStringLiteral("custom"));
  EXPECT(!loaded.gamePresets.value(QStringLiteral("h1")).contains(QStringLiteral("Celeste")));
  const InputChoice gameInput = loaded.gameInputs.value(QStringLiteral("h1")).value(QStringLiteral("Hades"));
  EXPECT(gameInput.swapButtons && gameInput.absoluteMouse);
  EXPECT(gameInput.captureSystemKeys == QStringLiteral("fullscreen"));
  EXPECT(loaded.gameInputs.value(QStringLiteral("h1")).size() == 1);
  EXPECT(loaded.gameCommands.value(QStringLiteral("h1")).size() == 1);
  EXPECT(loaded.gameCommands.value(QStringLiteral("h1")).value(QStringLiteral("Hades")) == QStringLiteral("Hades.exe"));
  EXPECT(loaded.recent.value(QStringLiteral("h1")).size() == 1);
  EXPECT(loaded.recent.value(QStringLiteral("h1")).value(QStringLiteral("Hades")) == 1234);
  EXPECT(loaded.audioConfig == QStringLiteral("stereo"));
  EXPECT(loaded.videoDecoder == QStringLiteral("auto"));
  EXPECT(loaded.videoRenderer == QStringLiteral("auto"));
  EXPECT(loaded.packetSize == 65535);
  EXPECT(loaded.role.isEmpty());
  EXPECT(loaded.look == QStringLiteral("cloud"));
  EXPECT(!loaded.confirmQuit);
  EXPECT(!loaded.keepAwake);
  EXPECT(!loaded.multiController);
  EXPECT(loaded.statsOnStart);

  // Missing optional values keep their defaults.
  REQUIRE(writeJson(writer.filePath(), QJsonObject{{QStringLiteral("hosts"), QJsonArray{}}}));
  Config minimal;
  EXPECT(minimal.hosts.isEmpty());
  EXPECT(minimal.confirmQuit);
  EXPECT(minimal.keepAwake);
  EXPECT(minimal.multiController);
  EXPECT(minimal.packetSize == 0);
  EXPECT(minimal.audioConfig == QStringLiteral("stereo"));
  EXPECT(minimal.look == QStringLiteral("cloud"));
  // Negative packet size is clamped.
  REQUIRE(writeJson(writer.filePath(), QJsonObject{{QStringLiteral("hosts"), QJsonArray{}}, {QStringLiteral("packetSize"), -50}}));
  Config clamped;
  EXPECT(clamped.packetSize == 0);
  // Unreadable JSON falls back to defaults without crashing.
  REQUIRE(writeFile(writer.filePath(), QByteArrayLiteral("{ not json")));
  Config broken;
  EXPECT(broken.hosts.isEmpty());
  EXPECT(broken.preset(QStringLiteral("handheld")).fps == 60);
}

void testConfigHostsAndSelection(Check &check) {
  TestPaths paths(QStringLiteral("config-hosts"));
  Config config;
  QString error;
  EXPECT(!config.upsertHost(QString(), QStringLiteral("PC"), QStringLiteral("   "), QString(), QString(), &error));
  EXPECT(!error.isEmpty());
  EXPECT(config.hosts.isEmpty());
  error.clear();
  EXPECT(!config.upsertHost(QString(), QStringLiteral("PC"), QStringLiteral("10.0.0.1"), QStringLiteral("1234"), QString(), &error));
  EXPECT(!error.isEmpty());
  error.clear();
  EXPECT(!config.upsertHost(QString(), QStringLiteral("PC"), QStringLiteral("10.0.0.1"), QStringLiteral("00:00:00:00:00:00"), QString(), &error));
  EXPECT(!error.isEmpty());
  EXPECT(config.upsertHost(QString(), QStringLiteral("  "), QStringLiteral(" 10.0.0.1 "), QStringLiteral("aa-bb-cc-dd-ee-ff"), QStringLiteral("u1"), &error));
  REQUIRE(config.hosts.size() == 1);
  Host *first = config.selectedHost();
  REQUIRE(first != nullptr);
  const QString id1 = first->id;
  EXPECT(!id1.isEmpty());
  EXPECT(first->name == QStringLiteral("10.0.0.1"));
  EXPECT(first->address == QStringLiteral("10.0.0.1"));
  EXPECT(first->mac == QStringLiteral("AA:BB:CC:DD:EE:FF"));
  EXPECT(first->uid == QStringLiteral("u1"));
  EXPECT(first->app == QStringLiteral("Desktop"));
  EXPECT(first->presetMode == QStringLiteral("auto"));
  EXPECT(config.hostId == id1);
  EXPECT(config.upsertHost(id1, QString(), QStringLiteral("10.0.0.2"), QStringLiteral("11:22:33:44:55:66"), QString()));
  Host *edited = config.hostById(id1);
  REQUIRE(edited != nullptr);
  EXPECT(edited->name == QStringLiteral("10.0.0.2"));
  EXPECT(edited->address == QStringLiteral("10.0.0.2"));
  EXPECT(edited->mac == QStringLiteral("11:22:33:44:55:66"));
  EXPECT(edited->uid == QStringLiteral("u1"));
  EXPECT(config.upsertHost(id1, QStringLiteral("Den"), QStringLiteral("10.0.0.2"), QString(), QStringLiteral("u2")));
  edited = config.hostById(id1);
  REQUIRE(edited != nullptr);
  EXPECT(edited->name == QStringLiteral("Den"));
  EXPECT(edited->mac.isEmpty());
  EXPECT(edited->uid == QStringLiteral("u2"));
  EXPECT(config.upsertHost(QString(), QStringLiteral("PC2"), QStringLiteral("10.0.0.3"), QString(), QStringLiteral("u3")));
  REQUIRE(config.hosts.size() == 2);
  const QString id2 = config.hosts.last().id;
  EXPECT(config.hostId == id2);
  EXPECT(config.selectedHost() != nullptr && config.selectedHost()->id == id2);
  EXPECT(config.hostById(QStringLiteral("missing")) == nullptr);
  const Config &constant = config;
  EXPECT(constant.hostById(id2) != nullptr);
  EXPECT(constant.hostById(QStringLiteral("missing")) == nullptr);
  EXPECT(constant.selectedHost() != nullptr && constant.selectedHost()->id == id2);

  config.games[id1] = QStringList{QStringLiteral("A")};
  config.art[id1] = {{QStringLiteral("A"), QStringLiteral("x")}};
  config.covers[id1] = {{QStringLiteral("A"), QStringLiteral("y")}};
  config.gameIds[id1] = {{QStringLiteral("A"), 1}};
  config.recent[id1] = {{QStringLiteral("A"), 5}};
  config.gamePresets[id1] = {{QStringLiteral("A"), QStringLiteral("docked")}};
  config.pins[id1] = QStringList{QStringLiteral("A")};
  config.gameInputs[id1] = {{QStringLiteral("A"), InputChoice{}}};
  config.gameCommands[id1] = {{QStringLiteral("A"), QStringLiteral("cmd")}};
  config.games[id2] = QStringList{QStringLiteral("B")};
  config.pins[id2] = QStringList{QStringLiteral("B")};
  config.hostId = id1;
  config.removeHost(id1);
  EXPECT(config.hosts.size() == 1);
  EXPECT(config.hosts.first().id == id2);
  EXPECT(config.hostId == id2);
  EXPECT(!config.games.contains(id1) && !config.art.contains(id1) && !config.covers.contains(id1));
  EXPECT(!config.gameIds.contains(id1) && !config.recent.contains(id1) && !config.gamePresets.contains(id1));
  EXPECT(!config.pins.contains(id1) && !config.gameInputs.contains(id1) && !config.gameCommands.contains(id1));
  EXPECT(config.games.value(id2) == QStringList({QStringLiteral("B")}));
  config.removeHost(id2);
  EXPECT(config.hosts.isEmpty());
  EXPECT(config.hostId.isEmpty());
  EXPECT(config.selectedHost() == nullptr);

  // Pins, recent games and launch helpers.
  Config pins;
  REQUIRE(pins.upsertHost(QString(), QStringLiteral("PC"), QStringLiteral("10.0.0.4"), QString(), QString()));
  const QString id = pins.hosts.first().id;
  EXPECT(!pins.isPinned(id, QStringLiteral("Hades")));
  pins.setPinned(id, QStringLiteral("Hades"), true);
  EXPECT(pins.isPinned(id, QStringLiteral("Hades")));
  pins.setPinned(id, QStringLiteral("Hades"), true);
  EXPECT(pins.pins.value(id).size() == 1);
  pins.setPinned(id, QStringLiteral("Celeste"), true);
  EXPECT(pins.pins.value(id).size() == 2);
  pins.setPinned(id, QStringLiteral("Hades"), false);
  EXPECT(!pins.isPinned(id, QStringLiteral("Hades")));
  EXPECT(pins.pins.value(id) == QStringList({QStringLiteral("Celeste")}));
  pins.setPinned(id, QStringLiteral("Celeste"), false);
  EXPECT(!pins.pins.contains(id));
  pins.setPinned(id, QStringLiteral("Hades"), true);
  Config reloadedPins;
  EXPECT(reloadedPins.isPinned(id, QStringLiteral("Hades")));
  pins.recordStreamed(id, QStringLiteral("Hades"));
  Host *recorded = pins.hostById(id);
  REQUIRE(recorded != nullptr);
  EXPECT(recorded->app == QStringLiteral("Hades"));
  EXPECT(pins.recent.value(id).value(QStringLiteral("Hades")) > 0);
  const qint64 firstAt = pins.recent.value(id).value(QStringLiteral("Hades"));
  pins.recordStreamed(id, QStringLiteral("Celeste"));
  EXPECT(pins.recent.value(id).value(QStringLiteral("Celeste")) >= firstAt);
  EXPECT(pins.hostById(id)->app == QStringLiteral("Celeste"));
  pins.recordStreamed(id, QString());
  EXPECT(pins.hostById(id)->app == QStringLiteral("Celeste"));
  pins.recordStreamed(QStringLiteral("missing"), QStringLiteral("Hades"));
  EXPECT(!pins.recent.contains(QStringLiteral("missing")));
}

void testConfigStreamingChoices(Check &check) {
  TestPaths paths(QStringLiteral("config-choices"));
  Config config;
  REQUIRE(config.upsertHost(QString(), QStringLiteral("PC"), QStringLiteral("10.0.0.9"), QString(), QString()));
  const QString id = config.hosts.first().id;
  Host *host = config.hostById(id);
  REQUIRE(host != nullptr);

  host->presetMode = QStringLiteral("handheld");
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), false) == QStringLiteral("handheld"));
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), true) == QStringLiteral("docked"));
  host->presetMode = QStringLiteral("docked");
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), true) == QStringLiteral("docked"));
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), false) == QStringLiteral("handheld"));
  host->presetMode = QStringLiteral("custom");
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), false) == QStringLiteral("custom"));
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), true) == QStringLiteral("custom"));
  host->presetMode = QStringLiteral("auto");
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), true) == QStringLiteral("auto"));
  host->presetMode.clear();
  config.presetMode = QStringLiteral("docked");
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), true) == QStringLiteral("docked"));
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), false) == QStringLiteral("handheld"));
  config.presetMode = QStringLiteral("auto");
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), true) == QStringLiteral("auto"));
  host->presetMode = QStringLiteral("docked");
  config.gamePresets[id][QStringLiteral("Hades")] = QStringLiteral("handheld");
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), true) == QStringLiteral("handheld"));
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), false) == QStringLiteral("handheld"));
  config.gamePresets[id][QStringLiteral("Hades")] = QStringLiteral("custom");
  EXPECT(config.streamingPresetMode(id, QStringLiteral("Hades"), true) == QStringLiteral("custom"));

  host->input = InputChoice{true, QStringLiteral("never"), true};
  const InputChoice unknownGame = config.streamingInput(id, QStringLiteral("Celeste"));
  EXPECT(unknownGame.swapButtons);
  EXPECT(unknownGame.captureSystemKeys == QStringLiteral("never"));
  EXPECT(unknownGame.absoluteMouse);
  config.gameInputs[id][QStringLiteral("Hades")] = InputChoice{false, QStringLiteral("always"), false};
  const InputChoice overridden = config.streamingInput(id, QStringLiteral("Hades"));
  EXPECT(!overridden.swapButtons);
  EXPECT(overridden.captureSystemKeys == QStringLiteral("always"));
  EXPECT(!overridden.absoluteMouse);
  const InputChoice missing = config.streamingInput(QStringLiteral("missing"), QStringLiteral("Hades"));
  EXPECT(!missing.swapButtons);
  EXPECT(missing.captureSystemKeys == QStringLiteral("fullscreen"));
  EXPECT(!missing.absoluteMouse);
  EXPECT(config.hostInput(QStringLiteral("missing")).captureSystemKeys == QStringLiteral("fullscreen"));

  config.gameCommands[id][QStringLiteral("Hades")] = QStringLiteral("  Hades (Mod)  ");
  config.gameCommands[id][QStringLiteral("Celeste")] = QStringLiteral("   ");
  EXPECT(config.launchName(id, QStringLiteral("Hades")) == QStringLiteral("Hades (Mod)"));
  EXPECT(config.launchName(id, QStringLiteral("Celeste")) == QStringLiteral("Celeste"));
  EXPECT(config.launchName(id, QStringLiteral("Unknown")) == QStringLiteral("Unknown"));
  EXPECT(config.launchName(QStringLiteral("missing"), QStringLiteral("Hades")) == QStringLiteral("Hades"));
}

void testConfigBackups(Check &check) {
  TestPaths paths(QStringLiteral("config-backup"));
  const QString backupPath = paths.dir.file(QStringLiteral("backup.json"));
  Config source;
  REQUIRE(source.upsertHost(QString(), QStringLiteral("Den PC"), QStringLiteral("192.168.1.30"),
                            QStringLiteral("aa:bb:cc:dd:ee:01"), QStringLiteral("uid-a")));
  const QString hostId = source.hosts.first().id;
  source.hosts[0].presetMode = QStringLiteral("custom");
  source.hosts[0].input = InputChoice{true, QStringLiteral("always"), false};
  source.presets[QStringLiteral("custom")] = Preset{QStringLiteral("2560x1440"), 120, 50000, QStringLiteral("AV1"), true};
  source.gamePresets[hostId] = {{QStringLiteral("Hades"), QStringLiteral("docked")}};
  source.pins[hostId] = QStringList{QStringLiteral("Hades")};
  source.gameInputs[hostId] = {{QStringLiteral("Hades"), InputChoice{false, QStringLiteral("never"), true}}};
  source.gameCommands[hostId] = {{QStringLiteral("Hades"), QStringLiteral("Hades.exe")}};
  source.recent[hostId] = {{QStringLiteral("Hades"), 1700000000999LL}};
  source.statsOnStart = true;
  source.confirmQuit = false;
  source.audioConfig = QStringLiteral("5.1-surround");
  source.videoDecoder = QStringLiteral("hardware");
  source.videoRenderer = QStringLiteral("vulkan");
  source.reverseScroll = true;
  source.keepAwake = false;
  source.multiController = false;
  source.muteOnFocusLoss = true;
  source.backgroundGamepad = true;
  source.touchscreenTrackpad = true;
  source.packetSize = 1472;
  source.role = QStringLiteral("host");
  source.look = QStringLiteral("dusk");
  source.games[hostId] = QStringList{QStringLiteral("From backup")};
  source.art[hostId] = {{QStringLiteral("From backup"), QStringLiteral("/backup/art.jpg")}};
  source.covers[hostId] = {{QStringLiteral("From backup"), QStringLiteral("/backup/cover.png")}};
  source.gameIds[hostId] = {{QStringLiteral("From backup"), 7}};

  const QJsonObject exported = source.backupData();
  EXPECT(exported.value(QStringLiteral("format")).toString() == QStringLiteral("solstice-backup"));
  EXPECT(exported.value(QStringLiteral("version")).toInt() == 1);
  EXPECT(QDateTime::fromString(exported.value(QStringLiteral("exportedAt")).toString(), Qt::ISODate).isValid());
  REQUIRE(source.writeBackup(backupPath));
  EXPECT(QFileInfo(backupPath).exists());
  QFile::remove(source.filePath());

  Config target;
  REQUIRE(target.upsertHost(QString(), QStringLiteral("Old name"), QStringLiteral("10.1.1.1"), QString(), QString()));
  const QString targetHostId = target.hosts.first().id;
  target.games[targetHostId] = QStringList{QStringLiteral("Local only")};
  target.art[targetHostId] = {{QStringLiteral("Local only"), QStringLiteral("/local/art.jpg")}};
  target.covers[targetHostId] = {{QStringLiteral("Local only"), QStringLiteral("/local/cover.png")}};
  target.gameIds[targetHostId] = {{QStringLiteral("Local only"), 9}};
  target.statsOnStart = false;
  QString error;
  REQUIRE(target.readBackup(backupPath, &error));
  EXPECT(error.isEmpty());
  REQUIRE(target.hosts.size() == 1);
  EXPECT(target.hosts.first().id == hostId);
  EXPECT(target.hosts.first().name == QStringLiteral("Den PC"));
  EXPECT(target.hosts.first().address == QStringLiteral("192.168.1.30"));
  EXPECT(target.hosts.first().mac == QStringLiteral("AA:BB:CC:DD:EE:01"));
  EXPECT(target.hosts.first().uid == QStringLiteral("uid-a"));
  EXPECT(target.hosts.first().presetMode == QStringLiteral("custom"));
  EXPECT(target.hosts.first().input.swapButtons);
  EXPECT(target.hosts.first().input.captureSystemKeys == QStringLiteral("always"));
  EXPECT(target.selectedHost() != nullptr && target.selectedHost()->id == hostId);
  const Preset custom = target.preset(QStringLiteral("custom"));
  EXPECT(custom.resolution == QStringLiteral("2560x1440"));
  EXPECT(custom.fps == 120);
  EXPECT(custom.bitrate == 50000);
  EXPECT(custom.videoCodec == QStringLiteral("AV1"));
  EXPECT(custom.hdr);
  EXPECT(target.gamePresets.value(hostId).value(QStringLiteral("Hades")) == QStringLiteral("docked"));
  EXPECT(target.pins.value(hostId) == QStringList({QStringLiteral("Hades")}));
  EXPECT(target.gameInputs.value(hostId).value(QStringLiteral("Hades")).captureSystemKeys == QStringLiteral("never"));
  EXPECT(target.gameCommands.value(hostId).value(QStringLiteral("Hades")) == QStringLiteral("Hades.exe"));
  EXPECT(target.recent.value(hostId).value(QStringLiteral("Hades")) == 1700000000999LL);
  EXPECT(target.statsOnStart);
  EXPECT(!target.confirmQuit);
  EXPECT(target.audioConfig == QStringLiteral("5.1-surround"));
  EXPECT(target.videoDecoder == QStringLiteral("hardware"));
  EXPECT(target.videoRenderer == QStringLiteral("vulkan"));
  EXPECT(target.reverseScroll);
  EXPECT(!target.keepAwake);
  EXPECT(!target.multiController);
  EXPECT(target.muteOnFocusLoss);
  EXPECT(target.backgroundGamepad);
  EXPECT(target.touchscreenTrackpad);
  EXPECT(target.packetSize == 1472);
  EXPECT(target.role == QStringLiteral("host"));
  EXPECT(target.look == QStringLiteral("dusk"));
  // Local games, pictures and chosen covers stay with this Deck.
  EXPECT(target.games.value(targetHostId) == QStringList({QStringLiteral("Local only")}));
  EXPECT(target.art.value(targetHostId).value(QStringLiteral("Local only")) == QStringLiteral("/local/art.jpg"));
  EXPECT(target.covers.value(targetHostId).value(QStringLiteral("Local only")) == QStringLiteral("/local/cover.png"));
  EXPECT(target.gameIds.value(targetHostId).value(QStringLiteral("Local only")) == 9);
  EXPECT(!target.games.contains(hostId));

  // Invalid files are refused and leave the current settings untouched.
  QFile::remove(source.filePath());
  Config kept;
  REQUIRE(kept.upsertHost(QString(), QStringLiteral("Keep me"), QStringLiteral("10.2.2.2"), QString(), QString()));
  const QString keptId = kept.hosts.first().id;
  const QList<QByteArray> brokenFiles = {
    QByteArrayLiteral("not json"),
    QByteArrayLiteral("[]"),
    QByteArrayLiteral("{\"format\":\"other\",\"hosts\":[]}"),
    QByteArrayLiteral("{\"format\":\"solstice-backup\",\"hosts\":{}}"),
  };
  for (const QByteArray &broken : brokenFiles) {
    QString refusal;
    EXPECT(!kept.restoreBackup(broken, &refusal));
    EXPECT(!refusal.isEmpty());
    EXPECT(kept.hosts.size() == 1);
    EXPECT(kept.hosts.first().name == QStringLiteral("Keep me"));
    EXPECT(kept.hosts.first().id == keptId);
    EXPECT(!kept.statsOnStart);
  }
  QString missingError;
  EXPECT(!kept.readBackup(paths.dir.file(QStringLiteral("missing.json")), &missingError));
  EXPECT(!missingError.isEmpty());
  EXPECT(kept.hosts.first().name == QStringLiteral("Keep me"));
}

// ---- Moonlight config and settings -------------------------------------------------------------

void testMoonConfigEncoding(Check &check) {
  const QByteArray certificate = "-----BEGIN CERTIFICATE-----\nQUJD\n-----END CERTIFICATE-----\n";
  EXPECT(MoonConfig::decode(MoonConfig::encodeBytes(certificate)) == certificate);
  const QByteArray tricky = QByteArray("A \"quoted\" \\ value\nline two");
  EXPECT(MoonConfig::decode(MoonConfig::encode(tricky)) == tricky);
  const QByteArray unicode = QStringLiteral("café — 日本語\n\tend").toUtf8();
  const QByteArray encodedUnicode = MoonConfig::encode(unicode);
  EXPECT(encodedUnicode.startsWith('"') && encodedUnicode.endsWith('"'));
  EXPECT(encodedUnicode.contains("\\x"));
  EXPECT(encodedUnicode.contains("caf\\xe9"));
  EXPECT(encodedUnicode.contains("\\n\\x9\\x65nd"));
  EXPECT(MoonConfig::decode(MoonConfig::encode(QByteArrayLiteral("tab\tend\r\n"))) == QByteArrayLiteral("tab\tend\r\n"));
  EXPECT(MoonConfig::encode(QByteArrayLiteral("abc")).startsWith('"'));
  EXPECT(MoonConfig::encode(QByteArrayLiteral("abc")).endsWith('"'));
  EXPECT(MoonConfig::decode(QByteArrayLiteral("\"@ByteArray(abc)\"")) == QByteArrayLiteral("abc"));
  EXPECT(MoonConfig::decode(QByteArrayLiteral("\"line\\nnext\"")) == QByteArrayLiteral("line\nnext"));
  EXPECT(MoonConfig::decode(QByteArrayLiteral("\"\\x41\"")) == QByteArrayLiteral("A"));
  EXPECT(MoonConfig::decode(QByteArrayLiteral("\"\\q\"")) == QByteArrayLiteral("q"));
}

void testMoonConfigFiles(Check &check) {
  TestPaths paths(QStringLiteral("moonconfig"));
  const QByteArray cert1 = "-----BEGIN CERTIFICATE-----\nQUJD\n-----END CERTIFICATE-----\n";
  const QByteArray cert2 = "-----BEGIN CERTIFICATE-----\nREVG\n-----END CERTIFICATE-----\n";
  const QByteArray key = "-----BEGIN PRIVATE KEY-----\nQUJD\n-----END PRIVATE KEY-----\n";
  const QString where = paths.dir.file(QStringLiteral("PossiblyPengu/Solstice.conf"));
  // Existing unrelated settings survive the first write.
  REQUIRE(writeFile(where, QByteArrayLiteral("[settings]\nkeep=yes\n")));
  EXPECT(!MoonConfig::saveComputer(QString(), QStringLiteral("1.2.3.4"), 47989, QStringLiteral("u1"),
                                   QStringLiteral("PC"), cert1));
  REQUIRE(MoonConfig::saveComputer(where, QStringLiteral("192.168.1.10"), 47989, QStringLiteral("uid-1"),
                                   QStringLiteral("Living Room"), cert1));
  QByteArray raw = readFile(where);
  EXPECT(raw.contains("[settings]"));
  EXPECT(raw.contains("keep=yes"));
  EXPECT(raw.contains("[hosts]"));
  EXPECT(raw.contains("size=1"));
  EXPECT(raw.contains("1\\hostname=\"Living Room\""));
  EXPECT(raw.contains("1\\uuid=\"uid-1\""));
  EXPECT(raw.contains("1\\manualaddress=\"192.168.1.10\""));
  EXPECT(raw.contains("1\\srvcert="));
  EXPECT(raw.contains("@ByteArray("));
  EXPECT(MoonConfig::computerCertificate(where, QStringLiteral("192.168.1.10"), QStringLiteral("uid-1")) == cert1);
  EXPECT(MoonConfig::computerCertificate(where, QStringLiteral("192.168.1.10"), QString()) == cert1);
  EXPECT(MoonConfig::computerCertificate(where, QStringLiteral("10.9.9.9"), QStringLiteral("nope")).isEmpty());

  REQUIRE(MoonConfig::saveComputer(where, QStringLiteral("192.168.1.20"), 47989, QStringLiteral("uid-2"),
                                   QStringLiteral("Office PC"), cert2));
  raw = readFile(where);
  EXPECT(raw.contains("size=2"));
  EXPECT(MoonConfig::computerCertificate(where, QStringLiteral("192.168.1.20"), QStringLiteral("uid-2")) == cert2);
  EXPECT(MoonConfig::computerCertificate(where, QStringLiteral("192.168.1.10"), QStringLiteral("uid-1")) == cert1);

  // Updating a known host keeps its place and replaces its certificate.
  REQUIRE(MoonConfig::saveComputer(where, QStringLiteral("192.168.1.11"), 48000, QStringLiteral("uid-1"),
                                   QStringLiteral("Living Room"), cert2));
  raw = readFile(where);
  EXPECT(raw.contains("size=2"));
  EXPECT(MoonConfig::computerCertificate(where, QStringLiteral("192.168.1.11"), QStringLiteral("uid-1")) == cert2);
  EXPECT(MoonConfig::computerCertificate(where, QStringLiteral("192.168.1.20"), QStringLiteral("uid-2")) == cert2);

  // The backup host list is preferred when it holds hosts.
  const QString backupWhere = paths.dir.file(QStringLiteral("backup-hosts.conf"));
  QByteArray backupText;
  backupText += "[hostsbackup]\n";
  backupText += "size=1\n";
  backupText += "1\\hostname=\"Backup\"\n";
  backupText += "1\\uuid=\"u-backup\"\n";
  backupText += "1\\manualaddress=\"192.168.5.5\"\n";
  backupText += "1\\srvcert=" + MoonConfig::encodeBytes(cert1) + "\n\n";
  backupText += "[hosts]\n";
  backupText += "size=1\n";
  backupText += "1\\hostname=\"Main\"\n";
  backupText += "1\\uuid=\"u-main\"\n";
  backupText += "1\\manualaddress=\"192.168.6.6\"\n";
  backupText += "1\\srvcert=" + MoonConfig::encodeBytes(cert2) + "\n";
  REQUIRE(writeFile(backupWhere, backupText));
  EXPECT(MoonConfig::computerCertificate(backupWhere, QStringLiteral("192.168.5.5"), QString()) == cert1);
  EXPECT(MoonConfig::computerCertificate(backupWhere, QStringLiteral("192.168.6.6"), QString()).isEmpty());

  // Identity documents written by Moonlight are read back.
  const QString identityFile = paths.dir.file(QStringLiteral("identity.conf"));
  const QByteArray identityText = QByteArrayLiteral("[General]\ncertificate=") + MoonConfig::encodeBytes(cert1)
    + QByteArrayLiteral("\nkey=") + MoonConfig::encodeBytes(key) + QByteArrayLiteral("\n");
  REQUIRE(writeFile(identityFile, identityText));
  QByteArray gotCert;
  QByteArray gotKey;
  EXPECT(MoonConfig::identity(identityFile, &gotCert, &gotKey));
  EXPECT(gotCert == cert1);
  EXPECT(gotKey == key);
  EXPECT(MoonConfig::identity(identityFile, nullptr, nullptr));
  EXPECT(!MoonConfig::identity(QString(), &gotCert, &gotKey));
  EXPECT(!MoonConfig::identity(paths.dir.file(QStringLiteral("missing.conf")), &gotCert, &gotKey));
  REQUIRE(writeFile(identityFile, QByteArrayLiteral("[General]\ncertificate=\"not a cert\"\nkey=\"not a key\"\n")));
  EXPECT(!MoonConfig::identity(identityFile, &gotCert, &gotKey));
  REQUIRE(writeFile(identityFile, QByteArrayLiteral("[General]\ncertificate=") + MoonConfig::encodeBytes(cert1) + QByteArrayLiteral("\n")));
  EXPECT(!MoonConfig::identity(identityFile, nullptr, nullptr));
#ifdef Q_OS_WIN
  EXPECT(MoonConfig::file(false).isEmpty());
#else
  const QString expectedFile = QDir(qEnvironmentVariable("XDG_CONFIG_HOME")).filePath(QStringLiteral("PossiblyPengu/Solstice.conf"));
  EXPECT(MoonConfig::file(false) == expectedFile);
#endif
}

void testMoonlightSettingsMigration(Check &check) {
  TempDir dir(QStringLiteral("moonlight-settings"));
  QDir().mkpath(dir.file(QStringLiteral("settings")));
  struct FormatGuard {
    QSettings::Format old;
    ~FormatGuard() { QSettings::setDefaultFormat(old); }
  } formatGuard{QSettings::defaultFormat()};
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.file(QStringLiteral("settings")));

  {
    QSettings legacy(QStringLiteral("Moonlight Game Streaming Project"), QStringLiteral("Moonlight"));
    legacy.clear();
    legacy.setValue(QStringLiteral("certificate"), QByteArrayLiteral("CERT"));
    legacy.setValue(QStringLiteral("key"), QByteArrayLiteral("KEY"));
    legacy.setValue(QStringLiteral("uniqueid"), QStringLiteral("legacy-id"));
    legacy.sync();
  }
  {
    QSettings current(QStringLiteral("PossiblyPengu"), QStringLiteral("Solstice"));
    current.clear();
    current.sync();
  }
  {
    MoonlightSettings settings;
    EXPECT(settings.value(QStringLiteral("certificate")).toByteArray() == QByteArrayLiteral("CERT"));
    EXPECT(settings.value(QStringLiteral("key")).toByteArray() == QByteArrayLiteral("KEY"));
    EXPECT(settings.value(QStringLiteral("uniqueid")).toString() == QStringLiteral("legacy-id"));
  }
  // The old Moonlight store is left as it was.
  {
    QSettings legacy(QStringLiteral("Moonlight Game Streaming Project"), QStringLiteral("Moonlight"));
    EXPECT(legacy.value(QStringLiteral("uniqueid")).toString() == QStringLiteral("legacy-id"));
  }
  // Once Solstice has settings of its own, later launches do not overwrite them.
  {
    QSettings current(QStringLiteral("PossiblyPengu"), QStringLiteral("Solstice"));
    current.setValue(QStringLiteral("uniqueid"), QStringLiteral("solstice-id"));
    current.sync();
  }
  {
    MoonlightSettings settings;
    EXPECT(settings.value(QStringLiteral("uniqueid")).toString() == QStringLiteral("solstice-id"));
  }
  // Without legacy settings the constructor leaves the store alone.
  {
    QSettings legacy(QStringLiteral("Moonlight Game Streaming Project"), QStringLiteral("Moonlight"));
    legacy.clear();
    legacy.sync();
  }
  {
    QSettings current(QStringLiteral("PossiblyPengu"), QStringLiteral("Solstice"));
    current.clear();
    current.sync();
  }
  {
    MoonlightSettings settings;
    EXPECT(settings.allKeys().isEmpty());
  }
}

// ---- covers ------------------------------------------------------------------------------------

void testCoverNames(Check &check) {
  EXPECT(Covers::plainName(QStringLiteral("Hades™")) == QStringLiteral("hades"));
  EXPECT(Covers::plainName(QStringLiteral("Pokémon® — Red & Blue (TM)  ")) == QStringLiteral("pokemon red and blue"));
  EXPECT(Covers::plainName(QStringLiteral("Final Fantasy VII")) == QStringLiteral("final fantasy 7"));
  EXPECT(Covers::plainName(QStringLiteral("Super Mario III")) == QStringLiteral("super mario 3"));
  EXPECT(Covers::plainName(QStringLiteral("Mii Maker")) == QStringLiteral("mii maker"));
  EXPECT(Covers::plainName(QStringLiteral("  --  ")).isEmpty());
  EXPECT(Covers::plainName(QString()).isEmpty());
  EXPECT(Covers::steamPictureUrl(QStringLiteral("620")).endsWith(QStringLiteral("/620/library_600x900.jpg")));
  EXPECT(Covers::steamPicture(QString()).isEmpty());
}

void testCoverSave(Check &check) {
  TestPaths paths(QStringLiteral("covers"));
  QImage image(24, 36, QImage::Format_ARGB32);
  image.fill(Qt::red);
  const QByteArray png = pngBytes(image);
  REQUIRE(!png.isEmpty());
  QString error;
  const QString path = Covers::saveCover(QStringLiteral("host/with spaces"), QStringLiteral("Game: Title?"), png, &error);
  REQUIRE(!path.isEmpty());
  EXPECT(error.isEmpty());
  EXPECT(QFileInfo::exists(path));
  EXPECT(QFileInfo(path).fileName().endsWith(QStringLiteral(".png")));
  EXPECT(!QFileInfo(path).fileName().contains(QLatin1Char(':')));
  EXPECT(!QFileInfo(path).fileName().contains(QLatin1Char('?')));
#ifdef Q_OS_WIN
  const QString coversRoot = QDir(qEnvironmentVariable("APPDATA")).filePath(QStringLiteral("Solstice/covers/host-with-spaces"));
#else
  const QString coversRoot = QDir(qEnvironmentVariable("XDG_CONFIG_HOME")).filePath(QStringLiteral("Solstice/covers/host-with-spaces"));
#endif
  const QString savedDir = QDir::cleanPath(QFileInfo(path).absolutePath());
  const QString expectedDir = QDir::cleanPath(coversRoot);
#ifdef Q_OS_WIN
  EXPECT(savedDir.compare(expectedDir, Qt::CaseInsensitive) == 0);
#else
  EXPECT(savedDir == expectedDir);
#endif
  const QImage saved(path);
  EXPECT(saved.width() == 24);
  EXPECT(saved.height() == 36);
  EXPECT(Covers::saveCover(QStringLiteral("host/with spaces"), QStringLiteral("Game: Title?"), png, nullptr) == path);
  const QString other = Covers::saveCover(QStringLiteral("host/with spaces"), QStringLiteral("Another Game"), png);
  EXPECT(!other.isEmpty());
  EXPECT(other != path);
  EXPECT(QFileInfo::exists(other));

  QImage tall(6, 1500, QImage::Format_ARGB32);
  tall.fill(Qt::blue);
  const QByteArray tallPng = pngBytes(tall);
  const QString tallPath = Covers::saveCover(QStringLiteral("h"), QStringLiteral("Tall"), tallPng);
  REQUIRE(!tallPath.isEmpty());
  const QImage tallSaved(tallPath);
  EXPECT(tallSaved.height() == 1200);
  EXPECT(tallSaved.width() > 0 && tallSaved.width() <= 6);

  error.clear();
  const QString invalid = Covers::saveCover(QStringLiteral("h"), QStringLiteral("Broken"), QByteArrayLiteral("not an image"), &error);
  EXPECT(invalid.isEmpty());
  EXPECT(!error.isEmpty());
  EXPECT(Covers::saveCover(QStringLiteral("h"), QStringLiteral("Broken"), QByteArrayLiteral("not an image")).isEmpty());
}

// ---- host engine files and settings ------------------------------------------------------------

void testHostEngineFiles(Check &check) {
  TestPaths paths(QStringLiteral("host-files"));
  EnvGuard hostEnv;
  const QString engine = paths.dir.file(QStringLiteral("engine"));
  hostEnv.set(QStringLiteral("SOLSTICE_HOST_TEST"), QByteArrayLiteral("1"));
  hostEnv.set(QStringLiteral("SOLSTICE_HOST_DIR"), engine.toUtf8());
  hostEnv.set(QStringLiteral("SOLSTICE_HOST_STATE"), QByteArrayLiteral("running"));
  REQUIRE(writeFile(QDir(engine).filePath(QStringLiteral("version.txt")), QByteArrayLiteral(" 1.2.3 \n")));
  REQUIRE(writeFile(QDir(engine).filePath(QStringLiteral("solstice-host.exe")), QByteArray()));
  {
    HostManager host;
    EXPECT(host.installedVersion() == QStringLiteral("1.2.3"));
    EXPECT(host.installed());
    EXPECT(host.running());
    EXPECT(host.webUiUrl() == QStringLiteral("https://localhost:47990"));
    EXPECT(host.webUiAddress().startsWith(QStringLiteral("https://")));
    EXPECT(host.webUiAddress().endsWith(QStringLiteral(":47990")));
    EXPECT(host.engineCanChangeGames(false));
    EXPECT(!host.engineCanChangeGames(true));
    hostEnv.set(QStringLiteral("SOLSTICE_HOST_STATE"), QByteArrayLiteral("stopped"));
    EXPECT(!host.running());
    EXPECT(host.installed());
    EXPECT(host.engineCanChangeGames(true));
    hostEnv.set(QStringLiteral("SOLSTICE_HOST_STATE"), QByteArrayLiteral("missing"));
    EXPECT(!host.installed());
    QString message;
    EXPECT(host.pendingPairings(&message).isEmpty());
    EXPECT(message.contains(QStringLiteral("host is not running")));
    EXPECT(!host.unpairClient(QStringLiteral("u1"), &message));
    EXPECT(!message.isEmpty());
    hostEnv.set(QStringLiteral("SOLSTICE_HOST_STATE"), QByteArrayLiteral("running"));
  }
  {
    HostManager host;
    QList<HostStream> streams;
    streams.append(HostStream{QStringLiteral("Old")});
    EXPECT(host.activeStreams(&streams));
    EXPECT(streams.isEmpty());
  }
  // Installed with an empty version file counts as not installed.
  REQUIRE(writeFile(QDir(engine).filePath(QStringLiteral("version.txt")), QByteArrayLiteral("   \n")));
  {
    HostManager host;
    EXPECT(host.installedVersion().isEmpty());
    EXPECT(!host.installed());
  }
  // Streaming comes from the newest connect/disconnect markers in the log.
  const QString logPath = QDir(engine).filePath(QStringLiteral("config/sunshine.log"));
  {
    HostManager host;
    EXPECT(!host.streaming());
    REQUIRE(writeFile(logPath, QByteArrayLiteral("CLIENT CONNECTED\n")));
    EXPECT(host.streaming());
    REQUIRE(writeFile(logPath, QByteArrayLiteral("CLIENT CONNECTED\nCLIENT DISCONNECTED\n")));
    EXPECT(!host.streaming());
    REQUIRE(writeFile(logPath, QByteArrayLiteral("CLIENT CONNECTED\nPing Timeout\n")));
    EXPECT(!host.streaming());
    REQUIRE(writeFile(logPath, QByteArrayLiteral("CLIENT CONNECTED\nCLIENT DISCONNECTED\nCLIENT CONNECTED\n")));
    EXPECT(host.streaming());
    QByteArray oldConnect = QByteArrayLiteral("CLIENT CONNECTED\n");
    oldConnect.append(QByteArray(250000, 'x'));
    oldConnect.append('\n');
    REQUIRE(writeFile(logPath, oldConnect));
    EXPECT(!host.streaming());
    oldConnect.append(QByteArrayLiteral("CLIENT CONNECTED\n"));
    REQUIRE(writeFile(logPath, oldConnect));
    EXPECT(host.streaming());
  }
  // Paired devices from the engine state file.
  {
    HostManager host;
    EXPECT(host.pairedClients().isEmpty());
    const QString statePath = QDir(engine).filePath(QStringLiteral("config/sunshine_state.json"));
    const QJsonObject state{{QStringLiteral("root"), QJsonObject{{QStringLiteral("named_devices"), QJsonArray{
      QJsonObject{{QStringLiteral("uuid"), QStringLiteral("u1")}, {QStringLiteral("name"), QStringLiteral("Deck")}},
      QJsonObject{{QStringLiteral("uuid"), QStringLiteral("u2")}, {QStringLiteral("enabled"), false}},
      QJsonObject{{QStringLiteral("name"), QStringLiteral("No id")}, {QStringLiteral("enabled"), QStringLiteral("false")}},
      QJsonObject{{QStringLiteral("uuid"), QStringLiteral("u4")}, {QStringLiteral("name"), QStringLiteral("On")}, {QStringLiteral("enabled"), true}},
    }}}}};
    REQUIRE(writeJson(statePath, state));
    const QList<HostDevice> devices = host.pairedClients();
    REQUIRE(devices.size() == 4);
    EXPECT(devices.at(0).uuid == QStringLiteral("u1") && devices.at(0).name == QStringLiteral("Deck") && devices.at(0).enabled);
    EXPECT(devices.at(1).name == QStringLiteral("u2") && !devices.at(1).enabled);
    EXPECT(devices.at(2).name == QStringLiteral("No id") && !devices.at(2).enabled);
    EXPECT(devices.at(3).enabled);
    REQUIRE(writeFile(statePath, QByteArrayLiteral("not json")));
    EXPECT(host.pairedClients().isEmpty());
  }
  // Offers come from apps.json and keep relative pictures in the engine folder.
  {
    HostManager host;
    const QString appsPath = QDir(engine).filePath(QStringLiteral("config/apps.json"));
    EXPECT(host.offers().isEmpty());
    const QString relativeArt = QDir(engine).filePath(QStringLiteral("assets/hades.png"));
    REQUIRE(writeFile(relativeArt, QByteArrayLiteral("png")));
    const QString absoluteArt = paths.dir.file(QStringLiteral("celeste.png"));
    REQUIRE(writeFile(absoluteArt, QByteArrayLiteral("png")));
    const QJsonObject apps{{QStringLiteral("apps"), QJsonArray{
      QJsonObject{{QStringLiteral("name"), QStringLiteral("Hades")}, {QStringLiteral("solstice-id"), QStringLiteral("steam:1")}, {QStringLiteral("image-path"), QStringLiteral("hades.png")}},
      QJsonObject{{QStringLiteral("name"), QStringLiteral("   ")}},
      QJsonObject{{QStringLiteral("name"), QStringLiteral("Cost $$5")}, {QStringLiteral("image-path"), absoluteArt}},
      QJsonObject{{QStringLiteral("name"), QStringLiteral("Bare")}, {QStringLiteral("image-path"), QStringLiteral("missing.png")}},
    }}};
    REQUIRE(writeJson(appsPath, apps));
    const QList<HostApp> offers = host.offers();
    REQUIRE(offers.size() == 3);
    EXPECT(offers.at(0).name == QStringLiteral("Hades"));
    EXPECT(offers.at(0).id == QStringLiteral("steam:1"));
    EXPECT(offers.at(0).index == 0);
    EXPECT(offers.at(0).art == QFileInfo(relativeArt).absoluteFilePath());
    EXPECT(offers.at(1).name == QStringLiteral("Cost $5"));
    EXPECT(offers.at(1).index == 2);
    EXPECT(offers.at(1).art == QFileInfo(absoluteArt).absoluteFilePath());
    EXPECT(offers.at(1).id.isEmpty());
    EXPECT(offers.at(2).name == QStringLiteral("Bare"));
    EXPECT(offers.at(2).index == 3);
    EXPECT(offers.at(2).art.isEmpty());

    QString message;
    EXPECT(!host.removeGame(QString(), &message));
    EXPECT(!message.isEmpty());
    hostEnv.set(QStringLiteral("SOLSTICE_HOST_STATE"), QByteArrayLiteral("running"));
    REQUIRE(writeFile(logPath, QByteArrayLiteral("CLIENT CONNECTED\n")));
    message.clear();
    EXPECT(!host.removeGame(QStringLiteral("steam:1"), &message));
    EXPECT(message.contains(QStringLiteral("streaming")));
    REQUIRE(writeFile(logPath, QByteArrayLiteral("CLIENT DISCONNECTED\n")));
    EXPECT(host.removeGame(QStringLiteral("missing"), nullptr));
    hostEnv.set(QStringLiteral("SOLSTICE_HOST_STATE"), QByteArrayLiteral("stopped"));
    message.clear();
    EXPECT(!host.removeGame(QStringLiteral("steam:1"), &message));
    EXPECT(message.contains(QStringLiteral("Start hosting first")));
    hostEnv.set(QStringLiteral("SOLSTICE_HOST_STATE"), QByteArrayLiteral("running"));
    message.clear();
    EXPECT(!host.addProgram(paths.dir.file(QStringLiteral("missing.exe")), &message));
    EXPECT(!message.isEmpty());
  }
  // Trusted devices are kept in the host settings file.
  {
    HostManager host;
    EXPECT(host.trustedDevices().isEmpty());
    host.trustDevice(QString(), QStringLiteral("192.168.1.50"));
    EXPECT(host.isTrusted(QStringLiteral("192.168.1.50")));
    {
      const QList<HostDevice> trusted = host.trustedDevices();
      EXPECT(trusted.size() == 1 && trusted.first().name == QStringLiteral("192.168.1.50"));
    }
    host.trustDevice(QStringLiteral("Deck"), QStringLiteral("192.168.1.50"));
    EXPECT(host.trustedDevices().size() == 1);
    EXPECT(host.trustedDevices().first().name == QStringLiteral("Deck"));
    host.trustDevice(QStringLiteral("Deck 2"), QStringLiteral("192.168.1.51"));
    EXPECT(host.trustedDevices().size() == 2);
    host.trustDevice(QStringLiteral("No address"), QString());
    EXPECT(host.trustedDevices().size() == 2);
    host.untrustDevice(QStringLiteral("192.168.1.50"));
    EXPECT(!host.isTrusted(QStringLiteral("192.168.1.50")));
    EXPECT(host.isTrusted(QStringLiteral("192.168.1.51")));
    host.untrustDevice(QStringLiteral("missing"));
    EXPECT(host.trustedDevices().size() == 1);
  }
  // Game folders are remembered and de-duplicated.
  {
    HostManager host;
    EXPECT(host.gameFolders().isEmpty());
    EXPECT(host.setGameFolder(QStringLiteral("C:\\Games\\One"), true));
    EXPECT(host.gameFolders() == QStringList({QStringLiteral("C:/Games/One")}));
    EXPECT(host.setGameFolder(QStringLiteral("c:/games/one"), true));
    EXPECT(host.gameFolders().size() == 1);
    EXPECT(host.setGameFolder(QStringLiteral("D:\\Games\\Two"), true));
    EXPECT(host.gameFolders().size() == 2);
    EXPECT(host.setGameFolder(QStringLiteral("C:/Games/One"), false));
    EXPECT(host.gameFolders() == QStringList({QStringLiteral("D:/Games/Two")}));
    HostManager again;
    EXPECT(again.gameFolders() == QStringList({QStringLiteral("D:/Games/Two")}));
  }
  // Keep awake and start at login settings.
  {
    HostManager host;
    EXPECT(!host.keepAwake());
    host.setKeepAwake(true);
    EXPECT(host.keepAwake());
    EXPECT(readJson(host.settingsPath()).value(QStringLiteral("keepAwake")).toBool());
    host.setKeepAwake(false);
    EXPECT(!host.keepAwake());
    EXPECT(!readJson(host.settingsPath()).value(QStringLiteral("keepAwake")).toBool(false));
    EXPECT(host.startAtLogin());
#ifndef Q_OS_WIN
    host.setStartAtLogin(false);
    EXPECT(!host.startAtLogin());
    EXPECT(readJson(host.settingsPath()).contains(QStringLiteral("startAtLogin")));
    host.setStartAtLogin(true);
    EXPECT(host.startAtLogin());
#endif
  }
  // Close-game command writes its helper and validates the path.
  {
    HostManager host;
    EXPECT(host.closeCommand(QString()).isEmpty());
    EXPECT(host.closeCommand(QStringLiteral("Games/Hades")).isEmpty());
    EXPECT(host.closeCommand(QStringLiteral("C:/Games")).isEmpty());
    EXPECT(host.closeCommand(QStringLiteral("C:/Games/\"Bad")).isEmpty());
    const QString command = host.closeCommand(QStringLiteral("C:\\Games\\Hades"));
    EXPECT(command.contains(QStringLiteral("powershell.exe")));
    EXPECT(command.contains(QStringLiteral("close-game.ps1")));
    EXPECT(command.contains(QStringLiteral("C:\\Games\\Hades")));
    const QString script = QDir(qEnvironmentVariable("LOCALAPPDATA")).filePath(QStringLiteral("Solstice/config/close-game.ps1"));
    const QByteArray scriptBytes = readFile(script);
    EXPECT(scriptBytes.startsWith("\xEF\xBB\xBF"));
    EXPECT(scriptBytes.contains("param("));
  }
  // Options read sunshine.conf and offer the gamepads the driver supports.
  {
    const QString conf = QDir(engine).filePath(QStringLiteral("config/sunshine.conf"));
    REQUIRE(writeFile(conf, QByteArrayLiteral(
      "gamepad = ds4\n"
      "gamepad_driver = bogus\n"
      "dd_configuration_option = verify_only\n")));
    HostManager host;
    const HostOptions options = host.options();
    EXPECT(options.gamepad == QStringLiteral("ds4"));
    EXPECT(options.gamepadDriver == QStringLiteral("all"));
    EXPECT(options.matchScreen);
    if (host.controllerDriver() == QLatin1String("virtualhid")) {
      EXPECT(options.gamepads.contains(QStringLiteral("xone")));
    } else {
      EXPECT(options.gamepads == QStringList({QStringLiteral("auto"), QStringLiteral("x360"), QStringLiteral("ds4")}));
      EXPECT(!options.gamepads.contains(QStringLiteral("xone")));
    }
    REQUIRE(writeFile(conf, QByteArrayLiteral(
      "gamepad = nonsense\n"
      "gamepad_driver = vigembus\n"
      "dd_configuration_option = disabled\n")));
    HostManager second;
    const HostOptions secondOptions = second.options();
    EXPECT(secondOptions.gamepad == QStringLiteral("auto"));
    EXPECT(secondOptions.gamepadDriver == QStringLiteral("vigembus"));
    EXPECT(!secondOptions.matchScreen);
    REQUIRE(writeFile(conf, QByteArrayLiteral("gamepad = x360\n")));
    HostManager third;
    const HostOptions thirdOptions = third.options();
    EXPECT(thirdOptions.gamepad == QStringLiteral("x360"));
    EXPECT(thirdOptions.gamepadDriver == QStringLiteral("all"));
    EXPECT(!thirdOptions.matchScreen);
  }
}

// ---- Steam shortcuts ---------------------------------------------------------------------------

void testSteamShortcuts(Check &check) {
  TempDir dir(QStringLiteral("steam"));
  EnvGuard env;
  const QString steamRoot = dir.file(QStringLiteral("steam"));
  const QString configDir = QDir(steamRoot).filePath(QStringLiteral("userdata/123/config"));
  REQUIRE(writeFile(QDir(configDir).filePath(QStringLiteral("localconfig.vdf")), QByteArrayLiteral("\"UserLocalConfigStore\" {}\n")));
  const QString shortcuts = QDir(configDir).filePath(QStringLiteral("shortcuts.vdf"));
  env.set(QStringLiteral("SOLSTICE_STEAM_DIR"), steamRoot.toUtf8());

  QString message;
  const QString game = QStringLiteral("Half-Life® 2");
  const QByteArray encodedGame = game.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
  EXPECT(addGameToSteam(QStringLiteral("h1"), game, &message));
  EXPECT(message.contains(QStringLiteral("Solstice:")));
  REQUIRE(QFileInfo::exists(shortcuts));
  QByteArray raw = readFile(shortcuts);
  EXPECT(raw.contains("Solstice: Half-Life"));
  EXPECT(raw.contains("--solstice-host=h1"));
  EXPECT(raw.contains("--solstice-app=" + encodedGame));
  EXPECT(countBytes(raw, "--solstice-host=h1") == 1);
  EXPECT(!QFileInfo::exists(shortcuts + QStringLiteral(".solstice-backup")));

  EXPECT(addGameToSteam(QStringLiteral("h1"), game, &message));
  raw = readFile(shortcuts);
  EXPECT(countBytes(raw, "--solstice-host=h1") == 1);
  EXPECT(QFileInfo::exists(shortcuts + QStringLiteral(".solstice-backup")));

  EXPECT(addGameToSteam(QStringLiteral("h1"), QStringLiteral("Celeste"), &message));
  EXPECT(addGameToSteam(QStringLiteral("h2"), game, &message));
  raw = readFile(shortcuts);
  EXPECT(countBytes(raw, "--solstice-host=h1") == 2);
  EXPECT(countBytes(raw, "--solstice-host=h2") == 1);

  EXPECT(removeHostSteamShortcuts(QStringLiteral("h1")));
  raw = readFile(shortcuts);
  EXPECT(countBytes(raw, "--solstice-host=h1") == 0);
  EXPECT(countBytes(raw, "--solstice-host=h2") == 1);
  EXPECT(raw.contains("Solstice: Half-Life"));
  EXPECT(!raw.contains("Celeste"));
  EXPECT(removeHostSteamShortcuts(QStringLiteral("missing")));
  EXPECT(countBytes(readFile(shortcuts), "--solstice-host=h2") == 1);

  // A damaged shortcuts file is reported rather than overwritten.
  REQUIRE(writeFile(shortcuts, QByteArrayLiteral("garbage that is not a shortcuts file")));
  message.clear();
  EXPECT(!addGameToSteam(QStringLiteral("h1"), QStringLiteral("Hades"), &message));
  EXPECT(message.contains(QStringLiteral("could not be read")));
  EXPECT(!removeHostSteamShortcuts(QStringLiteral("h1")));

  // No Steam install is reported clearly.
  env.set(QStringLiteral("SOLSTICE_STEAM_DIR"), dir.file(QStringLiteral("no-steam")).toUtf8());
  message.clear();
  EXPECT(!addGameToSteam(QStringLiteral("h1"), QStringLiteral("Hades"), &message));
  EXPECT(message.contains(QStringLiteral("Steam was not found")));
  EXPECT(removeHostSteamShortcuts(QStringLiteral("h1")));
}

// ---- theme -------------------------------------------------------------------------------------

void testThemeTokens(Check &check) {
  Theme::setLook(QStringLiteral("dusk"));
  EXPECT(Theme::isDusk());
  EXPECT(Theme::look() == QStringLiteral("dusk"));
  EXPECT(Theme::Ground.name() == QStringLiteral("#1f1d2e"));
  const QString resolved = Theme::resolveColors(QStringLiteral("a:@accent; b:@ground; c:@muted; d:@line;"));
  EXPECT(!resolved.contains(QLatin1Char('@')));
  EXPECT(resolved.contains(Theme::Accent.name()));
  EXPECT(resolved.contains(Theme::Ground.name()));
  Theme::setLook(QStringLiteral("cloud"));
  EXPECT(!Theme::isDusk());
  EXPECT(Theme::look() == QStringLiteral("cloud"));
  EXPECT(Theme::Ground.name() == QStringLiteral("#f4eff8"));
  EXPECT(Theme::pastelAt(0).fill.name() == QStringLiteral("#f7c19a"));
  EXPECT(Theme::pastelAt(8).fill.name() == QStringLiteral("#d4cee0"));
  EXPECT(Theme::pastelAt(-5).fill == Theme::pastelAt(0).fill);
  EXPECT(Theme::pastelAt(50).fill == Theme::pastelAt(8).fill);
  EXPECT(Theme::toneFor(QStringLiteral("Hades")) >= 0 && Theme::toneFor(QStringLiteral("Hades")) <= 8);
  EXPECT(Theme::toneFor(QStringLiteral("Hades")) == Theme::toneFor(QStringLiteral("Hades")));
  EXPECT(Theme::pastelFor(QStringLiteral("Hades")).fill == Theme::pastelAt(Theme::toneFor(QStringLiteral("Hades"))).fill);
}

} // namespace

int runExtendedTests() {
  struct TestCase {
    const char *name;
    void (*fn)(Check &);
  };
  const TestCase cases[] = {
    {"engine arguments", testEngineArguments},
    {"engine status events", testEngineStatusEvents},
    {"engine stats lines", testEngineLegacyStats},
    {"engine output handling", testEngineOutput},
    {"config json pieces", testConfigJsonPieces},
    {"config defaults and roundtrip", testConfigDefaultsAndRoundtrip},
    {"config normalisation", testConfigNormalisation},
    {"config hosts and selection", testConfigHostsAndSelection},
    {"config streaming choices", testConfigStreamingChoices},
    {"config backups", testConfigBackups},
    {"moonlight config encoding", testMoonConfigEncoding},
    {"moonlight config files", testMoonConfigFiles},
    {"moonlight settings migration", testMoonlightSettingsMigration},
    {"cover names", testCoverNames},
    {"cover saving", testCoverSave},
    {"host engine files", testHostEngineFiles},
    {"steam shortcuts", testSteamShortcuts},
    {"theme tokens", testThemeTokens},
  };
  int passed = 0;
  int failed = 0;
  for (const TestCase &entry : cases) {
    Check check(QString::fromLatin1(entry.name));
    entry.fn(check);
    if (check.ok) {
      passed += 1;
      qInfo().noquote() << QStringLiteral("test ok: %1").arg(check.test);
    } else {
      failed += 1;
      qCritical().noquote() << QStringLiteral("TEST FAILED: %1").arg(check.test);
      for (const QString &line : check.errors) qCritical().noquote() << QStringLiteral("    %1").arg(line);
    }
  }
  qInfo().noquote() << QStringLiteral("extended tests: %1 passed, %2 failed").arg(passed).arg(failed);
  return failed == 0 ? 0 : 1;
}
