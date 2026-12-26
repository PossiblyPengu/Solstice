#include "host.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QSslConfiguration>
#include <QSslError>
#include <QSslSocket>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

namespace {
const QString kServiceName = QStringLiteral("SolsticeHost");
const QString kFirewallRule = QStringLiteral("Solstice Host");
const QString kEngineFolder = QStringLiteral("Solstice Host");
const int kWebUiPort = 47990;

QString quotePs(const QString &value) {
  QString out = value;
  out.replace(QLatin1Char('\''), QStringLiteral("''"));
  return QLatin1Char('\'') + out + QLatin1Char('\'');
}

QString escapeValue(QString value) {
  value.replace(QLatin1Char('$'), QStringLiteral("$$"));
  return value;
}

QString plainValue(QString value) {
  value.replace(QStringLiteral("$$"), QStringLiteral("$"));
  return value;
}
} // namespace

HostManager::HostManager(QObject *parent) : QObject(parent), network_(new QNetworkAccessManager(this)) {}

bool HostManager::supported() const {
#ifdef Q_OS_WIN
  return true;
#else
  return false;
#endif
}

QString HostManager::engineDir() const {
  const QString programFiles = qEnvironmentVariable("ProgramFiles", QStringLiteral("C:/Program Files"));
  return QDir(programFiles).filePath(kEngineFolder);
}

QString HostManager::baseDir() const {
  QString local = qEnvironmentVariable("LOCALAPPDATA");
  if (local.isEmpty()) local = QDir::homePath() + QStringLiteral("/AppData/Local");
  return QDir(local).filePath(QStringLiteral("Solstice"));
}

QString HostManager::settingsPath() const {
#ifdef Q_OS_WIN
  QString base = qEnvironmentVariable("APPDATA");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/AppData/Roaming");
  return QDir(base).filePath(QStringLiteral("Solstice/solstice-host.json"));
#else
  QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
  return QDir(base).filePath(QStringLiteral("Solstice/solstice-host.json"));
#endif
}

QString HostManager::bundledRoot() const {
  const QStringList candidates{
    QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("host-engine")),
    QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("../host-engine")),
    QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("../Resources/host-engine")),
  };
  for (const QString &candidate : candidates) {
    if (QFileInfo::exists(QDir(candidate).filePath(QStringLiteral("sunshine.exe")))) return QFileInfo(candidate).absoluteFilePath();
  }
  return QString();
}

QString HostManager::bundledVersion() const {
  const QString root = bundledRoot();
  if (root.isEmpty()) return QString();
  QFile file(QDir(root).filePath(QStringLiteral("version.txt")));
  if (!file.open(QIODevice::ReadOnly)) return QStringLiteral("bundled");
  const QString text = QString::fromUtf8(file.readAll()).trimmed();
  return text.isEmpty() ? QStringLiteral("bundled") : text;
}

QString HostManager::installedVersion() const {
  QFile file(QDir(engineDir()).filePath(QStringLiteral("version.txt")));
  if (!file.open(QIODevice::ReadOnly)) return QString();
  const QString text = QString::fromUtf8(file.readAll()).trimmed();
  return text.isEmpty() ? QString() : text;
}

QString HostManager::serviceState() const {
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (!cachedState_.isEmpty() && now - cachedStateAt_ < 1000) return cachedState_;
  QProcess process;
  process.start(QStringLiteral("sc.exe"), {QStringLiteral("query"), kServiceName});
  process.waitForFinished(2000);
  const QString output = QString::fromUtf8(process.readAllStandardOutput()) + QString::fromUtf8(process.readAllStandardError());
  const QRegularExpression stateRe(QStringLiteral(":\\s+([1-7])\\s+[A-Z]"));
  const auto match = stateRe.match(output);
  if (process.exitCode() == 1060 || !match.hasMatch()) {
    cachedState_ = QStringLiteral("missing");
  } else {
    const QString number = match.captured(1);
    if (number == QLatin1String("4")) cachedState_ = QStringLiteral("running");
    else if (number == QLatin1String("1")) cachedState_ = QStringLiteral("stopped");
    else cachedState_ = QStringLiteral("changing");
  }
  cachedStateAt_ = now;
  return cachedState_;
}

bool HostManager::installed() const {
  return !installedVersion().isEmpty() && QFileInfo::exists(QDir(engineDir()).filePath(QStringLiteral("sunshine.exe")))
    && serviceState() != QLatin1String("missing");
}

bool HostManager::updateAvailable() const {
  const QString bundled = bundledVersion();
  return supported() && !bundled.isEmpty() && bundled != installedVersion();
}

bool HostManager::upgradeAvailable() const {
  return supported() && installedVersion().isEmpty()
    && QFileInfo::exists(QDir(baseDir()).filePath(QStringLiteral("engine/sunshine.exe")));
}

bool HostManager::running() {
  return serviceState() == QLatin1String("running");
}

bool HostManager::streaming() {
  const QString log = QDir(engineDir()).filePath(QStringLiteral("config/sunshine.log"));
  QFile file(log);
  if (!file.open(QIODevice::ReadOnly)) return false;
  const qint64 size = file.size();
  file.seek(qMax<qint64>(0, size - 200 * 1024));
  const QString text = QString::fromUtf8(file.readAll());
  const int connected = text.lastIndexOf(QStringLiteral("CLIENT CONNECTED"));
  if (connected < 0) return false;
  const int ended = qMax(text.lastIndexOf(QStringLiteral("CLIENT DISCONNECTED")), text.lastIndexOf(QStringLiteral("Ping Timeout")));
  return connected > ended;
}

QString HostManager::controllerDriver() const {
  if (!supported()) return QString();
  QProcess reg;
  reg.start(QStringLiteral("reg"), {QStringLiteral("query"), QStringLiteral("HKLM\\SYSTEM\\CurrentControlSet\\Enum\\ROOT\\LIBVIRTUALHID")});
  if (reg.waitForFinished(1500) && reg.exitCode() == 0) return QStringLiteral("virtualhid");
  const QString root = qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"));
  if (QFileInfo::exists(QDir(root).filePath(QStringLiteral("System32/drivers/ViGEmBus.sys")))) return QStringLiteral("vigembus");
  return QString();
}

QString HostManager::localAddress() const {
  for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
    if (!(iface.flags() & QNetworkInterface::IsUp) || (iface.flags() & QNetworkInterface::IsLoopBack)) continue;
    for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
      if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) return entry.ip().toString();
    }
  }
  return QString();
}

QString HostManager::webUiUrl() const {
  return QStringLiteral("https://localhost:%1").arg(kWebUiPort);
}

QString HostManager::webUiAddress() const {
  const QString address = localAddress();
  return address.isEmpty() ? QStringLiteral("https://localhost:%1").arg(kWebUiPort)
                           : QStringLiteral("https://%1:%2").arg(address).arg(kWebUiPort);
}

QString HostManager::closeCommand(const QString &folder) {
  Q_UNUSED(folder);
  return QString();
}

QJsonObject HostManager::settings() const {
  QFile file(settingsPath());
  if (!file.open(QIODevice::ReadOnly)) return {};
  const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
  return document.isObject() ? document.object() : QJsonObject();
}

void HostManager::saveSettings(const QJsonObject &object) const {
  const QString path = settingsPath();
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
  file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
}

HostManager::Credentials HostManager::credentials() const {
  const QJsonObject account = settings().value(QStringLiteral("credentials")).toObject();
  return Credentials{account.value(QStringLiteral("username")).toString(), account.value(QStringLiteral("password")).toString()};
}

HostManager::Credentials HostManager::ensureCredentials() {
  Credentials account = credentials();
  if (account.valid()) return account;
  account.username = QStringLiteral("solstice");
  QByteArray bytes(12, Qt::Uninitialized);
  for (int i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<char>(QRandomGenerator::global()->bounded(256));
  account.password = QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
  QJsonObject stored = settings();
  stored.insert(QStringLiteral("credentials"), QJsonObject{{QStringLiteral("username"), account.username},
                                                            {QStringLiteral("password"), account.password}});
  saveSettings(stored);
  return account;
}

HostManager::Answer HostManager::ask(const QString &path, const QString &method, const QJsonObject &body, int timeoutMs) {
  Answer answer;
  if (!running()) {
    answer.message = QStringLiteral("Start hosting first.");
    return answer;
  }
  const Credentials account = credentials();
  if (!account.valid()) {
    answer.unauthorized = true;
    answer.message = QStringLiteral("No Web UI account yet.");
    return answer;
  }
  QNetworkRequest request{QUrl(QStringLiteral("https://127.0.0.1:%1%2").arg(kWebUiPort).arg(path))};
  request.setRawHeader("User-Agent", "solstice");
  request.setRawHeader("Accept", "application/json, */*; q=0.01");
  const QByteArray basic = QByteArray(account.username.toUtf8() + ":" + account.password.toUtf8()).toBase64();
  request.setRawHeader("Authorization", "Basic " + basic);
  QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
  ssl.setPeerVerifyMode(QSslSocket::VerifyNone);
  request.setSslConfiguration(ssl);
  QByteArray payload;
  if (!body.isEmpty()) {
    payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  }
  QNetworkReply *reply = method == QLatin1String("GET")
    ? network_->get(request)
    : network_->sendCustomRequest(request, method.toUtf8(), payload);
  connect(reply, &QNetworkReply::sslErrors, reply, [reply](const QList<QSslError> &) { reply->ignoreSslErrors(); });
  QEventLoop loop;
  QTimer timer;
  timer.setSingleShot(true);
  connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
  connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  timer.start(timeoutMs);
  loop.exec();
  if (!reply->isFinished()) {
    reply->abort();
    answer.message = QStringLiteral("The host did not answer in time.");
    reply->deleteLater();
    return answer;
  }
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  answer.status = status;
  const QByteArray raw = reply->readAll();
  if (status == 401) {
    answer.unauthorized = true;
    answer.message = QStringLiteral("The Web UI account was refused.");
    reply->deleteLater();
    return answer;
  }
  if (reply->error() != QNetworkReply::NoError && status == 0) {
    answer.message = reply->errorString();
    reply->deleteLater();
    return answer;
  }
  if (status < 200 || status >= 300) {
    const QJsonObject parsed = QJsonDocument::fromJson(raw).object();
    const QString reason = parsed.value(QStringLiteral("error")).toString();
    answer.message = QStringLiteral("The host answered %1%2").arg(status).arg(reason.isEmpty() ? QStringLiteral(".") : QStringLiteral(": ") + reason);
    reply->deleteLater();
    return answer;
  }
  answer.ok = true;
  answer.data = QJsonDocument::fromJson(raw);
  reply->deleteLater();
  return answer;
}

bool HostManager::changeConfig(const QJsonObject &values, QString *message) {
  const Answer now = ask(QStringLiteral("/api/config"), QStringLiteral("GET"));
  if (!now.ok) {
    if (message) *message = now.message;
    return false;
  }
  QJsonObject lines = now.data.object();
  lines.remove(QStringLiteral("status"));
  lines.remove(QStringLiteral("platform"));
  lines.remove(QStringLiteral("version"));
  for (auto it = values.begin(); it != values.end(); ++it) lines.insert(it.key(), it.value());
  const Answer saved = ask(QStringLiteral("/api/config"), QStringLiteral("POST"), lines, 20000);
  if (!saved.ok && message) *message = saved.message;
  return saved.ok;
}

QString HostManager::configValue(const QString &key) const {
  QFile file(QDir(engineDir()).filePath(QStringLiteral("config/sunshine.conf")));
  if (!file.open(QIODevice::ReadOnly)) return QString();
  for (const QString &line : QString::fromUtf8(file.readAll()).split(QRegularExpression(QStringLiteral("[\\r\\n]+")))) {
    const int eq = line.indexOf(QLatin1Char('='));
    if (eq > 0 && line.left(eq).trimmed() == key) return line.mid(eq + 1).trimmed();
  }
  return QString();
}

QString HostManager::setupHash() const {
  QFile file(QDir(engineDir()).filePath(QStringLiteral("config/sunshine.conf")));
  const QByteArray text = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  return QString::fromLatin1(QCryptographicHash::hash(controllerDriver().toUtf8() + "\n" + text, QCryptographicHash::Sha256).toHex());
}

bool HostManager::needsRestart() {
  const QString started = settings().value(QStringLiteral("startedWith")).toString();
  return running() && !busy_ && !started.isEmpty() && started != setupHash();
}

void HostManager::removeOldEngine() {
  const QString old = QDir(baseDir()).filePath(QStringLiteral("engine"));
  QDir dir(old);
  if (!dir.exists()) return;
  for (const QString &entry : dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot)) {
    if (entry.compare(QStringLiteral("config"), Qt::CaseInsensitive) == 0) continue;
    QFileInfo info(dir.filePath(entry));
    if (info.isDir()) QDir(info.absoluteFilePath()).removeRecursively();
    else QFile::remove(info.absoluteFilePath());
  }
}

void HostManager::runElevated(const QString &script, std::function<void(int)> done) {
  if (!supported()) {
    if (done) done(1);
    return;
  }
  const QString path = QDir(baseDir()).filePath(QStringLiteral("elevated.ps1"));
  QDir().mkpath(baseDir());
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    if (done) done(1);
    return;
  }
  file.write(QByteArray("\xEF\xBB\xBF") + script.toUtf8());
  file.close();
  auto *process = new QProcess(this);
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QStringLiteral("SOLSTICE_SCRIPT"), path);
  process->setProcessEnvironment(environment);
  connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [this, process, path, done](int code, QProcess::ExitStatus) {
    process->deleteLater();
    QFile::remove(path);
    if (done) done(code);
  });
  const QString command = QStringLiteral(
    "try { $run = Start-Process -Verb RunAs -Wait -PassThru -WindowStyle Hidden -FilePath powershell "
    "-ArgumentList ('-NoProfile -ExecutionPolicy Bypass -File \"' + $env:SOLSTICE_SCRIPT + '\"') } "
    "catch { exit 1223 }; exit $run.ExitCode");
  process->start(QStringLiteral("powershell"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), command});
  QTimer::singleShot(5 * 60 * 1000, process, [process]() {
    if (process->state() != QProcess::NotRunning) process->kill();
  });
}

QString HostManager::firewallScript() const {
  QStringList lines;
  const QString tcpName = quotePs(kFirewallRule + QStringLiteral(" (TCP)"));
  lines << QStringLiteral("Remove-NetFirewallRule -DisplayName %1 -ErrorAction SilentlyContinue").arg(tcpName);
  lines << QStringLiteral("New-NetFirewallRule -DisplayName %1 -Direction Inbound -Action Allow -Protocol TCP -LocalPort 47984,47989,48010 -Profile Private | Out-Null").arg(tcpName);
  const QString udpName = quotePs(kFirewallRule + QStringLiteral(" (UDP)"));
  lines << QStringLiteral("Remove-NetFirewallRule -DisplayName %1 -ErrorAction SilentlyContinue").arg(udpName);
  lines << QStringLiteral("New-NetFirewallRule -DisplayName %1 -Direction Inbound -Action Allow -Protocol UDP -LocalPort 47998-48000,48010 -Profile Private | Out-Null").arg(udpName);
  return lines.join(QLatin1Char('\n'));
}

QString HostManager::installScript(const QString &source, const QString &before, const QString &username, const QString &password) const {
  QString script = QStringLiteral(R"(# Written by Solstice, and run once with administrator rights to set up hosting.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$step = 0
try {
  $source = @SOURCE@
  $before = @BEFORE@
  $target = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) '@FOLDER@'
  $config = Join-Path $target 'config'
  $settings = Join-Path $config 'sunshine.conf'
  $keys = Join-Path $config 'credentials'
  $version = Join-Path $target 'version.txt'

  $step = 1
  if (Get-Service -Name '@NAME@' -ErrorAction SilentlyContinue) {
    Stop-Service -Name '@NAME@' -Force -WarningAction SilentlyContinue
  }
  $folders = "$target\\", "$before\\engine\\"
  function Get-Engine {
    @(Get-Process | Where-Object { $path = $_.Path; $path -and ($folders | Where-Object { $path.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }) })
  }
  Get-Engine | Stop-Process -Force -ErrorAction SilentlyContinue
  for ($i = 0; $i -lt 40 -and (Get-Engine).Count; $i++) { Start-Sleep -Milliseconds 250 }

  $step = 2
  New-Item -ItemType Directory -Force -Path $config | Out-Null
  if (Test-Path -LiteralPath $version) { Remove-Item -LiteralPath $version -Force }
  Get-ChildItem -LiteralPath $source | Where-Object { 'config', 'version.txt' -notcontains $_.Name } |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $target -Recurse -Force }

  $step = 3
  if (-not (Test-Path -LiteralPath $keys)) {
    New-Item -ItemType Directory -Path $keys | Out-Null
    & icacls.exe $keys /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)(F)' '*S-1-5-32-544:(OI)(CI)(F)' | Out-Null
    if ($LASTEXITCODE) { throw 'icacls' }
  }
  $old = Join-Path $before 'engine\\config'
  $state = Join-Path $config 'sunshine_state.json'
  if (-not (Test-Path -LiteralPath $state) -and (Test-Path -LiteralPath (Join-Path $old 'sunshine_state.json'))) {
    if (Test-Path -LiteralPath (Join-Path $old 'credentials')) {
      Get-ChildItem -LiteralPath (Join-Path $old 'credentials') | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $keys -Force }
    }
    foreach ($file in (Join-Path $before 'config\\sunshine.conf'), (Join-Path $old 'apps.json'), (Join-Path $old 'sunshine_state.json')) {
      if (Test-Path -LiteralPath $file) { Copy-Item -LiteralPath $file -Destination $config -Force }
    }
  }
  $lines = @()
  if (Test-Path -LiteralPath $settings) {
    $lines = @([IO.File]::ReadAllLines($settings) | Where-Object { $_.Trim() -and $_ -notmatch '^\s*system_tray\s*=' })
  }
  [IO.File]::WriteAllLines($settings, [string[]]($lines + 'system_tray = disabled'))

  $step = 4
  & (Join-Path $target 'sunshine.exe') $settings --creds @USER@ @PASS@ | Out-Null
  if ($LASTEXITCODE) { throw 'creds' }

  $step = 5
  if (-not (Get-Service -Name '@NAME@' -ErrorAction SilentlyContinue)) {
    New-Service -Name '@NAME@' -DisplayName 'Solstice Host' -StartupType Manual -BinaryPathName ('"' + (Join-Path $target 'tools\\sunshinesvc.exe') + '"') -Description 'Streams games from this PC to a Steam Deck. Solstice starts and stops it.' | Out-Null
  }
  & sc.exe sdset '@NAME@' 'D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWRPWPLOCRRC;;;IU)(A;;CCLCSWLOCRRC;;;SU)' | Out-Null
  if ($LASTEXITCODE) { throw 'sdset' }

  $step = 6
  @FIREWALL@

  Copy-Item -LiteralPath (Join-Path $source 'version.txt') -Destination $version -Force
  exit 0
} catch {
  exit (10 + $step)
}
)");
  script.replace(QStringLiteral("@SOURCE@"), quotePs(source));
  script.replace(QStringLiteral("@BEFORE@"), quotePs(before));
  script.replace(QStringLiteral("@FOLDER@"), kEngineFolder);
  script.replace(QStringLiteral("@NAME@"), kServiceName);
  script.replace(QStringLiteral("@USER@"), quotePs(username));
  script.replace(QStringLiteral("@PASS@"), quotePs(password));
  script.replace(QStringLiteral("@FIREWALL@"), firewallScript());
  return script;
}

void HostManager::install() {
  if (!supported()) {
    emit installFinished(false, QStringLiteral("The host runs on Windows."));
    return;
  }
  const QString source = bundledRoot();
  if (source.isEmpty()) {
    emit installFinished(false, QStringLiteral("This build does not include the host engine."));
    return;
  }
  const Credentials account = ensureCredentials();
  busy_ = true;
  emit changed();
  const QString script = installScript(source, baseDir(), account.username, account.password);
  runElevated(script, [this](int code) {
    busy_ = false;
    cachedStateAt_ = 0;
    if (code == 0) {
      removeOldEngine();
      emit changed();
      emit installFinished(true, QStringLiteral("Hosting is set up on this PC."));
      return;
    }
    const QStringList steps = {QStringLiteral("get ready"), QStringLiteral("stop the engine that was running"),
      QStringLiteral("copy the engine"), QStringLiteral("bring over the games and paired devices"),
      QStringLiteral("set the engine’s account"), QStringLiteral("register the service"), QStringLiteral("open the firewall")};
    QString message;
    if (code == 1223) message = QStringLiteral("Windows did not get your permission. Choose Yes when it asks.");
    else if (code >= 11 && code <= 17) message = QStringLiteral("Setting up hosting failed: could not %1.").arg(steps.value(code - 11));
    else message = QStringLiteral("Setting up hosting failed (error %1).").arg(code);
    errors_.append(message);
    emit changed();
    emit installFinished(false, message);
  });
}

void HostManager::runSc(const QStringList &args, std::function<void(int)> done) {
  auto *process = new QProcess(this);
  connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [process, done](int code, QProcess::ExitStatus) {
    process->deleteLater();
    if (done) done(code);
  });
  process->start(QStringLiteral("sc.exe"), args);
}

void HostManager::finishOperation(bool ok, const QString &message) {
  busy_ = false;
  cachedStateAt_ = 0;
  if (!ok) errors_.append(message);
  emit changed();
  emit operationFinished(ok, message);
}

void HostManager::start() {
  if (!supported()) return;
  if (!installed()) {
    emit operationFinished(false, QStringLiteral("This PC has to be set up first."));
    return;
  }
  if (busy_) return;
  if (running()) {
    emit operationFinished(true, QString());
    return;
  }
  busy_ = true;
  emit changed();
  launchServiceStart();
}

void HostManager::launchServiceStart() {
  runSc({QStringLiteral("start"), kServiceName}, [this](int code) {
    cachedStateAt_ = 0;
    if (code != 0 && code != 1056) {
      finishOperation(false, QStringLiteral("Windows could not start the host engine (error %1).").arg(code));
      return;
    }
    pollStart(QDateTime::currentMSecsSinceEpoch());
  });
}

void HostManager::pollStart(qint64 startedAt) {
  const Answer answer = ask(QStringLiteral("/api/config"), QStringLiteral("GET"), {}, 1000);
  if (answer.ok || answer.unauthorized) {
    QJsonObject stored = settings();
    stored.insert(QStringLiteral("startedWith"), setupHash());
    saveSettings(stored);
    finishOperation(true, QString());
    return;
  }
  if (QDateTime::currentMSecsSinceEpoch() - startedAt > 45000) {
    finishOperation(false, QStringLiteral("The host engine was started, but it does not answer."));
    return;
  }
  QTimer::singleShot(500, this, [this, startedAt]() { pollStart(startedAt); });
}

void HostManager::stop() {
  if (!supported()) return;
  if (busy_) return;
  busy_ = true;
  emit changed();
  launchServiceStop(false);
}

void HostManager::restart() {
  if (!supported() || busy_) return;
  busy_ = true;
  emit changed();
  launchServiceStop(true);
}

void HostManager::launchServiceStop(bool thenStart) {
  runSc({QStringLiteral("stop"), kServiceName}, [this, thenStart](int code) {
    cachedStateAt_ = 0;
    if (code != 0 && code != 1062 && code != 1060) {
      finishOperation(false, QStringLiteral("Windows could not stop the host engine (error %1).").arg(code));
      return;
    }
    pollStop(QDateTime::currentMSecsSinceEpoch(), thenStart);
  });
}

void HostManager::pollStop(qint64 startedAt, bool thenStart) {
  cachedStateAt_ = 0;
  if (serviceState() != QLatin1String("running")) {
    if (thenStart) launchServiceStart();
    else finishOperation(true, QString());
    return;
  }
  if (QDateTime::currentMSecsSinceEpoch() - startedAt > 40000) {
    finishOperation(false, QStringLiteral("The host engine is still stopping."));
    return;
  }
  QTimer::singleShot(250, this, [this, startedAt, thenStart]() { pollStop(startedAt, thenStart); });
}

bool HostManager::firewallOpen() {
  if (!supported()) return false;
  QProcess process;
  process.start(QStringLiteral("netsh"), {QStringLiteral("advfirewall"), QStringLiteral("firewall"), QStringLiteral("show"),
                                          QStringLiteral("rule"), QStringLiteral("name=%1 (TCP)").arg(kFirewallRule)});
  return process.waitForFinished(3000) && process.exitCode() == 0
    && QString::fromUtf8(process.readAllStandardOutput()).contains(QStringLiteral("%1 (TCP)").arg(kFirewallRule));
}

void HostManager::openFirewall() {
  if (!supported()) return;
  const QString script = QStringLiteral("$ErrorActionPreference = 'Stop'\ntry {\n  %1\n  exit 0\n} catch {\n  exit 19\n}\n").arg(firewallScript());
  runElevated(script, [this](int code) {
    cachedStateAt_ = 0;
    emit changed();
    emit operationFinished(code == 0, code == 0 ? QString() : QStringLiteral("Opening the firewall failed (error %1).").arg(code));
  });
}

bool HostManager::startAtLogin() const {
  const QJsonObject stored = settings();
  return stored.contains(QStringLiteral("startAtLogin")) ? stored.value(QStringLiteral("startAtLogin")).toBool(true) : true;
}

void HostManager::setStartAtLogin(bool enabled) {
  QJsonObject stored = settings();
  stored.insert(QStringLiteral("startAtLogin"), enabled);
  saveSettings(stored);
#ifdef Q_OS_WIN
  QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"), QSettings::NativeFormat);
  if (enabled) run.setValue(QStringLiteral("Solstice"), QStringLiteral("\"%1\" --hidden").arg(QCoreApplication::applicationFilePath()));
  else run.remove(QStringLiteral("Solstice"));
#endif
  emit changed();
}

HostOptions HostManager::options() {
  HostOptions out;
  const QString stored = configValue(QStringLiteral("gamepad"));
  const QString driver = controllerDriver();
  out.gamepads = driver == QLatin1String("virtualhid")
    ? QStringList{QStringLiteral("auto"), QStringLiteral("x360"), QStringLiteral("ds4"), QStringLiteral("xone"), QStringLiteral("xseries"), QStringLiteral("ds5"), QStringLiteral("switch"), QStringLiteral("generic")}
    : QStringList{QStringLiteral("auto"), QStringLiteral("x360"), QStringLiteral("ds4")};
  out.gamepad = out.gamepads.contains(stored) ? stored : QStringLiteral("auto");
  const QString screen = configValue(QStringLiteral("dd_configuration_option"));
  out.matchScreen = !screen.isEmpty() && screen != QLatin1String("disabled");
  return out;
}

bool HostManager::setOptions(bool matchScreen, const QString &gamepad, QString *message) {
  QJsonObject lines;
  lines.insert(QStringLiteral("dd_configuration_option"), matchScreen ? QStringLiteral("verify_only") : QStringLiteral("disabled"));
  lines.insert(QStringLiteral("dd_config_revert_on_disconnect"), QStringLiteral("enabled"));
  lines.insert(QStringLiteral("gamepad"), gamepad);
  if (!changeConfig(lines, message)) return false;
  if (needsRestart() && !streaming()) restart();
  return true;
}

bool HostManager::engineCanChangeGames(bool streamingNow) {
  if (running() && streamingNow) return false;
  return true;
}

QList<HostDevice> HostManager::pairedClients() {
  QList<HostDevice> out;
  QFile file(QDir(engineDir()).filePath(QStringLiteral("config/sunshine_state.json")));
  if (!file.open(QIODevice::ReadOnly)) return out;
  const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("root")).toObject();
  for (const QJsonValue &value : root.value(QStringLiteral("named_devices")).toArray()) {
    const QJsonObject device = value.toObject();
    HostDevice item;
    item.uuid = device.value(QStringLiteral("uuid")).toString();
    item.name = device.value(QStringLiteral("name")).toString();
    if (item.name.isEmpty()) item.name = item.uuid.isEmpty() ? QStringLiteral("Unknown device") : item.uuid;
    item.address.clear();
    out.push_back(item);
  }
  return out;
}

QList<HostPending> HostManager::pendingPairings(QString *message) {
  QList<HostPending> out;
  if (!supported() || !installed()) {
    if (message) *message = QStringLiteral("The host is not running.");
    return out;
  }
  const Answer answer = ask(QStringLiteral("/api/pin"), QStringLiteral("GET"));
  if (!answer.ok) {
    if (message) *message = answer.message;
    return out;
  }
  for (const QJsonValue &value : answer.data.object().value(QStringLiteral("pairings")).toArray()) {
    const QJsonObject entry = value.toObject();
    if (entry.value(QStringLiteral("id")).toString().isEmpty()) continue;
    HostPending pending;
    pending.id = entry.value(QStringLiteral("id")).toString();
    pending.name = entry.value(QStringLiteral("name")).toString().trimmed();
    if (pending.name.isEmpty()) pending.name = QStringLiteral("Unknown device");
    pending.address = entry.value(QStringLiteral("address")).toString();
    pending.pin = entry.value(QStringLiteral("pin")).toString();
    out.push_back(pending);
  }
  return out;
}

bool HostManager::approvePairing(const QString &id, const QString &pin, const QString &name, bool trust, QString *message) {
  QString pairMessage;
  QList<HostPending> pending = pendingPairings(&pairMessage);
  QString address;
  QString requestName;
  for (const HostPending &entry : pending) {
    if (entry.id == id) {
      address = entry.address;
      requestName = entry.name;
      break;
    }
  }
  const QJsonObject body{{QStringLiteral("pairing_id"), id}, {QStringLiteral("pin"), pin}, {QStringLiteral("name"), name}};
  const Answer answer = ask(QStringLiteral("/api/pin"), QStringLiteral("POST"), body, 20000);
  if (!answer.ok) {
    if (message) *message = answer.message;
    return false;
  }
  if (!answer.data.object().value(QStringLiteral("status")).toBool()) {
    if (message) *message = QStringLiteral("The PIN did not match, or the Deck gave up waiting.");
    return false;
  }
  if (trust && !address.isEmpty()) trustDevice(name.isEmpty() ? requestName : name, address);
  return true;
}

bool HostManager::cancelPairing(const QString &id, QString *message) {
  const Answer answer = ask(QStringLiteral("/api/pin"), QStringLiteral("DELETE"), QJsonObject{{QStringLiteral("pairing_id"), id}});
  if (!answer.ok && message) *message = answer.message;
  return answer.ok;
}

bool HostManager::unpairClient(const QString &uuid, QString *message) {
  if (!supported()) {
    if (message) *message = QStringLiteral("The host runs on Windows.");
    return false;
  }
  if (!installed()) {
    if (message) *message = QStringLiteral("The host engine is not installed yet.");
    return false;
  }
  const Answer answer = ask(QStringLiteral("/api/clients/unpair"), QStringLiteral("POST"), QJsonObject{{QStringLiteral("uuid"), uuid}});
  if (!answer.ok && message) *message = answer.message;
  return answer.ok;
}

QList<HostDevice> HostManager::trustedDevices() const {
  QList<HostDevice> out;
  for (const QJsonValue &value : settings().value(QStringLiteral("trusted")).toArray()) {
    const QJsonObject entry = value.toObject();
    const QString address = entry.value(QStringLiteral("address")).toString();
    if (address.isEmpty()) continue;
    out.push_back(HostDevice{QString(), entry.value(QStringLiteral("name")).toString(address), address});
  }
  return out;
}

void HostManager::trustDevice(const QString &name, const QString &address) {
  if (address.isEmpty()) return;
  QJsonArray kept;
  for (const QJsonValue &value : settings().value(QStringLiteral("trusted")).toArray()) {
    const QJsonObject entry = value.toObject();
    if (entry.value(QStringLiteral("address")).toString() != address) kept.append(entry);
  }
  kept.append(QJsonObject{{QStringLiteral("name"), name.isEmpty() ? address : name}, {QStringLiteral("address"), address}});
  QJsonObject stored = settings();
  stored.insert(QStringLiteral("trusted"), kept);
  saveSettings(stored);
}

void HostManager::untrustDevice(const QString &address) {
  QJsonArray kept;
  for (const QJsonValue &value : settings().value(QStringLiteral("trusted")).toArray()) {
    const QJsonObject entry = value.toObject();
    if (entry.value(QStringLiteral("address")).toString() != address) kept.append(entry);
  }
  QJsonObject stored = settings();
  stored.insert(QStringLiteral("trusted"), kept);
  saveSettings(stored);
}

QList<HostApp> HostManager::offers() {
  QList<HostApp> out;
  QFile file(QDir(engineDir()).filePath(QStringLiteral("config/apps.json")));
  if (!file.open(QIODevice::ReadOnly)) return out;
  const QJsonArray apps = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("apps")).toArray();
  for (int i = 0; i < apps.size(); ++i) {
    const QJsonObject entry = apps.at(i).toObject();
    const QString name = plainValue(entry.value(QStringLiteral("name")).toString()).trimmed();
    if (name.isEmpty()) continue;
    HostApp app;
    app.name = name;
    app.id = entry.value(QStringLiteral("solstice-id")).toString();
    app.index = i;
    const QString image = plainValue(entry.value(QStringLiteral("image-path")).toString());
    const QStringList candidates{QDir(engineDir()).filePath(QStringLiteral("assets/") + image), image};
    for (const QString &candidate : candidates) {
      if (!candidate.isEmpty() && QFileInfo::exists(candidate)) { app.art = QFileInfo(candidate).absoluteFilePath(); break; }
    }
    out.push_back(app);
  }
  return out;
}

bool HostManager::removeGame(const QString &id, QString *message) {
  if (id.isEmpty()) {
    if (message) *message = QStringLiteral("Only games Solstice added can be removed here.");
    return false;
  }
  if (running() && streaming()) {
    if (message) *message = QStringLiteral("A Deck is streaming, and changing the games would end that. Try again afterwards.");
    return false;
  }
  QFile file(QDir(engineDir()).filePath(QStringLiteral("config/apps.json")));
  if (!file.open(QIODevice::ReadOnly)) {
    if (message) *message = QStringLiteral("The list of games cannot be read.");
    return false;
  }
  const QJsonObject parsed = QJsonDocument::fromJson(file.readAll()).object();
  const QJsonArray apps = parsed.value(QStringLiteral("apps")).toArray();
  int index = -1;
  for (int i = 0; i < apps.size(); ++i) {
    if (apps.at(i).toObject().value(QStringLiteral("solstice-id")).toString() == id) { index = i; break; }
  }
  if (index < 0) return true;
  const Answer answer = ask(QStringLiteral("/api/apps/%1").arg(index), QStringLiteral("DELETE"));
  if (!answer.ok && message) *message = answer.message;
  return answer.ok;
}

bool HostManager::addProgram(const QString &file, QString *message) {
  const QFileInfo info(file);
  if (!info.exists()) {
    if (message) *message = QStringLiteral("That program could not be read.");
    return false;
  }
  if (running() && streaming()) {
    if (message) *message = QStringLiteral("A Deck is streaming, and changing the games would end that. Try again afterwards.");
    return false;
  }
  const QString name = info.completeBaseName();
  const QJsonObject body{
    {QStringLiteral("index"), -1},
    {QStringLiteral("name"), escapeValue(name)},
    {QStringLiteral("cmd"), escapeValue(info.absoluteFilePath())},
    {QStringLiteral("working-dir"), escapeValue(info.absolutePath())},
    {QStringLiteral("solstice-id"), QStringLiteral("program:") + info.fileName()},
  };
  const Answer answer = ask(QStringLiteral("/api/apps"), QStringLiteral("POST"), body, 20000);
  if (!answer.ok && message) *message = answer.message;
  return answer.ok;
}
