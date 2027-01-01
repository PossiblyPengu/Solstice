#include "engine.h"

#include "gamestream.h"
#include "address.h"
#include "moonconfig.h"
#include "streamlog.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QHostInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QList>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcessEnvironment>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QXmlStreamReader>
#include <memory>

#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif

namespace {
constexpr int HOST_PORT = 47989;
constexpr int MAX_FRAME = 4096;

// Moonlight writes its settings file when it ends, over whatever is there by
// then, and Solstice writes the same file when it pairs a PC. Two Moonlight
// runs at once, or a pairing write beside one, can lose the other's change:
// one engine run at a time, and a pairing's write finishes first.
QRecursiveMutex gCliMutex;

QString firstLine(const QString &text) {
  for (const QString &line : text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts)) {
    const QString clean = line.trimmed();
    if (!clean.isEmpty()) return clean.left(160);
  }
  return QString();
}

double toDouble(const QRegularExpressionMatch &match, int group, bool *ok) {
  bool parsed = false;
  const double value = match.captured(group).toDouble(&parsed);
  if (ok) *ok = parsed;
  return value;
}

#ifdef Q_OS_WIN
QString findFileNamed(const QString &directory, const QString &name) {
  QDirIterator it(directory, QDir::Files, QDirIterator::Subdirectories);
  while (it.hasNext()) {
    const QString path = it.next();
    if (QFileInfo(path).fileName().compare(name, Qt::CaseInsensitive) == 0) return path;
  }
  return QString();
}

bool copyDirectory(const QString &from, const QString &to) {
  QDir source(from);
  if (!source.exists()) return false;
  QDir().mkpath(to);
  bool ok = true;
  for (const QFileInfo &entry : source.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries)) {
    const QString target = QDir(to).filePath(entry.fileName());
    if (entry.isDir()) ok = copyDirectory(entry.absoluteFilePath(), target) && ok;
    else ok = QFile::copy(entry.absoluteFilePath(), target) && ok;
  }
  return ok;
}
#endif

// The PC was just spoken to, so Linux knows its network card's address: the
// one Wake PC needs, and the hardest thing to type on a Deck.
QString hardwareAddressFor(const QString &address) {
#ifdef Q_OS_LINUX
  QFile file(QStringLiteral("/proc/net/arp"));
  if (!file.open(QIODevice::ReadOnly)) return QString();
  const QRegularExpression macPattern(QStringLiteral("^[0-9A-F]{2}(:[0-9A-F]{2}){5}$"));
  while (!file.atEnd()) {
    const QString line = QString::fromLatin1(file.readLine()).trimmed();
    const QStringList cells = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (cells.size() >= 4 && cells.at(0) == address) {
      const QString mac = cells.at(3).toUpper();
      if (macPattern.match(mac).hasMatch() && mac != QLatin1String("00:00:00:00:00:00")) return mac;
    }
  }
#else
  Q_UNUSED(address);
#endif
  return QString();
}

quint16 read16(const QByteArray &buffer, int at) {
  if (at + 2 > buffer.size()) return 0;
  return static_cast<quint16>((static_cast<quint16>(static_cast<unsigned char>(buffer.at(at))) << 8)
                              | static_cast<unsigned char>(buffer.at(at + 1)));
}

quint32 read32(const QByteArray &buffer, int at) {
  if (at + 4 > buffer.size()) return 0;
  return (static_cast<quint32>(static_cast<unsigned char>(buffer.at(at))) << 24)
       | (static_cast<quint32>(static_cast<unsigned char>(buffer.at(at + 1))) << 16)
       | (static_cast<quint32>(static_cast<unsigned char>(buffer.at(at + 2))) << 8)
       | static_cast<unsigned char>(buffer.at(at + 3));
}

QByteArray mdnsQuery() {
  QByteArray packet(12, '\0');
  packet[5] = 1;
  for (const QByteArray &label : {QByteArray("_nvstream"), QByteArray("_tcp"), QByteArray("local")}) {
    packet.append(static_cast<char>(label.size()));
    packet.append(label);
  }
  packet.append('\0');
  packet.append('\0');
  packet.append('\x0c');
  packet.append('\0');
  packet.append('\x01');
  return packet;
}

bool readDnsName(const QByteArray &buffer, int start, QString *name, int *next) {
  QStringList labels;
  int offset = start;
  int after = -1;
  int limit = start;
  for (int guard = 0; guard < 128; ++guard) {
    if (offset >= buffer.size()) return false;
    const int length = static_cast<unsigned char>(buffer.at(offset));
    if (length == 0) {
      if (name) *name = labels.join(QLatin1Char('.')).toLower();
      if (next) *next = after >= 0 ? after : offset + 1;
      return true;
    }
    if ((length & 0xc0) == 0xc0) {
      if (offset + 2 > buffer.size()) return false;
      const int target = read16(buffer, offset) & 0x3fff;
      if (target >= limit) return false;
      if (after < 0) after = offset + 2;
      limit = target;
      offset = target;
    } else {
      const int end = offset + 1 + length;
      if (length > 63 || end > buffer.size()) return false;
      labels.append(QString::fromUtf8(buffer.mid(offset + 1, length)));
      offset = end;
    }
  }
  return false;
}

bool parseMdnsAnswer(const QByteArray &buffer, QStringList *addresses, int *port) {
  if (buffer.size() < 12 || !(read16(buffer, 2) & 0x8000)) return false;
  const int questions = read16(buffer, 4);
  const int records = read16(buffer, 6) + read16(buffer, 8) + read16(buffer, 10);
  int offset = 12;
  for (int i = 0; i < questions; ++i) {
    int next = 0;
    if (!readDnsName(buffer, offset, nullptr, &next)) return false;
    offset = next + 4;
  }
  bool announced = false;
  for (int i = 0; i < records; ++i) {
    QString name;
    int next = 0;
    if (!readDnsName(buffer, offset, &name, &next)) return false;
    if (next + 10 > buffer.size()) return false;
    const int type = read16(buffer, next);
    const quint32 ttl = read32(buffer, next + 4);
    const int size = read16(buffer, next + 8);
    const int data = next + 10;
    if (data + size > buffer.size()) return false;
    if (type == 12 && name == QLatin1String("_nvstream._tcp.local") && ttl > 0) {
      announced = true;
    } else if (type == 33 && size >= 6 && ttl > 0 && name.endsWith(QLatin1String("._nvstream._tcp.local"))) {
      *port = read16(buffer, data + 4);
    } else if (type == 1 && size == 4 && ttl > 0) {
      addresses->append(QStringLiteral("%1.%2.%3.%4")
        .arg(static_cast<unsigned char>(buffer.at(data)))
        .arg(static_cast<unsigned char>(buffer.at(data + 1)))
        .arg(static_cast<unsigned char>(buffer.at(data + 2)))
        .arg(static_cast<unsigned char>(buffer.at(data + 3))));
    }
    offset = data + size;
  }
  return announced;
}

QString xmlField(const QString &xml, const QString &tag) {
  const auto match = QRegularExpression(QStringLiteral("<%1>([^<]*)</%1>").arg(tag)).match(xml);
  return match.hasMatch() ? match.captured(1).trimmed() : QString();
}

struct CliResult {
  bool started = false;
  bool timedOut = false;
  int code = -1;
  QByteArray out;
  QByteArray err;
};

CliResult runCli(const QString &program, const QStringList &args, int timeoutMs) {
  QMutexLocker locker(&gCliMutex);
  CliResult result;
  QProcess process;
  process.setProcessChannelMode(QProcess::SeparateChannels);
  process.start(program, args);
  if (!process.waitForStarted(5000)) return result;
  result.started = true;
  if (!process.waitForFinished(timeoutMs)) {
    process.kill();
    process.waitForFinished(2000);
    result.timedOut = true;
  }
  result.code = process.exitCode();
  result.out = process.readAllStandardOutput();
  result.err = process.readAllStandardError();
  return result;
}

QStringList appNamesFrom(const QByteArray &output) {
  QStringList apps;
  for (const QString &line : QString::fromUtf8(output).split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts)) {
    const QString name = line.trimmed();
    if (!name.isEmpty() && !apps.contains(name)) apps.push_back(name);
  }
  apps.sort(Qt::CaseInsensitive);
  return apps;
}

} // namespace

Engine::Engine(QObject *parent) : QObject(parent) {
  reconnectTimer_ = new QTimer(this);
  reconnectTimer_->setSingleShot(true);
  connect(reconnectTimer_, &QTimer::timeout, this, [this]() {
    if (stopping_) return;
    emit reconnecting(reconnectAttempts_);
    launchStream();
  });
  wakeTimer_ = new QTimer(this);
  connect(wakeTimer_, &QTimer::timeout, this, &Engine::checkWake);
  endingTimer_ = new QTimer(this);
  endingTimer_->setSingleShot(true);
  connect(endingTimer_, &QTimer::timeout, this, [this]() {
    if (!streamProc_) return;
    stopping_ = true;
    stopProcess(streamProc_, false);
  });
  network_ = new QNetworkAccessManager(this);
}

Engine::~Engine() {
  if (streamProc_ || (reconnectTimer_ && reconnectTimer_->isActive())) {
    QString reason = QStringLiteral("Solstice closed while the stream was running.");
    if (userStop_) reason = QStringLiteral("You ended the stream.");
    else if (quitting_) reason = QStringLiteral("You quit the game on the PC.");
    StreamLog::finish(reason);
  }
  {
    std::lock_guard<std::mutex> lock(workers_->mutex);
    workers_->alive = false;
  }
  stopping_ = true;
  if (streamProc_) {
    stopProcess(streamProc_, true);
  }
}

QStringList Engine::streamArgs(const StreamOptions &options) {
  QStringList args;
  if (options.performanceOverlay) args << QStringLiteral("--performance-overlay");
  args << QStringLiteral("stream") << QStringLiteral("--no-quit-after") << QStringLiteral("--game-optimization")
       << options.address << (options.launchName.trimmed().isEmpty() ? options.appName : options.launchName.trimmed());
  if (options.hasPreset) {
    args << QStringLiteral("--resolution") << options.preset.resolution
         << QStringLiteral("--fps") << QString::number(options.preset.fps)
         << QStringLiteral("--bitrate") << QString::number(options.preset.bitrate)
         << QStringLiteral("--video-codec") << options.preset.videoCodec
         << (options.preset.hdr ? QStringLiteral("--hdr") : QStringLiteral("--no-hdr"));
  }
  args << (options.input.swapButtons ? QStringLiteral("--swap-gamepad-buttons") : QStringLiteral("--no-swap-gamepad-buttons"));
  args << QStringLiteral("--capture-system-keys") << options.input.captureSystemKeys;
  args << (options.input.absoluteMouse ? QStringLiteral("--absolute-mouse") : QStringLiteral("--no-absolute-mouse"));
  if (options.statusEvents) args << QStringLiteral("--status-json") << QStringLiteral("--control-stdin");
  args << (options.yuv444 ? QStringLiteral("--yuv444") : QStringLiteral("--no-yuv444"));
  args << (options.framePacing ? QStringLiteral("--frame-pacing") : QStringLiteral("--no-frame-pacing"));
  args << QStringLiteral("--audio-config") << options.audioConfig;
  args << QStringLiteral("--video-decoder") << options.videoDecoder;
  // The bundled engine takes the renderer choice; older Moonlight builds do not know the flag.
  if (options.statusEvents) args << QStringLiteral("--renderer") << options.videoRenderer;
  args << (options.reverseScroll ? QStringLiteral("--reverse-scroll-direction") : QStringLiteral("--no-reverse-scroll-direction"));
  args << (options.keepAwake ? QStringLiteral("--keep-awake") : QStringLiteral("--no-keep-awake"));
  args << (options.multiController ? QStringLiteral("--multi-controller") : QStringLiteral("--no-multi-controller"));
  args << (options.muteOnFocusLoss ? QStringLiteral("--mute-on-focus-loss") : QStringLiteral("--no-mute-on-focus-loss"));
  args << (options.backgroundGamepad ? QStringLiteral("--background-gamepad") : QStringLiteral("--no-background-gamepad"));
  args << (options.touchscreenTrackpad ? QStringLiteral("--touchscreen-trackpad") : QStringLiteral("--no-touchscreen-trackpad"));
  if (options.packetSize >= 1024) args << QStringLiteral("--packet-size") << QString::number(options.packetSize);
  return args;
}

QStringList Engine::pairArgs(const QString &address, const QString &pin) {
  return {QStringLiteral("pair"), address, QStringLiteral("--pin"), pin};
}

QStringList Engine::quitArgs(const QString &address) {
  return {QStringLiteral("quit"), address};
}

QStringList Engine::listingArgs(const QString &address, bool csv) {
  QStringList args{QStringLiteral("list"), address};
  if (csv) args << QStringLiteral("--csv");
  return args;
}

QString Engine::engineDir() const {
#ifdef Q_OS_WIN
  QString base = qEnvironmentVariable("APPDATA");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/AppData/Roaming");
  return QDir(base).filePath(QStringLiteral("Solstice/engine"));
#else
  QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
  return QDir(base).filePath(QStringLiteral("Solstice/engine"));
#endif
}

QString Engine::downloadedPath() const {
#ifdef Q_OS_WIN
  return QDir(engineDir()).filePath(QStringLiteral("moonlight/Moonlight.exe"));
#else
  return QDir(engineDir()).filePath(QStringLiteral("moonlight"));
#endif
}

QString Engine::bundledPath() const {
#ifdef Q_OS_WIN
  const QString name = QStringLiteral("moonlight.exe");
#else
  const QString name = QStringLiteral("moonlight");
#endif
  const QDir appDir(QCoreApplication::applicationDirPath());
  QStringList candidates;
  // Moonlight's Windows build carries its own Qt DLLs, so it lives in a folder
  // of its own beside Solstice rather than mixing them with Solstice's.
  candidates << appDir.filePath(QStringLiteral("moonlight/") + name);
  candidates << appDir.filePath(name);
  candidates << appDir.filePath(QStringLiteral("../bin/") + name);
  candidates << appDir.filePath(QStringLiteral("../share/solstice/") + name);
  candidates << appDir.filePath(QStringLiteral("../Resources/bin/") + name);
  for (const QString &candidate : candidates) {
    if (QFileInfo::exists(candidate)) return QFileInfo(candidate).absoluteFilePath();
  }
  return QString();
}

QString Engine::engineConfigFile() const {
#ifndef Q_OS_WIN
  const Command command = resolve();
  if (command.program.isEmpty()) return QString();
  return MoonConfig::file(command.flatpak);
#else
  return QString();
#endif
}

QString Engine::artDir() const {
#ifdef Q_OS_WIN
  QString base = qEnvironmentVariable("APPDATA");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/AppData/Roaming");
#else
  QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
#endif
  return QDir(base).filePath(QStringLiteral("Solstice/art"));
}

void Engine::refresh() {
  resolved_ = false;
  haveCommand_ = false;
  versionLooked_ = false;
  version_.clear();
  emit engineChanged();
}

Engine::Command Engine::resolve() const {
  if (resolved_) return command_;
  resolved_ = true;
  haveCommand_ = false;
  auto binary = [this](const QString &path) -> Command {
    haveCommand_ = true;
    return Command{path, {}, false};
  };
  const QString overridePath = qEnvironmentVariable("SOLSTICE_ENGINE_BIN");
  if (!overridePath.isEmpty() && QFileInfo::exists(overridePath)) {
    command_ = binary(QFileInfo(overridePath).absoluteFilePath());
    return command_;
  }
  const QString bundled = bundledPath();
  if (!bundled.isEmpty()) {
    command_ = binary(bundled);
    return command_;
  }
  const QString downloaded = downloadedPath();
  if (QFileInfo::exists(downloaded)) {
    command_ = binary(downloaded);
    return command_;
  }
  const QString onPath = QStandardPaths::findExecutable(QStringLiteral("moonlight"));
  if (!onPath.isEmpty()) {
    command_ = binary(onPath);
    return command_;
  }
#ifndef Q_OS_WIN
  const QString flatpak = QStandardPaths::findExecutable(QStringLiteral("flatpak"));
  if (!flatpak.isEmpty()) {
    QProcess info;
    info.start(flatpak, {QStringLiteral("info"), QStringLiteral("com.moonlight_stream.Moonlight")});
    if (info.waitForFinished(5000) && info.exitCode() == 0) {
      haveCommand_ = true;
      command_ = Command{flatpak, {QStringLiteral("run"), QStringLiteral("com.moonlight_stream.Moonlight")}, true};
      return command_;
    }
  }
#endif
  command_ = Command{};
  return command_;
}

Engine::Command Engine::commandFor(const QStringList &args, const QHash<QString, QString> &env) const {
  Command base = resolve();
  if (base.program.isEmpty()) return {};
  if (!base.flatpak) {
    base.args = args;
    return base;
  }
  QStringList flatpakArgs{QStringLiteral("run")};
  for (auto it = env.begin(); it != env.end(); ++it) {
    flatpakArgs << QStringLiteral("--env=%1=%2").arg(it.key(), it.value());
  }
  flatpakArgs << QStringLiteral("com.moonlight_stream.Moonlight") << args;
  base.args = flatpakArgs;
  return base;
}

bool Engine::available() const {
  return !resolve().program.isEmpty();
}

bool Engine::supportsStatusEvents() const {
  const Command command = resolve();
  if (command.program.isEmpty() || command.flatpak) return false;
  const QString bundled = bundledPath();
  return !bundled.isEmpty() && command.program == bundled;
}

QString Engine::label() const {
  const Command command = resolve();
  if (command.program.isEmpty()) return QStringLiteral("Not installed");
  if (command.flatpak) return QStringLiteral("Moonlight Flatpak");
  const QString bundled = bundledPath();
  if (!bundled.isEmpty() && command.program == bundled) return QStringLiteral("Bundled Moonlight");
  if (command.program == downloadedPath()) return QStringLiteral("Downloaded Moonlight");
  if (command.program == qEnvironmentVariable("SOLSTICE_ENGINE_BIN")) return QStringLiteral("Engine override");
  return QStringLiteral("Moonlight on PATH");
}

QString Engine::path() const {
  const Command command = resolve();
  if (command.program.isEmpty()) return QString();
  if (command.flatpak) return command.program + QStringLiteral(" ") + command.args.join(QLatin1Char(' '));
  return command.program;
}

QString Engine::version() {
  if (versionLooked_) return version_;
  versionLooked_ = true;
  const Command command = commandFor({QStringLiteral("--version")});
  if (command.program.isEmpty()) return QString();
  QProcess process;
  process.setProcessChannelMode(QProcess::MergedChannels);
  process.start(command.program, command.args);
  if (!process.waitForFinished(5000)) {
    process.kill();
    process.waitForFinished(1000);
    return QString();
  }
  if (process.exitCode() != 0) return QString();
  version_ = firstLine(QString::fromUtf8(process.readAllStandardOutput()));
  return version_;
}

void Engine::listApps(const QString &address) {
  if (listProc_) {
    listProc_->kill();
    listProc_->deleteLater();
    listProc_ = nullptr;
  }
  const Command command = resolve();
  if (command.program.isEmpty()) {
    emit appsListed(address, false, {}, QStringLiteral("The streaming engine is not installed."));
    return;
  }
  const Command listing = commandFor(listingArgs(address));
  const QString configFile = engineConfigFile();
  // Moonlight writes its settings file as it ends: not while a stream's own run has it.
  const bool inStream = streamProc_ || (reconnectTimer_ && reconnectTimer_->isActive());
  QThread *worker = QThread::create([this, workers = workers_, address, listing, configFile, inStream]() {
    QStringList apps;
    QString error;
#ifndef Q_OS_WIN
    QByteArray certificate;
    QByteArray key;
    if (!configFile.isEmpty() && MoonConfig::identity(configFile, &certificate, &key)) {
      const Gamestream::ServerInfo info = Gamestream::identify(address, 5000, HOST_PORT);
      const QByteArray serverCertificate = info.valid
        ? MoonConfig::computerCertificate(configFile, address, info.uid) : QByteArray();
      if (!serverCertificate.isEmpty()) {
        Gamestream::Known known;
        known.address = address;
        known.securePort = info.securePort;
        known.uid = info.uid;
        known.certificate = certificate;
        known.key = key;
        known.serverCertificate = serverCertificate;
        known.valid = true;
        QString detail;
        for (const Gamestream::Game &game : Gamestream::games(known, &detail)) {
          if (!apps.contains(game.name)) apps.push_back(game.name);
        }
        apps.sort(Qt::CaseInsensitive);
      }
    }
#endif
    if (apps.isEmpty() && inStream) {
      error = QStringLiteral("The list cannot be refreshed while a stream is running.");
    } else if (apps.isEmpty()) {
      // Moonlight 6.1 can print its list before it has got it; an empty one is
      // asked for once more.
      CliResult listed;
      for (int round = 0; round < 2; ++round) {
        listed = runCli(listing.program, listing.args, 25000);
        if (!listed.started || listed.code != 0 || !listed.out.trimmed().isEmpty()) break;
      }
      if (!listed.started) {
        error = QStringLiteral("The streaming engine could not be started.");
      } else if (listed.code != 0) {
        const QString detail = QString::fromUtf8(listed.err).trimmed().left(300);
        error = detail.isEmpty()
          ? QStringLiteral("Could not get the app list. Make sure the PC is paired and its host engine is running.")
          : QStringLiteral("Could not get the app list: ") + detail;
      } else {
        apps = appNamesFrom(listed.out);
        if (apps.isEmpty()) error = QStringLiteral("The PC offered no apps.");
      }
    }
    const bool ok = error.isEmpty() && !apps.isEmpty();
    const QString failure = ok ? QString() : (error.isEmpty() ? QStringLiteral("The PC offered no apps.") : error);
    std::lock_guard<std::mutex> lock(workers->mutex);
    if (!workers->alive) return;
    QMetaObject::invokeMethod(this, [this, address, ok, apps, failure]() {
      emit appsListed(address, ok, apps, failure);
    }, Qt::QueuedConnection);
  });
  connect(worker, &QThread::finished, worker, &QObject::deleteLater);
  worker->start();
}

void Engine::listArt(const QString &address, const QString &hostId) {
  const Command command = resolve();
  if (command.program.isEmpty()) {
    emit artListed(address, hostId, {}, {});
    return;
  }
  const Command listing = commandFor(listingArgs(address, true));
  const QString configFile = engineConfigFile();
  const QString folder = artDir();
  const bool inStream = streamProc_ || (reconnectTimer_ && reconnectTimer_->isActive());
  QThread *worker = QThread::create([this, workers = workers_, address, hostId, listing, configFile, folder, inStream]() {
    QHash<QString, QString> art;
    QHash<QString, int> ids;
    bool fetched = false;
#ifndef Q_OS_WIN
    QByteArray certificate;
    QByteArray key;
    if (!configFile.isEmpty() && MoonConfig::identity(configFile, &certificate, &key)) {
      const Gamestream::ServerInfo info = Gamestream::identify(address, 5000, HOST_PORT);
      const QByteArray serverCertificate = info.valid
        ? MoonConfig::computerCertificate(configFile, address, info.uid) : QByteArray();
      if (!serverCertificate.isEmpty()) {
        Gamestream::Known known;
        known.address = address;
        known.securePort = info.securePort;
        known.uid = info.uid;
        known.certificate = certificate;
        known.key = key;
        known.serverCertificate = serverCertificate;
        known.valid = true;
        QString detail;
        const QList<Gamestream::Game> listed = Gamestream::games(known, &detail);
        if (!listed.isEmpty()) {
          fetched = true;
          // One folder per PC: clearing out pictures a PC no longer offers
          // must not take another PC's pictures with it.
          QString safeHost = hostId;
          safeHost.replace(QRegularExpression(QStringLiteral("[^\\w.-]+")), QStringLiteral("-"));
          if (safeHost.isEmpty()) safeHost = QStringLiteral("host");
          const QString hostFolder = QDir(folder).filePath(safeHost);
          QDir().mkpath(hostFolder);
          QSet<QString> current;
          for (const Gamestream::Game &game : listed) current.insert(QStringLiteral("%1.png").arg(game.id));
          for (const QString &entry : QDir(hostFolder).entryList(QDir::Files)) {
            if (!current.contains(entry)) QFile::remove(QDir(hostFolder).filePath(entry));
          }
          const QRegularExpression placeholder(QStringLiteral("^(130x180|628x888|200x266)$"));
          for (const Gamestream::Game &game : listed) {
            ids.insert(game.name, game.id);
            const QString file = QDir(hostFolder).filePath(QStringLiteral("%1.png").arg(game.id));
            if (!QFileInfo::exists(file)) {
              const QByteArray picture = Gamestream::picture(known, game.id, &detail);
              if (!picture.isEmpty()) {
                QFile part(file + QStringLiteral(".part"));
                if (part.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                  part.write(picture);
                  part.close();
                  QFile::remove(file);
                  QFile::rename(file + QStringLiteral(".part"), file);
                }
              }
            }
            if (QFileInfo::exists(file)) {
              const QImage image(file);
              if (!image.isNull()
                  && !placeholder.match(QStringLiteral("%1x%2").arg(image.width()).arg(image.height())).hasMatch()) {
                art.insert(game.name, file);
              }
            }
          }
        }
      }
    }
#endif
    if (!fetched) {
      const CliResult listed = runCli(listing.program, listing.args, 180000);
      if (listed.started && !listed.timedOut && listed.code == 0) {
        const QRegularExpression linePattern(QStringLiteral("^\"(.*)\",(\\d+),\\w+,\\w+,\\w+,\\w+,\"(.*)\"$"));
        const QRegularExpression placeholder(QStringLiteral("^(130x180|628x888|200x266)$"));
        for (const QString &line : QString::fromUtf8(listed.out).split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts)) {
          const auto match = linePattern.match(line);
          if (!match.hasMatch()) continue;
          QString name = match.captured(1);
          name.replace(QStringLiteral("\"\""), QStringLiteral("\""));
          const int id = match.captured(2).toInt();
          ids.insert(name, id);
          QString url = match.captured(3);
          url.replace(QStringLiteral("\"\""), QStringLiteral("\""));
          if (!url.startsWith(QStringLiteral("file:///"))) continue;
          QString path = url.mid(7);
#ifdef Q_OS_WIN
          // file:///C:/... keeps the drive letter in front here; a slash
          // added before it would point at the wrong place.
          if (path.startsWith(QLatin1Char('/'))) path.remove(0, 1);
#else
          if (!path.startsWith(QLatin1Char('/'))) path.prepend(QLatin1Char('/'));
#endif
          const QString decoded = QUrl::fromPercentEncoding(path.toUtf8());
          for (const QString &candidate : {path, decoded}) {
            QFileInfo info(candidate);
            if (!info.exists()) continue;
            QImage image(candidate);
            if (image.isNull()) continue;
            const QString size = QStringLiteral("%1x%2").arg(image.width()).arg(image.height());
            if (placeholder.match(size).hasMatch()) break;
            art.insert(name, info.absoluteFilePath());
            break;
          }
        }
      }
    }
    std::lock_guard<std::mutex> lock(workers->mutex);
    if (!workers->alive) return;
    QMetaObject::invokeMethod(this, [this, address, hostId, art, ids]() {
      emit artListed(address, hostId, art, ids);
    }, Qt::QueuedConnection);
  });
  connect(worker, &QThread::finished, worker, &QObject::deleteLater);
  worker->start();
}

void Engine::pair(const QString &address) {
  if (QProcess *process = pairProc_) {
    pairProc_ = nullptr;
    process->kill();
    process->deleteLater();
  }
#ifndef Q_OS_WIN
  if (pairCancel_) pairCancel_->store(true);
  pairCancel_.reset();
#endif
  if (streamProc_ || (reconnectTimer_ && reconnectTimer_->isActive())) {
    emit pairingFinished(false, QStringLiteral("End the stream before pairing."));
    return;
  }
  const int generation = ++pairGeneration_;
  const QString pin = QString::number(QRandomGenerator::global()->bounded(1000, 10000));
  const Command command = resolve();
  if (command.program.isEmpty()) {
    emit pairingFinished(false, QStringLiteral("The streaming engine is not installed."));
    return;
  }
  const QString configFile = engineConfigFile();
  emit pairingStarted(address, pin);
#ifndef Q_OS_WIN
  if (!configFile.isEmpty() && !ownWindow_) {
    auto cancel = std::make_shared<std::atomic_bool>(false);
    pairCancel_ = cancel;
    const Command listCommand = commandFor(listingArgs(address));
    QThread *worker = QThread::create([this, workers = workers_, generation, address, pin, configFile, listCommand, cancel]() {
      // Held from reading the engine's settings to the write that the engine
      // has to agree with, so no other engine run ends in between.
      QMutexLocker locker(&gCliMutex);
      bool ok = false;
      bool needsWindow = false;
      QString message;
      QString reason;
      QByteArray certificate;
      QByteArray key;
      if (!MoonConfig::identity(configFile, &certificate, &key)) {
        // An engine that never ran has no certificate yet. It makes one
        // whatever it is asked, and a list is what it can be asked without a
        // window.
        runCli(listCommand.program, listCommand.args, 25000);
        MoonConfig::identity(configFile, &certificate, &key);
      }
      if (certificate.isEmpty() || key.isEmpty()) {
        reason = QStringLiteral("cli");
      } else {
        const Gamestream::ServerInfo info = Gamestream::identify(address, 5000, HOST_PORT);
        if (!info.valid) {
          reason = QStringLiteral("unreachable");
          message = QStringLiteral("The PC does not answer. Make sure Solstice is running on it.");
        } else {
          const QByteArray serverCertificate = MoonConfig::computerCertificate(configFile, address, info.uid);
          bool known = false;
          if (!serverCertificate.isEmpty()) {
            Gamestream::Known existing;
            existing.address = address;
            existing.securePort = info.securePort;
            existing.uid = info.uid;
            existing.certificate = certificate;
            existing.key = key;
            existing.serverCertificate = serverCertificate;
            existing.valid = true;
            known = Gamestream::knows(existing, nullptr);
          }
          if (known) {
            ok = true;
            message = QStringLiteral("The PC knows this Deck already.");
          } else {
            const Gamestream::PairResult paired = Gamestream::pair(address, pin, certificate, key,
                                                                   Gamestream::machineName(),
                                                                   [cancel]() { return cancel->load(); });
            if (paired.ok) {
              MoonConfig::saveComputer(configFile, address, paired.port, paired.uid, paired.name, paired.certificate);
              // The engine is asked at the end whether it agrees.
              const CliResult agrees = runCli(listCommand.program, listCommand.args, 25000);
              if (agrees.started && !agrees.timedOut && agrees.code == 0) {
                ok = true;
                message = QStringLiteral("The PC is paired.");
              } else {
                needsWindow = true;
                message = QStringLiteral("The PC took the PIN, but the streaming engine does not know the PC yet. Try again: this time the engine asks for itself, in a window of its own.");
              }
            } else {
              reason = paired.reason;
              message = paired.message;
            }
          }
        }
      }
      std::lock_guard<std::mutex> lock(workers->mutex);
      if (!workers->alive) return;
      QMetaObject::invokeMethod(this, [this, generation, ok, needsWindow, message, reason, address, pin]() {
        if (generation != pairGeneration_) return;
        pairCancel_.reset();
        if (reason == QLatin1String("cli")) {
          runPairInEngineWindow(address, pin);
          return;
        }
        if (needsWindow) ownWindow_ = true;
        if (ok) emit pairingFinished(true, message);
        else emit pairingFinished(false, reason == QLatin1String("cancelled") ? QStringLiteral("Pairing cancelled.") : message);
      }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    return;
  }
#endif
  runPairInEngineWindow(address, pin);
}

// The engine's own pairing, where it cannot be done for it: on Windows, and
// with an engine whose settings are not where they should be.
void Engine::runPairInEngineWindow(const QString &address, const QString &pin) {
  if (QProcess *process = pairProc_) {
    pairProc_ = nullptr;
    process->kill();
    process->deleteLater();
  }
  const Command command = commandFor(pairArgs(address, pin));
  if (command.program.isEmpty()) {
    emit pairingFinished(false, QStringLiteral("The streaming engine is not installed."));
    return;
  }
  QProcess *process = new QProcess(this);
  pairProc_ = process;
  process->setProcessChannelMode(QProcess::MergedChannels);
  connect(process, &QProcess::finished, this, [this, process, address](int code, QProcess::ExitStatus status) {
    const QString output = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
    process->deleteLater();
    if (pairProc_ != process) return;
    pairProc_ = nullptr;
    if (status == QProcess::NormalExit && code == 0) {
      emit pairingFinished(true, QStringLiteral("The PC accepted %1. Refresh the games to see its list.").arg(address));
    } else if (output.contains(QStringLiteral("already paired"), Qt::CaseInsensitive)) {
      emit pairingFinished(true, QStringLiteral("The PC knows this Deck already."));
    } else {
      emit pairingFinished(false, QStringLiteral("The PC did not accept the PIN. Check that the PIN shown here was approved on the PC."));
    }
  });
  connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    if (pairProc_ != process) return;
    pairProc_ = nullptr;
    process->deleteLater();
    emit pairingFinished(false, QStringLiteral("The streaming engine could not be started."));
  });
  QTimer::singleShot(180000, this, [this, process]() { if (pairProc_ == process) process->kill(); });
  process->start(command.program, command.args);
}

void Engine::cancelPairing() {
#ifndef Q_OS_WIN
  const bool workerPairing = pairCancel_ != nullptr;
  if (pairCancel_) pairCancel_->store(true);
#endif
  if (QProcess *process = pairProc_) {
    pairProc_ = nullptr;
    process->kill();
    process->deleteLater();
    emit pairingFinished(false, QStringLiteral("Pairing cancelled."));
    return;
  }
#ifndef Q_OS_WIN
  if (workerPairing) {
    pairCancel_.reset();
    ++pairGeneration_;
    emit pairingFinished(false, QStringLiteral("Pairing cancelled."));
  }
#endif
}

void Engine::startStream(const StreamOptions &options) {
  if (streamProc_ || reconnectTimer_->isActive()) {
    emit streamEnded(true, QStringLiteral("A stream is already running."));
    return;
  }
  StreamLog::begin();
  if (commandFor({}).program.isEmpty()) {
    const QString reason = QStringLiteral("The streaming engine is not installed.");
    StreamLog::finish(reason);
    emit streamEnded(true, reason);
    return;
  }
  lastOptions_ = options;
  activeOptions_ = options;
  stopping_ = false;
  quitting_ = false;
  userStop_ = false;
  onScreen_ = false;
  lastStreamError_.clear();
  qmlError_.clear();
  outputBuffer_.clear();
  sdlStep_.clear();
  sdlFailure_.clear();
  cleanupSeen_ = false;
  cleanupError_.clear();
  reconnectAttempts_ = 0;
  startedAt_ = QDateTime::currentMSecsSinceEpoch();
  resetStats();
  emit sessionChanged();
  launchStream();
}

void Engine::launchStream() {
  if (stopping_) return;
  // Moonlight's own dialogs are drawn with its Qt Quick Controls Material
  // theme. Solstice gives it the night-sky background with a light ink on top
  // and the sun gold for accents, so the words of an error it shows can be read.
  const QHash<QString, QString> material = {
    {QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_BACKGROUND"), QStringLiteral("#0e1220")},
    {QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_PRIMARY"), QStringLiteral("#ffb938")},
    {QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_FOREGROUND"), QStringLiteral("#f3f6fc")},
    {QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_ACCENT"), QStringLiteral("#ffb938")},
  };
  const Command command = commandFor(streamArgs(activeOptions_), material);
  if (command.program.isEmpty()) {
    const QString reason = QStringLiteral("The streaming engine is not installed.");
    StreamLog::finish(reason);
    emit streamEnded(true, reason);
    return;
  }
  outputBuffer_.clear();
  sdlStep_.clear();
  sdlFailure_.clear();
  cleanupSeen_ = false;
  cleanupError_.clear();
  // Each attempt starts clean: an old error would otherwise make the next
  // stream look failed, and a stream that already reached the screen would
  // skip looking for errors on the new try.
  lastStreamError_.clear();
  qmlError_.clear();
  onScreen_ = false;
  streamProc_ = new QProcess(this);
  streamProc_->setProcessChannelMode(QProcess::SeparateChannels);
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  for (auto it = material.begin(); it != material.end(); ++it) environment.insert(it.key(), it.value());
  streamProc_->setProcessEnvironment(environment);
#ifdef Q_OS_UNIX
  streamProc_->setChildProcessModifier([]() { ::setpgid(0, 0); });
#endif
  connect(streamProc_, &QProcess::readyReadStandardError, this, [this]() {
    if (streamProc_) feedStats(streamProc_->readAllStandardError());
  });
  connect(streamProc_, &QProcess::readyReadStandardOutput, this, [this]() {
    if (streamProc_) feedStats(streamProc_->readAllStandardOutput());
  });
  connect(streamProc_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
      QProcess *process = streamProc_;
      streamProc_ = nullptr;
      if (process) process->deleteLater();
      const QString reason = QStringLiteral("The streaming engine could not be started.");
      StreamLog::finish(reason);
      emit streamEnded(true, reason);
    }
  });
  connect(streamProc_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
    QProcess *process = streamProc_;
    if (!process) return;
    streamProc_ = nullptr;
    endingTimer_->stop();
    const QByteArray remainingOut = process->readAllStandardOutput();
    if (!remainingOut.isEmpty()) feedStats(remainingOut);
    const QByteArray remainingErr = process->readAllStandardError();
    if (!remainingErr.isEmpty()) feedStats(remainingErr);
    process->deleteLater();
    emit sessionChanged();
    if (switching_) {
      switching_ = false;
      activeOptions_ = switchOptions_;
      stopping_ = false;
      quitting_ = false;
      userStop_ = false;
      onScreen_ = false;
      lastStreamError_.clear();
      reconnectAttempts_ = 0;
      emit sessionChanged();
      launchStream();
      return;
    }
    // A start that failed before the stream ever reached the screen, with the
    // engine's own interface saying why: tell the user instead of retrying the
    // same thing twice without a word.
    bool launchFailure = false;
    if (!onScreen_ && lastStreamError_.isEmpty() && !qmlError_.isEmpty()
        && !stats_.hasFps && !stats_.hasMbps) {
      lastStreamError_ = qmlError_;
      launchFailure = true;
    }
    const bool crashed = status != QProcess::NormalExit || code != 0;
    const bool hadError = !lastStreamError_.isEmpty();
    const bool quitting = quitting_;
    const bool stoppedByUser = stopping_;
    const bool requestedByUser = userStop_;
    stopping_ = false;
    quitting_ = false;
    userStop_ = false;
    if (stoppedByUser && !hadError) {
      StreamLog::finish(requestedByUser ? QStringLiteral("You ended the stream.")
                                        : QStringLiteral("The stream ended on the PC."));
      emit streamEnded(false, QString());
      return;
    }
    if (quitting) {
      StreamLog::finish(QStringLiteral("You quit the game on the PC."));
      emit streamEnded(false, QString());
      return;
    }
    const bool failed = hadError || crashed;
    if (failed && reconnectAttempts_ < 2 && !launchFailure) {
      reconnectAttempts_ += 1;
      reconnectTimer_->start(1200);
      return;
    }
    QString reason;
    if (hadError) reason = lastStreamError_;
    else if (crashed) reason = QStringLiteral("The streaming engine exited with code %1.").arg(code);
    else reason = QStringLiteral("The stream ended on the PC.");
    StreamLog::finish(reason);
    emit streamEnded(failed, failed ? reason : QString());
  });
  QPointer<QProcess> launched(streamProc_);
  streamProc_->start(command.program, command.args);
  // Engines that report status say themselves when a frame is on the screen;
  // the rest get the benefit of the doubt after a while.
  QTimer::singleShot(12000, this, [this, launched]() {
    if (launched && streamProc_ == launched.data() && !onScreen_ && !activeOptions_.statusEvents) {
      onScreen_ = true;
      emit sessionChanged();
    }
  });
}

void Engine::failStream(const QString &message) {
  lastStreamError_ = message;
}

void Engine::feedStats(const QByteArray &chunk) {
  StreamLog::append(chunk);
  outputBuffer_ += QString::fromUtf8(chunk);
  int newline = -1;
  while ((newline = outputBuffer_.indexOf(QLatin1Char('\n'))) >= 0) {
    const QString line = outputBuffer_.left(newline).trimmed();
    outputBuffer_ = outputBuffer_.mid(newline + 1);
    if (line.isEmpty()) continue;
    static const QString eventPrefix = QStringLiteral("SOLSTICE_EVENT ");
    if (line.startsWith(eventPrefix)) {
      handleStatusEvent(line.mid(eventPrefix.size()));
      continue;
    }
    if (line.startsWith(QStringLiteral("Video stream:")) || line.startsWith(QStringLiteral("Bitrate:"))
        || line.startsWith(QStringLiteral("Average network latency:")) || line.startsWith(QStringLiteral("Host processing latency"))
        || line.startsWith(QStringLiteral("Frames dropped by your network connection:"))
        || line.startsWith(QStringLiteral("Rendering frame rate:"))) {
      parseStatsLine(line);
      continue;
    }
    // A dialog's text is the only thing of this kind the engine itself logs.
    // What its toolkit has to say starts with the name of a part of it.
    const QRegularExpression dialogRe(QStringLiteral(" - Qt Critical: (.+)$"));
    const auto dialog = dialogRe.match(line);
    if (dialog.hasMatch()) {
      const QString text = dialog.captured(1).trimmed();
      static const QRegularExpression toolkit(QStringLiteral("^(Q[A-Z]\\w+|qrc:|file:)"));
      if (!toolkit.match(text).hasMatch()) {
        if (!onScreen_) {
          lastStreamError_ = text.left(400);
          cleanupError_ = lastStreamError_;
          emit sessionChanged();
          if (streamProc_ && !endingTimer_->isActive()) endingTimer_->start(600);
        }
        continue;
      }
    }
    // Moonlight's interface writes a failed start (the PC not paired, not
    // answering, the game not in its list) as an error line and then waits on
    // its own dialog, so that line is all Solstice gets to hear of it.
    if (!onScreen_ && line.startsWith(QStringLiteral("qml: "))) {
      qmlError_ = line.mid(5).trimmed().left(400);
      continue;
    }
    const QRegularExpression sdlRe(QStringLiteral(" - SDL \\w+ \\(\\d+\\): (.*)$"));
    const auto sdl = sdlRe.match(line);
    const QString text = sdl.hasMatch() ? sdl.captured(1) : QString();
    if (!text.isEmpty()) {
      if (QRegularExpression(QStringLiteral("^(Starting|Initializing|Resolving) .*\\.\\.\\.$")).match(text).hasMatch()) {
        sdlStep_ = text.left(text.size() - 3);
        continue;
      }
      if (!onScreen_ && QRegularExpression(QStringLiteral("failed: -?\\d+$")).match(text).hasMatch()) {
        sdlFailure_ = sdlStep_.isEmpty()
          ? QStringLiteral("The PC did not start the stream (%1).").arg(text)
          : QStringLiteral("The PC did not start the stream (%1: %2).").arg(sdlStep_, text);
        lastStreamError_ = sdlFailure_;
        continue;
      }
      if (!onScreen_ && (text.startsWith(QStringLiteral("Received first video packet"))
                         || text.startsWith(QStringLiteral("Starting input stream")))) {
        onScreen_ = true;
        emit sessionChanged();
        continue;
      }
      if (text.startsWith(QStringLiteral("Cleaning up platform"))) {
        cleanupSeen_ = true;
        if (!onScreen_ && lastStreamError_.isEmpty() && !sdlFailure_.isEmpty()) lastStreamError_ = sdlFailure_;
        if (streamProc_) endingTimer_->start(lastStreamError_.isEmpty() ? 2000 : 600);
        continue;
      }
    }
  }
  if (outputBuffer_.size() > MAX_FRAME) outputBuffer_ = outputBuffer_.right(MAX_FRAME);
}

void Engine::handleStatusEvent(const QString &json) {
  const QJsonObject event = QJsonDocument::fromJson(json.toUtf8()).object();
  const QString name = event.value(QStringLiteral("event")).toString();
  if (name == QLatin1String("stats")) {
    if (event.contains(QStringLiteral("fps"))) {
      stats_.fps = event.value(QStringLiteral("fps")).toDouble();
      stats_.hasFps = stats_.fps > 0;
    }
    if (event.contains(QStringLiteral("mbps"))) {
      stats_.mbps = event.value(QStringLiteral("mbps")).toDouble();
      stats_.hasMbps = true;
    }
    if (event.contains(QStringLiteral("rtt_ms"))) {
      const double rtt = event.value(QStringLiteral("rtt_ms")).toDouble();
      if (rtt > 0) {
        stats_.ms = rtt;
        stats_.hasMs = true;
      }
    }
    if (!stats_.hasMs && event.contains(QStringLiteral("host_latency_ms"))) {
      const double host = event.value(QStringLiteral("host_latency_ms")).toDouble();
      if (host > 0) {
        stats_.ms = host;
        stats_.hasMs = true;
      }
    }
    if (event.contains(QStringLiteral("loss_percent"))) {
      stats_.loss = event.value(QStringLiteral("loss_percent")).toDouble();
      stats_.hasLoss = true;
    }
    const QString codec = event.value(QStringLiteral("codec")).toString();
    if (!codec.isEmpty()) stats_.codec = codec;
    stats_.reportedAt = QDateTime::currentMSecsSinceEpoch();
    const double received = event.value(QStringLiteral("received_fps")).toDouble();
    if (!onScreen_ && (received > 0 || stats_.fps > 0)) {
      onScreen_ = true;
      emit sessionChanged();
    }
    emit statsChanged(stats_);
    return;
  }
  if (name == QLatin1String("stage_failed")) {
    if (!stopping_ && lastStreamError_.isEmpty()) {
      lastStreamError_ = QStringLiteral("Starting the stream failed at %1 (error %2).")
        .arg(event.value(QStringLiteral("stage")).toString()).arg(event.value(QStringLiteral("code")).toInt());
      emit sessionChanged();
    }
    // The engine's own error dialog would otherwise wait for someone to close it.
    if (streamProc_ && !endingTimer_->isActive()) endingTimer_->start(600);
    return;
  }
  if (name == QLatin1String("error")) {
    const QString message = event.value(QStringLiteral("message")).toString().trimmed();
    if (!stopping_ && !message.isEmpty()) {
      lastStreamError_ = message.left(400);
      cleanupError_ = lastStreamError_;
      emit sessionChanged();
    }
    if (streamProc_ && !endingTimer_->isActive()) endingTimer_->start(600);
    return;
  }
  if (name == QLatin1String("ended")) {
    const QString message = event.value(QStringLiteral("message")).toString().trimmed();
    const bool fatal = event.value(QStringLiteral("fatal")).toBool();
    if (!stopping_ && fatal && !message.isEmpty()) {
      lastStreamError_ = message.left(400);
      cleanupError_ = lastStreamError_;
      emit sessionChanged();
    }
    return;
  }
  if (name == QLatin1String("paste")) {
    emit pasteFinished(event.value(QStringLiteral("result")).toString(),
                       event.value(QStringLiteral("truncated")).toBool(),
                       event.value(QStringLiteral("limit")).toInt());
    return;
  }
}

void Engine::parseStatsLine(const QString &line) {
  bool ok = false;
  const QRegularExpression video(QStringLiteral("Video stream:\\s*\\d+x\\d+\\s+([\\d.]+)\\s+FPS(?:\\s*\\(Codec:\\s*([^)]+)\\))?"));
  auto match = video.match(line);
  if (match.hasMatch()) {
    stats_.fps = toDouble(match, 1, &ok);
    if (ok) stats_.hasFps = true;
    if (!match.captured(2).trimmed().isEmpty()) stats_.codec = match.captured(2).trimmed();
  }
  const QRegularExpression rendering(QStringLiteral("Rendering frame rate:\\s*([\\d.]+)\\s*FPS"));
  match = rendering.match(line);
  if (match.hasMatch() && !stats_.hasFps) {
    stats_.fps = toDouble(match, 1, &ok);
    if (ok) stats_.hasFps = true;
  }
  const QRegularExpression bitrate(QStringLiteral("Bitrate:\\s*([\\d.]+)\\s*Mbps"));
  match = bitrate.match(line);
  if (match.hasMatch()) {
    stats_.mbps = toDouble(match, 1, &ok);
    if (ok) stats_.hasMbps = true;
  }
  const QRegularExpression latency(QStringLiteral("Average network latency:\\s*([\\d.]+)\\s*ms"));
  match = latency.match(line);
  if (match.hasMatch()) {
    stats_.ms = toDouble(match, 1, &ok);
    if (ok) stats_.hasMs = true;
  } else {
    const QRegularExpression host(QStringLiteral("Host processing latency min/max/average:\\s*([\\d.]+)/([\\d.]+)/([\\d.]+)\\s*ms"));
    match = host.match(line);
    if (match.hasMatch()) {
      stats_.ms = toDouble(match, 3, &ok);
      if (ok) stats_.hasMs = true;
    }
  }
  const QRegularExpression loss(QStringLiteral("Frames dropped by your network connection:\\s*([\\d.]+)\\s*%"));
  match = loss.match(line);
  if (match.hasMatch()) {
    stats_.loss = toDouble(match, 1, &ok);
    if (ok) stats_.hasLoss = true;
  }
  stats_.reportedAt = QDateTime::currentMSecsSinceEpoch();
  emit statsChanged(stats_);
}

void Engine::resetStats() {
  stats_ = StatsInfo{};
  emit statsChanged(stats_);
}

void Engine::stopProcess(QProcess *process, bool force) {
  if (!process) return;
#ifdef Q_OS_UNIX
  const qint64 pid = process->processId();
  if (pid > 0) {
    ::kill(static_cast<pid_t>(-pid), force ? SIGKILL : SIGTERM);
    return;
  }
#else
  Q_UNUSED(force);
#endif
  if (force) process->kill();
  else process->terminate();
}

void Engine::switchStreamPreset(const StreamOptions &options) {
  if (!streamProc_) return;
  if (activeOptions_.statusEvents && streamProc_->state() == QProcess::Running) {
    // The bundled engine can reopen its stream in place with new settings.
    QJsonObject command;
    if (options.hasPreset) {
      const QStringList parts = options.preset.resolution.split(QLatin1Char('x'));
      if (parts.size() == 2) {
        command.insert(QStringLiteral("width"), parts.at(0).toInt());
        command.insert(QStringLiteral("height"), parts.at(1).toInt());
      }
      command.insert(QStringLiteral("fps"), options.preset.fps);
      command.insert(QStringLiteral("bitrate"), options.preset.bitrate);
      command.insert(QStringLiteral("codec"), options.preset.videoCodec);
      command.insert(QStringLiteral("hdr"), options.preset.hdr);
    } else {
      command.insert(QStringLiteral("codec"), QStringLiteral("auto"));
      command.insert(QStringLiteral("hdr"), false);
    }
    streamProc_->write(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n');
    activeOptions_ = options;
    lastOptions_ = options;
    endingTimer_->stop();
    switching_ = false;
    stopping_ = false;
    reconnectAttempts_ = 0;
    lastStreamError_.clear();
    qmlError_.clear();
    cleanupError_.clear();
    cleanupSeen_ = false;
    outputBuffer_.clear();
    sdlStep_.clear();
    sdlFailure_.clear();
    onScreen_ = false;
    resetStats();
    emit sessionChanged();
    return;
  }
  endingTimer_->stop();
  switching_ = true;
  switchOptions_ = options;
  stopping_ = true;
  stopProcess(streamProc_, false);
}

bool Engine::pasteClipboard() {
  if (!streamProc_ || streamProc_->state() != QProcess::Running) return false;
  if (!activeOptions_.statusEvents) return false;
  const QJsonObject command{{QStringLiteral("paste"), true}};
  streamProc_->write(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n');
  return true;
}

void Engine::stopStream() {
  endingTimer_->stop();
  if (switching_) {
    switching_ = false;
    stopping_ = false;
  }
  userStop_ = true;
  stopping_ = true;
  reconnectTimer_->stop();
  if (!streamProc_) {
    StreamLog::finish(QStringLiteral("You ended the stream."));
    userStop_ = false;
    emit sessionChanged();
    emit streamEnded(false, QString());
    return;
  }
  QProcess *process = streamProc_;
  stopProcess(process, false);
#ifdef Q_OS_WIN
  if (const qint64 pid = process->processId(); pid > 0) {
    QProcess::execute(QStringLiteral("taskkill"), {QStringLiteral("/pid"), QString::number(pid), QStringLiteral("/T"), QStringLiteral("/F")});
  }
#endif
  QPointer<QProcess> guard(process);
  QTimer::singleShot(5000, this, [this, guard]() {
    if (guard && streamProc_ == guard.data()) stopProcess(guard.data(), true);
  });
}

void Engine::quitGame(const QString &address) {
  if (streamProc_ && activeOptions_.address == address) quitting_ = true;
  if (reconnectTimer_->isActive()) {
    reconnectTimer_->stop();
    quitting_ = true;
    StreamLog::finish(QStringLiteral("You quit the game on the PC."));
    emit streamEnded(false, QString());
  }
  const Command command = resolve();
  if (command.program.isEmpty()) return;
  const Command quit = commandFor(quitArgs(address));
  const QString configFile = engineConfigFile();
  QThread *worker = QThread::create([this, workers = workers_, address, quit, configFile]() {
    QString failure;
    bool ok = false;
    bool usedDirect = false;
#ifndef Q_OS_WIN
    QByteArray certificate;
    QByteArray key;
    if (!configFile.isEmpty() && MoonConfig::identity(configFile, &certificate, &key)) {
      const Gamestream::ServerInfo info = Gamestream::identify(address, 5000, HOST_PORT);
      const QByteArray serverCertificate = info.valid
        ? MoonConfig::computerCertificate(configFile, address, info.uid) : QByteArray();
      if (!serverCertificate.isEmpty()) {
        Gamestream::Known known;
        known.address = address;
        known.securePort = info.securePort;
        known.uid = info.uid;
        known.certificate = certificate;
        known.key = key;
        known.serverCertificate = serverCertificate;
        known.valid = true;
        usedDirect = true;
        ok = Gamestream::closeGame(known, &failure);
      }
    }
#endif
    if (!usedDirect) {
      const CliResult quitResult = runCli(quit.program, quit.args, 20000);
      ok = quitResult.started && !quitResult.timedOut && quitResult.code == 0;
      if (!ok) {
        const QString detail = QString::fromUtf8(quitResult.err).trimmed().left(400);
        failure = detail.isEmpty()
          ? QStringLiteral("The PC did not quit the game. It may already have ended.")
          : QStringLiteral("The PC did not quit the game: ") + detail;
      }
    }
    std::lock_guard<std::mutex> lock(workers->mutex);
    if (!workers->alive) return;
    QMetaObject::invokeMethod(this, [this, ok, failure]() {
      if (!ok) {
        emit errorReported(QStringLiteral("Engine"),
                           QStringLiteral("Quitting the game on the PC failed: %1")
                             .arg(failure.isEmpty() ? QStringLiteral("the PC did not answer") : failure));
      }
    }, Qt::QueuedConnection);
  });
  connect(worker, &QThread::finished, worker, &QObject::deleteLater);
  worker->start();
}

void Engine::probeAsync(const QString &address, int timeoutMs, std::function<void(bool)> done) {
  auto *socket = new QTcpSocket(this);
  auto *timer = new QTimer(this);
  timer->setSingleShot(true);
  auto finished = std::make_shared<bool>(false);
  auto finish = [socket, timer, done, finished](bool ok) {
    if (*finished) return;
    *finished = true;
    timer->stop();
    QObject::disconnect(socket, nullptr, nullptr, nullptr);
    socket->deleteLater();
    timer->deleteLater();
    if (done) done(ok);
  };
  connect(socket, &QTcpSocket::connected, this, [finish]() { finish(true); });
  connect(socket, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) { finish(false); });
  connect(timer, &QTimer::timeout, this, [finish]() { finish(false); });
  timer->start(timeoutMs);
  socket->connectToHost(Address::split(address).host, static_cast<quint16>(Address::split(address).port));
}

void Engine::testConnection(const QString &address, std::function<void(bool, int, const QString &)> done) {
  auto *socket = new QTcpSocket(this);
  auto *timer = new QTimer(this);
  timer->setSingleShot(true);
  auto *clock = new QElapsedTimer();
  clock->start();
  auto finished = std::make_shared<bool>(false);
  auto finish = [socket, timer, clock, done, address, finished](bool ok, int ms) {
    if (*finished) return;
    *finished = true;
    timer->stop();
    QObject::disconnect(socket, nullptr, nullptr, nullptr);
    socket->deleteLater();
    timer->deleteLater();
    delete clock;
    if (!done) return;
    if (ok) {
      done(true, ms, QStringLiteral("The host’s control port answers. Handshake took %1 ms.").arg(ms));
    } else {
      done(false, 0, QStringLiteral("No answer from %1. Check that the host engine is running on the PC, that the firewall allows it, and that the address is right.").arg(address));
    }
  };
  connect(socket, &QTcpSocket::connected, this, [finish, clock]() { finish(true, static_cast<int>(clock->elapsed())); });
  connect(socket, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) { finish(false, 0); });
  connect(timer, &QTimer::timeout, this, [finish]() { finish(false, 0); });
  timer->start(800);
  socket->connectToHost(Address::split(address).host, static_cast<quint16>(Address::split(address).port));
}

void Engine::wake(const QString &address, const QString &mac) {
  const QString hex = QString(mac).remove(QRegularExpression(QStringLiteral("[^0-9A-Fa-f]"))).toUpper();
  if (hex.size() != 12 || hex == QLatin1String("000000000000")) {
    emit wakeFinished(false, QStringLiteral("That does not look like a MAC address."));
    return;
  }
  QByteArray packet(6, char(0xFF));
  for (int copy = 0; copy < 16; ++copy) {
    for (int i = 0; i < 6; ++i) packet.append(char(hex.mid(i * 2, 2).toInt(nullptr, 16)));
  }
  QUdpSocket udp;
  QStringList targets{QStringLiteral("255.255.255.255")};
  const QStringList parts = Address::split(address).host.split(QLatin1Char('.'));
  if (parts.size() == 4) targets << QStringLiteral("%1.%2.%3.255").arg(parts[0], parts[1], parts[2]);
  bool sent = false;
  for (int port : {9, 7}) {
    for (const QString &target : targets) {
      if (udp.writeDatagram(packet, QHostAddress(target), port) == packet.size()) sent = true;
    }
  }
  if (!sent) {
    emit wakeFinished(false, QStringLiteral("The wake packet could not be sent."));
    return;
  }
  wakeClock_.restart();
  currentAddressForWake_ = address;
  wakeTimer_->start(3000);
}

void Engine::checkWake() {
  if (wakeClock_.elapsed() > 90000) {
    wakeTimer_->stop();
    emit wakeFinished(false, QStringLiteral("The wake packet went out, but %1 did not answer. A PC that was fully shut down needs Wake-on-LAN enabled in its BIOS and on its network adapter.").arg(currentAddressForWake_));
    return;
  }
  probeAsync(currentAddressForWake_, 1500, [this](bool ok) {
    if (ok) {
      wakeTimer_->stop();
      emit wakeFinished(true, QStringLiteral("The PC is awake."));
    }
  });
}

void Engine::discover() {
  if (discoveryActive_) return;
  auto own = std::make_shared<QSet<QString>>();
  QStringList interfaceAddresses;
  for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
    if (!(iface.flags() & QNetworkInterface::IsUp) || !(iface.flags() & QNetworkInterface::IsRunning)
        || (iface.flags() & QNetworkInterface::IsLoopBack)) continue;
    for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
      if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
      own->insert(entry.ip().toString());
      if (!interfaceAddresses.contains(entry.ip().toString())) interfaceAddresses.push_back(entry.ip().toString());
    }
  }
  if (interfaceAddresses.isEmpty()) {
    emit discoveryFinished();
    return;
  }
  discoveryActive_ = true;
  struct State {
    QSet<QString> uids;
    int pending = 0;
    bool swept = false;
    bool finished = false;
  };
  auto state = std::make_shared<State>();
  auto finishIfDone = [this, state]() {
    if (state->finished || !state->swept || state->pending > 0) return;
    state->finished = true;
    discoveryActive_ = false;
    emit discoveryFinished();
  };
  auto check = std::make_shared<std::function<void(const QString &, int)>>();
  *check = [this, own, state, finishIfDone](const QString &address, int timeoutMs) {
    if (own->contains(Address::split(address).host)) return;
    state->pending += 1;
    auto *socket = new QTcpSocket(this);
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    auto done = std::make_shared<bool>(false);
    auto finish = [this, socket, timer, done, state, finishIfDone]() {
      if (*done) return;
      *done = true;
      timer->stop();
      QObject::disconnect(socket, nullptr, nullptr, nullptr);
      socket->deleteLater();
      timer->deleteLater();
      state->pending -= 1;
      finishIfDone();
    };
    connect(socket, &QTcpSocket::connected, this, [socket, address]() {
      socket->write(QByteArray("GET /serverinfo?uniqueid=0123456789ABCDEF HTTP/1.0\r\nHost: ")
                    + Address::split(address).host.toUtf8() + QByteArray("\r\n\r\n"));
    });
    connect(socket, &QTcpSocket::readyRead, this, [this, socket, state, address]() {
      const QString response = QString::fromUtf8(socket->readAll());
      const QString uid = xmlField(response, QStringLiteral("uniqueid")).left(64);
      if (!uid.isEmpty() && !state->uids.contains(uid)) {
        state->uids.insert(uid);
        const QString name = xmlField(response, QStringLiteral("hostname")).left(64);
        emit discovered(address, name.isEmpty() ? address : name, uid, hardwareAddressFor(Address::split(address).host));
      }
    });
    connect(socket, &QTcpSocket::disconnected, this, [finish]() { finish(); });
    connect(socket, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) { finish(); });
    connect(timer, &QTimer::timeout, this, [finish]() { finish(); });
    timer->start(timeoutMs);
    socket->connectToHost(Address::split(address).host, static_cast<quint16>(Address::split(address).port));
  };
  auto sweep = [this, own, state, check, interfaceAddresses, finishIfDone]() {
    if (state->swept) return;
    state->swept = true;
    for (const QString &address : interfaceAddresses) {
      const QStringList parts = address.split(QLatin1Char('.'));
      if (parts.size() != 4) continue;
      const QString prefix = QStringLiteral("%1.%2.%3.").arg(parts[0], parts[1], parts[2]);
      for (int i = 1; i < 255; ++i) {
        const QString candidate = prefix + QString::number(i);
        if (!own->contains(candidate)) (*check)(candidate, 1000);
      }
    }
    finishIfDone();
  };

  // The host engine announces itself over mDNS as _nvstream._tcp; an
  // announcement only says where to look, and what it lists is what answered
  // the request above. Plenty of home routers keep multicast from crossing
  // between Wi-Fi and cable, so the subnet is asked when nothing answers here.
  auto candidates = std::make_shared<QStringList>();
  auto sockets = std::make_shared<QList<QUdpSocket *>>();
  auto listen = [this, sockets, candidates](int port, bool group) {
    auto *socket = new QUdpSocket(this);
    const bool bound = port > 0
      ? socket->bind(QHostAddress::AnyIPv4, static_cast<quint16>(port), QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)
      : socket->bind(QHostAddress::AnyIPv4, 0);
    if (!bound) {
      delete socket;
      return;
    }
    if (group) socket->joinMulticastGroup(QHostAddress(QStringLiteral("224.0.0.251")));
    connect(socket, &QUdpSocket::readyRead, this, [socket, candidates]() {
      while (socket->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = socket->receiveDatagram();
        QStringList listed;
        int port = Address::kDefaultPort;
        if (!parseMdnsAnswer(datagram.data(), &listed, &port)) continue;
        QStringList all = listed;
        all.prepend(datagram.senderAddress().toString());
        for (const QString &host : all) {
          if (host.isEmpty()) continue;
          const QString address = Address::join(host, port);
          if (!candidates->contains(address)) candidates->append(address);
        }
      }
    });
    sockets->append(socket);
  };
  listen(5353, true);
  listen(0, false);
  const QByteArray query = mdnsQuery();
  for (QUdpSocket *socket : *sockets) {
    socket->writeDatagram(query, QHostAddress(QStringLiteral("224.0.0.251")), 5353);
  }
  QTimer *again = new QTimer(this);
  again->setSingleShot(true);
  connect(again, &QTimer::timeout, this, [sockets, query]() {
    for (QUdpSocket *socket : *sockets) {
      if (socket->state() == QAbstractSocket::BoundState) {
        socket->writeDatagram(query, QHostAddress(QStringLiteral("224.0.0.251")), 5353);
      }
    }
  });
  again->start(1000);
  QTimer::singleShot(2800, this, [this, sockets, candidates, state, check, sweep, finishIfDone, own]() {
    for (QUdpSocket *socket : *sockets) socket->deleteLater();
    sockets->clear();
    QStringList targets;
    for (const QString &address : *candidates) {
      if (!own->contains(Address::split(address).host) && !targets.contains(address)) targets.append(address);
    }
    for (const QString &address : targets) (*check)(address, 1000);
    if (targets.isEmpty()) {
      sweep();
      return;
    }
    QTimer::singleShot(1500, this, [state, sweep, finishIfDone]() {
      if (state->uids.isEmpty()) {
        sweep();
      } else {
        state->swept = true;
        finishIfDone();
      }
    });
  });
}

void Engine::downloadEngine() {
  QNetworkRequest request{QUrl(QStringLiteral("https://api.github.com/repos/moonlight-stream/moonlight-qt/releases/latest"))};
  request.setRawHeader("User-Agent", "solstice-native");
  request.setRawHeader("Accept", "application/vnd.github+json");
  QNetworkReply *reply = network_->get(request);
  connect(reply, &QNetworkReply::finished, this, [this, reply]() {
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
      emit downloadFinished(false, QStringLiteral("The engine download could not be reached. Check the connection and try again."));
      return;
    }
    const QJsonObject release = QJsonDocument::fromJson(reply->readAll()).object();
    QString url;
    for (const QJsonValue &value : release.value(QStringLiteral("assets")).toArray()) {
      const QJsonObject asset = value.toObject();
      const QString name = asset.value(QStringLiteral("name")).toString();
#ifdef Q_OS_WIN
      if (name.startsWith(QStringLiteral("MoonlightPortable-x64-")) && name.endsWith(QStringLiteral(".zip"))) {
#else
      if (name.startsWith(QStringLiteral("Moonlight-")) && name.endsWith(QStringLiteral("-x86_64.AppImage"))) {
#endif
        url = asset.value(QStringLiteral("browser_download_url")).toString();
        break;
      }
    }
    if (url.isEmpty()) {
      emit downloadFinished(false, QStringLiteral("No engine build was offered for this system."));
      return;
    }
    QDir().mkpath(engineDir());
    const QString temporary = QDir(engineDir()).filePath(QStringLiteral("moonlight.download"));
    QNetworkRequest download{QUrl(url)};
    download.setRawHeader("User-Agent", "solstice-native");
    QNetworkReply *fileReply = network_->get(download);
    connect(fileReply, &QNetworkReply::finished, this, [this, fileReply, temporary]() {
      fileReply->deleteLater();
      if (fileReply->error() != QNetworkReply::NoError) {
        QFile::remove(temporary);
        emit downloadFinished(false, QStringLiteral("The engine download did not finish. Check the connection and try again."));
        return;
      }
      QFile file(temporary);
      if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit downloadFinished(false, QStringLiteral("The engine folder could not be created."));
        return;
      }
      file.write(fileReply->readAll());
      file.close();
#ifndef Q_OS_WIN
      QFile::setPermissions(temporary, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
      const QString target = downloadedPath();
      QFile::remove(target);
      if (!QFile::rename(temporary, target)) {
        QFile::remove(temporary);
        emit downloadFinished(false, QStringLiteral("The engine download could not be unpacked. Try again."));
        return;
      }
#else
      const QString unpacked = QDir(engineDir()).filePath(QStringLiteral("unpacked"));
      QDir(unpacked).removeRecursively();
      QDir().mkpath(unpacked);
      QProcess extract;
      extract.start(QStringLiteral("tar"), {QStringLiteral("-xf"), temporary, QStringLiteral("-C"), unpacked});
      if (!extract.waitForFinished(90000) || extract.exitCode() != 0) {
        const QString script = QStringLiteral("Expand-Archive -LiteralPath '%1' -DestinationPath '%2' -Force")
          .arg(QDir::toNativeSeparators(temporary), QDir::toNativeSeparators(unpacked));
        extract.start(QStringLiteral("powershell.exe"),
                      {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), script});
        extract.waitForFinished(120000);
      }
      const QString exe = findFileNamed(unpacked, QStringLiteral("Moonlight.exe"));
      if (exe.isEmpty()) {
        QFile::remove(temporary);
        QDir(unpacked).removeRecursively();
        emit downloadFinished(false, QStringLiteral("The engine was not in the downloaded build. Try again."));
        return;
      }
      const QString targetDir = QDir(engineDir()).filePath(QStringLiteral("moonlight"));
      QDir(targetDir).removeRecursively();
      const QString sourceDir = QFileInfo(exe).absolutePath();
      if (!QDir().rename(sourceDir, targetDir) && !copyDirectory(sourceDir, targetDir)) {
        QFile::remove(temporary);
        QDir(unpacked).removeRecursively();
        emit downloadFinished(false, QStringLiteral("The engine download could not be unpacked. Try again."));
        return;
      }
      QFile::remove(temporary);
      QDir(unpacked).removeRecursively();
      if (!QFileInfo::exists(downloadedPath())) {
        emit downloadFinished(false, QStringLiteral("The engine download could not be unpacked. Try again."));
        return;
      }
#endif
      refresh();
      emit downloadFinished(true, QStringLiteral("The streaming engine is installed."));
    });
  });
}
