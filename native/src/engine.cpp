#include "engine.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTcpSocket>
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
  network_ = new QNetworkAccessManager(this);
}

Engine::~Engine() {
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
  candidates << appDir.filePath(name);
  candidates << appDir.filePath(QStringLiteral("../bin/") + name);
  candidates << appDir.filePath(QStringLiteral("../share/solstice/") + name);
  candidates << appDir.filePath(QStringLiteral("../Resources/bin/") + name);
  for (const QString &candidate : candidates) {
    if (QFileInfo::exists(candidate)) return QFileInfo(candidate).absoluteFilePath();
  }
  return QString();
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
  const Command command = commandFor(listingArgs(address));
  if (command.program.isEmpty()) {
    emit appsListed(address, false, {}, QStringLiteral("The streaming engine is not installed."));
    return;
  }
  listProc_ = new QProcess(this);
  listProc_->setProcessChannelMode(QProcess::MergedChannels);
  connect(listProc_, &QProcess::finished, this, [this, address](int code, QProcess::ExitStatus status) {
    QProcess *process = listProc_;
    listProc_ = nullptr;
    const QString output = QString::fromUtf8(process->readAllStandardOutput());
    if (process) process->deleteLater();
    if (status != QProcess::NormalExit || code != 0) {
      const QString detail = output.trimmed().left(300);
      emit appsListed(address, false, {}, detail.isEmpty()
        ? QStringLiteral("Could not get the app list. Make sure the PC is paired and its host engine is running.")
        : QStringLiteral("Could not get the app list: ") + detail);
      return;
    }
    QStringList apps;
    for (const QString &line : output.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts)) {
      const QString name = line.trimmed();
      if (!name.isEmpty() && !apps.contains(name)) apps.push_back(name);
    }
    apps.sort(Qt::CaseInsensitive);
    if (apps.isEmpty()) {
      emit appsListed(address, false, {}, QStringLiteral("The PC offered no apps."));
    } else {
      emit appsListed(address, true, apps, QString());
    }
  });
  connect(listProc_, &QProcess::errorOccurred, this, [this, address](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    if (listProc_) {
      listProc_->deleteLater();
      listProc_ = nullptr;
    }
    emit appsListed(address, false, {}, QStringLiteral("The streaming engine could not be started."));
  });
  QTimer::singleShot(25000, this, [this]() {
    if (listProc_) listProc_->kill();
  });
  listProc_->start(command.program, command.args);
}

void Engine::listArt(const QString &address, const QString &hostId) {
  const Command command = commandFor(listingArgs(address, true));
  if (command.program.isEmpty()) {
    emit artListed(address, hostId, {}, {});
    return;
  }
  QProcess *process = new QProcess(this);
  process->setProcessChannelMode(QProcess::MergedChannels);
  connect(process, &QProcess::finished, this, [this, process, address, hostId](int code, QProcess::ExitStatus status) {
    const QString output = QString::fromUtf8(process->readAllStandardOutput());
    process->deleteLater();
    if (status != QProcess::NormalExit || code != 0) {
      emit artListed(address, hostId, {}, {});
      return;
    }
    QHash<QString, QString> art;
    QHash<QString, int> ids;
    const QRegularExpression linePattern(QStringLiteral("^\"(.*)\",(\\d+),\\w+,\\w+,\\w+,\\w+,\"(.*)\"$"));
    const QRegularExpression placeholder(QStringLiteral("^(130x180|628x888|200x266)$"));
    for (const QString &line : output.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts)) {
      const auto match = linePattern.match(line);
      if (!match.hasMatch()) continue;
      QString name = match.captured(1);
      name.replace(QStringLiteral("\"\""), QStringLiteral("\""));
      const int id = match.captured(2).toInt();
      ids.insert(name, id);
      QString url = match.captured(3);
      url.replace(QStringLiteral("\"\""), QStringLiteral("\""));
      if (!url.startsWith(QStringLiteral("file:///")) && !url.startsWith(QStringLiteral("file://"))) continue;
      QString path = url.mid(url.startsWith(QStringLiteral("file:///")) ? 7 : 7);
      if (!path.startsWith(QLatin1Char('/')) && QDir::isAbsolutePath(path)) path.prepend(QLatin1Char('/'));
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
    emit artListed(address, hostId, art, ids);
  });
  connect(process, &QProcess::errorOccurred, this, [this, process, address, hostId](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    process->deleteLater();
    emit artListed(address, hostId, {}, {});
  });
  QTimer::singleShot(180000, this, [process]() { if (process->state() != QProcess::NotRunning) process->kill(); });
  process->start(command.program, command.args);
}

void Engine::pair(const QString &address) {
  if (pairProc_) {
    pairProc_->kill();
    pairProc_->deleteLater();
    pairProc_ = nullptr;
  }
  const QString pin = QString::number(QRandomGenerator::global()->bounded(1000, 10000));
  const Command command = commandFor(pairArgs(address, pin));
  if (command.program.isEmpty()) {
    emit pairingFinished(false, QStringLiteral("The streaming engine is not installed."));
    return;
  }
  pairProc_ = new QProcess(this);
  pairProc_->setProcessChannelMode(QProcess::MergedChannels);
  connect(pairProc_, &QProcess::finished, this, [this, address](int code, QProcess::ExitStatus status) {
    QProcess *process = pairProc_;
    pairProc_ = nullptr;
    const QString output = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
    process->deleteLater();
    if (status == QProcess::NormalExit && code == 0) {
      emit pairingFinished(true, QStringLiteral("The PC accepted %1. Refresh the games to see its list.").arg(address));
    } else {
      emit pairingFinished(false, QStringLiteral("The PC did not accept the PIN. Check that the PIN shown here was approved on the PC."));
    }
  });
  connect(pairProc_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    if (pairProc_) {
      pairProc_->deleteLater();
      pairProc_ = nullptr;
    }
    emit pairingFinished(false, QStringLiteral("The streaming engine could not be started."));
  });
  QTimer::singleShot(180000, this, [this]() { if (pairProc_) pairProc_->kill(); });
  emit pairingStarted(address, pin);
  pairProc_->start(command.program, command.args);
}

void Engine::cancelPairing() {
  if (pairProc_) {
    pairProc_->kill();
    pairProc_->deleteLater();
    pairProc_ = nullptr;
    emit pairingFinished(false, QStringLiteral("Pairing cancelled."));
  }
}

void Engine::startStream(const StreamOptions &options) {
  if (streamProc_ || reconnectTimer_->isActive()) {
    emit streamEnded(true, QStringLiteral("A stream is already running."));
    return;
  }
  if (commandFor({}).program.isEmpty()) {
    emit streamEnded(true, QStringLiteral("The streaming engine is not installed."));
    return;
  }
  lastOptions_ = options;
  activeOptions_ = options;
  stopping_ = false;
  quitting_ = false;
  onScreen_ = false;
  lastStreamError_.clear();
  outputBuffer_.clear();
  reconnectAttempts_ = 0;
  startedAt_ = QDateTime::currentMSecsSinceEpoch();
  resetStats();
  emit sessionChanged();
  launchStream();
}

void Engine::launchStream() {
  if (stopping_) return;
  const Command command = commandFor(streamArgs(activeOptions_), {
    {QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_BACKGROUND"), QStringLiteral("#0e1220")},
    {QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_PRIMARY"), QStringLiteral("#0e1220")},
    {QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_FOREGROUND"), QStringLiteral("#0e1220")},
    {QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_ACCENT"), QStringLiteral("#ffb938")},
  });
  if (command.program.isEmpty()) {
    emit streamEnded(true, QStringLiteral("The streaming engine is not installed."));
    return;
  }
  streamProc_ = new QProcess(this);
  streamProc_->setProcessChannelMode(QProcess::SeparateChannels);
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  if (command.flatpak) {
    environment.insert(QStringLiteral("QT_QUICK_CONTROLS_MATERIAL_ACCENT"), QStringLiteral("#ffb938"));
  }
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
      emit streamEnded(true, QStringLiteral("The streaming engine could not be started."));
    }
  });
  connect(streamProc_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
    QProcess *process = streamProc_;
    if (!process) return;
    streamProc_ = nullptr;
    if (onScreen_ == false && !lastStreamError_.isEmpty()) {
      // already recorded
    }
    process->deleteLater();
    emit sessionChanged();
    if (switching_) {
      switching_ = false;
      activeOptions_ = switchOptions_;
      stopping_ = false;
      quitting_ = false;
      onScreen_ = false;
      lastStreamError_.clear();
      reconnectAttempts_ = 0;
      emit sessionChanged();
      launchStream();
      return;
    }
    if (stopping_) {
      stopping_ = false;
      emit streamEnded(false, QString());
      return;
    }
    if (quitting_) {
      quitting_ = false;
      emit streamEnded(false, QString());
      return;
    }
    const bool failed = status != QProcess::NormalExit || code != 0 || !lastStreamError_.isEmpty();
    if (failed && reconnectAttempts_ < 2) {
      reconnectAttempts_ += 1;
      reconnectTimer_->start(1200);
      return;
    }
    const QString reason = lastStreamError_.isEmpty()
      ? QStringLiteral("The streaming engine exited with code %1.").arg(code) : lastStreamError_;
    emit streamEnded(failed, failed ? reason : QString());
  });
  streamProc_->start(command.program, command.args);
  QTimer::singleShot(12000, this, [this]() {
    if (streamProc_ && !onScreen_) {
      onScreen_ = true;
      emit sessionChanged();
    }
  });
}

void Engine::failStream(const QString &message) {
  lastStreamError_ = message;
}

void Engine::feedStats(const QByteArray &chunk) {
  outputBuffer_ += QString::fromUtf8(chunk);
  int newline = -1;
  while ((newline = outputBuffer_.indexOf(QLatin1Char('\n'))) >= 0) {
    const QString line = outputBuffer_.left(newline).trimmed();
    outputBuffer_ = outputBuffer_.mid(newline + 1);
    if (line.startsWith(QStringLiteral("Video stream:")) || line.startsWith(QStringLiteral("Bitrate:"))
        || line.startsWith(QStringLiteral("Average network latency:")) || line.startsWith(QStringLiteral("Host processing latency"))
        || line.startsWith(QStringLiteral("Frames dropped by your network connection:"))
        || line.startsWith(QStringLiteral("Rendering frame rate:"))) {
      parseStatsLine(line);
      continue;
    }
    if (!onScreen_ && (line.contains(QStringLiteral("Received first video packet"))
                       || line.contains(QStringLiteral("Starting input stream")))) {
      onScreen_ = true;
      emit sessionChanged();
      continue;
    }
    const QRegularExpression qtCritical(QStringLiteral(" - Qt Critical: (.+)$"));
    const auto critical = qtCritical.match(line);
    if (critical.hasMatch()) {
      const QString text = critical.captured(1).trimmed();
      if (!text.startsWith(QStringLiteral("Q")) && !text.startsWith(QStringLiteral("qrc:"))
          && !text.startsWith(QStringLiteral("file:"))) {
        lastStreamError_ = text.left(400);
        emit sessionChanged();
      }
    }
    if (line.contains(QStringLiteral("Cleaning up platform"))) {
      // the process will finish shortly
    }
  }
  if (outputBuffer_.size() > MAX_FRAME) outputBuffer_ = outputBuffer_.right(MAX_FRAME);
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
  switching_ = true;
  switchOptions_ = options;
  stopping_ = true;
  stopProcess(streamProc_, false);
}

void Engine::stopStream() {
  if (switching_) {
    switching_ = false;
    stopping_ = false;
  }
  stopping_ = true;
  reconnectTimer_->stop();
  if (!streamProc_) {
    emit sessionChanged();
    emit streamEnded(false, QString());
    return;
  }
  QProcess *process = streamProc_;
  stopProcess(process, false);
#ifdef Q_OS_WIN
  QProcess::execute(QStringLiteral("taskkill"), {QStringLiteral("/pid"), QString::number(process->processId()), QStringLiteral("/T"), QStringLiteral("/F")});
#endif
  QTimer::singleShot(5000, this, [this, process]() {
    if (streamProc_ == process) stopProcess(process, true);
  });
}

void Engine::quitGame(const QString &address) {
  if (streamProc_ && activeOptions_.address == address) quitting_ = true;
  if (reconnectTimer_->isActive()) {
    reconnectTimer_->stop();
    quitting_ = true;
    emit streamEnded(false, QString());
  }
  const Command command = commandFor(quitArgs(address));
  if (command.program.isEmpty()) return;
  QProcess *process = new QProcess(this);
  process->setProcessChannelMode(QProcess::MergedChannels);
  connect(process, &QProcess::finished, this, [process](int, QProcess::ExitStatus) { process->deleteLater(); });
  process->start(command.program, command.args);
  QTimer::singleShot(20000, process, [process]() {
    if (process->state() != QProcess::NotRunning) process->kill();
  });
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
  socket->connectToHost(address, HOST_PORT);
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
  socket->connectToHost(address, HOST_PORT);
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
  const QStringList parts = address.split(QLatin1Char('.'));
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
  // Scan the local subnet on the host's control port. The same port answers
  // /serverinfo with the PC's name and id, without needing a pairing.
  QStringList addresses;
  for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
    if (!(iface.flags() & QNetworkInterface::IsUp) || !(iface.flags() & QNetworkInterface::IsRunning)
        || (iface.flags() & QNetworkInterface::IsLoopBack)) continue;
    for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
      const QHostAddress host = entry.ip();
      if (host.protocol() != QAbstractSocket::IPv4Protocol) continue;
      const QStringList parts = host.toString().split(QLatin1Char('.'));
      if (parts.size() != 4) continue;
      const QString prefix = QStringLiteral("%1.%2.%3.").arg(parts[0], parts[1], parts[2]);
      for (int i = 1; i < 255; ++i) {
        const QString candidate = prefix + QString::number(i);
        if (candidate != host.toString() && !addresses.contains(candidate)) addresses.push_back(candidate);
      }
    }
  }
  if (addresses.isEmpty()) {
    emit discoveryFinished();
    return;
  }
  struct ScanState {
    QStringList pending;
    int active = 0;
    int remaining = 0;
  };
  auto *state = new ScanState{addresses, 0, static_cast<int>(addresses.size())};
  auto startNext = std::make_shared<std::function<void()>>();
  auto *socketHolder = new QList<QTcpSocket*>();
  *startNext = [this, state, startNext, socketHolder]() {
    while (state->active < 32 && !state->pending.isEmpty()) {
      const QString address = state->pending.takeFirst();
      auto *socket = new QTcpSocket(this);
      auto *timer = new QTimer(this);
      timer->setSingleShot(true);
      state->active += 1;
      auto done = std::make_shared<bool>(false);
      auto finish = [this, state, startNext, socketHolder, socket, timer, done]() {
        if (*done) return;
        *done = true;
        timer->stop();
        QObject::disconnect(socket, nullptr, nullptr, nullptr);
        socket->deleteLater();
        timer->deleteLater();
        state->active -= 1;
        state->remaining -= 1;
        if (state->remaining <= 0) {
          delete state;
          delete socketHolder;
          emit discoveryFinished();
          return;
        }
        (*startNext)();
      };
      connect(socket, &QTcpSocket::connected, this, [socket, finish, address]() {
        socket->write(QByteArray("GET /serverinfo?uniqueid=0123456789ABCDEF HTTP/1.0\r\nHost: ")
                      + address.toUtf8() + QByteArray("\r\n\r\n"));
      });
      connect(socket, &QTcpSocket::readyRead, this, [this, socket, finish, address]() {
        const QString response = QString::fromUtf8(socket->readAll());
        const QRegularExpression uidRe(QStringLiteral("<uniqueid>([^<]*)</uniqueid>"));
        const QRegularExpression nameRe(QStringLiteral("<hostname>([^<]*)</hostname>"));
        const auto uid = uidRe.match(response);
        if (uid.hasMatch() && !uid.captured(1).trimmed().isEmpty()) {
          const auto name = nameRe.match(response);
          emit discovered(address, name.hasMatch() ? name.captured(1).trimmed() : address, uid.captured(1).trimmed());
        }
        finish();
      });
      connect(socket, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) { finish(); });
      connect(timer, &QTimer::timeout, this, [finish]() { finish(); });
      timer->start(600);
      socket->connectToHost(address, HOST_PORT);
    }
  };
  (*startNext)();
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
