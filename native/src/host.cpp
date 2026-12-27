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
#include <QMetaType>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QSslConfiguration>
#include <QSslError>
#include <QSslSocket>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <cstring>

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

QString readTextFile(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return QString();
  QByteArray data = file.readAll();
  if (data.size() >= 2 && static_cast<uchar>(data.at(0)) == 0xff && static_cast<uchar>(data.at(1)) == 0xfe) {
    const int units = (data.size() - 2) / 2;
    QVector<char16_t> text(units);
    std::memcpy(text.data(), data.constData() + 2, static_cast<size_t>(units) * sizeof(char16_t));
    return QString::fromUtf16(reinterpret_cast<const char16_t *>(text.constData()), units);
  }
  if (data.startsWith("\xEF\xBB\xBF")) data.remove(0, 3);
  return QString::fromUtf8(data);
}

class VdfParser {
public:
  explicit VdfParser(const QString &text) : text_(text) {}
  QVariantMap parse() {
    QVariantMap root;
    while (at_ < text_.size()) {
      skipSpace();
      if (at_ >= text_.size()) break;
      QString key;
      if (!readQuoted(&key)) { ++at_; continue; }
      skipSpace();
      if (at_ < text_.size() && text_.at(at_) == QLatin1Char('{')) {
        ++at_;
        root.insert(key.toLower(), parseBlock());
      } else {
        QString value;
        if (readQuoted(&value)) root.insert(key.toLower(), value);
      }
    }
    return root;
  }
private:
  void skipSpace() { while (at_ < text_.size() && text_.at(at_).isSpace()) ++at_; }
  bool readQuoted(QString *out) {
    skipSpace();
    if (at_ >= text_.size() || text_.at(at_) != QLatin1Char('"')) return false;
    ++at_;
    QString value;
    while (at_ < text_.size()) {
      QChar c = text_.at(at_++);
      if (c == QLatin1Char('"')) break;
      if (c == QLatin1Char('\\') && at_ < text_.size()) value.append(text_.at(at_++));
      else value.append(c);
    }
    *out = value;
    return true;
  }
  QVariantMap parseBlock() {
    QVariantMap map;
    while (at_ < text_.size()) {
      skipSpace();
      if (at_ >= text_.size()) break;
      if (text_.at(at_) == QLatin1Char('}')) { ++at_; break; }
      QString key;
      if (!readQuoted(&key)) { ++at_; continue; }
      skipSpace();
      if (at_ < text_.size() && text_.at(at_) == QLatin1Char('{')) {
        ++at_;
        map.insert(key.toLower(), parseBlock());
      } else {
        QString value;
        if (readQuoted(&value)) map.insert(key.toLower(), value);
      }
    }
    return map;
  }
  const QString &text_;
  int at_ = 0;
};

QVariantMap parseVdf(const QString &text) {
  return VdfParser(text).parse();
}

QJsonArray arrayValue(const QJsonValue &value) {
  if (value.isArray()) return value.toArray();
  if (value.isObject()) return QJsonArray{value};
  return {};
}

QStringList stringList(const QJsonValue &value) {
  QStringList out;
  for (const QJsonValue &entry : arrayValue(value)) if (entry.isString()) out.push_back(entry.toString());
  return out;
}

QString normalizedPath(QString path) {
  path = QDir::cleanPath(path);
  path.replace(QLatin1Char('\\'), QLatin1Char('/'));
  return path;
}

bool pathInside(const QString &child, const QString &parent) {
  if (child.isEmpty() || parent.isEmpty()) return false;
  QString c = normalizedPath(child).toLower();
  QString p = normalizedPath(parent).toLower();
  if (!p.endsWith(QLatin1Char('/'))) p.append(QLatin1Char('/'));
  return c.startsWith(p);
}

bool isFile(const QString &path) { return !path.isEmpty() && QFileInfo(path).isFile(); }
bool isDir(const QString &path) { return !path.isEmpty() && QFileInfo(path).isDir(); }

bool helperProgram(const QString &name) {
  static const QRegularExpression re(QStringLiteral(
    "^(unins.*|.*uninst.*|.*setup.*|.*install(er)?|.*redist.*|dxwebsetup|dotnet.*|ndp\\d.*|oalinst|physx.*|ue\\w*prereq.*|"
    "crash|.*crash[\\s_-]?(handler|report|pad|send|dump|upload|client|monitor|catch).*|bugsplat.*|.*report(er)?|sendrpt|"
    ".*anticheat.*|(be)?service.*|touchup|cleanup|activation.*|7z.*|unrar|ffmpeg|ffprobe|python\\w*|quicksfv|"
    "notification_helper|cef\\w*|.*helper|.*updat(e|er)|.*patcher|.*config(uration|urator)?|.*settings?|.*server|.*editor|"
    ".*benchmark|language\\w*|register|vc_?redist.*|nw|node|elevate|oggenc.*|lame|tool\\w*|convert\\w*|test(s|er)?)$"),
    QRegularExpression::CaseInsensitiveOption);
  return re.match(name).hasMatch();
}

bool otherProgram(const QString &file) {
  static const QRegularExpression re(QStringLiteral(
    "^(steam|steam(service|webhelper|errorreporter\\w*|link)|epicgameslauncher|epiconlineservices\\w*|galaxyclient|gog ?galaxy|"
    "battle\\.net.*|blizzard.*|eadesktop|ea(app|launcher|connect\\w*)|origin|upc|uplay\\w*|ubisoft\\w*|socialclub\\w*|"
    "riotclient\\w*|amazon games.*|itch|playnite.*|heroic|launchbox|bigbox|gamejolt\\w*|humble ?app|xbox\\w*|gamebar\\w*|"
    "wemod|overwolf\\w*|curseforge|modorganizer|vortex|nexusmods?\\w*|solstice|sunshine\\w*|moonlight|parsec\\w*|"
    "virtualdesktop.*|alvr\\w*|vrmonitor|obs(32|64)?|streamlabs.*|medal(encoder)?|discord\\w*|teamspeak\\w*|ts3client\\w*|"
    "teams|ms-teams|zoom|skype|slack|telegram|whatsapp|signal|chrome\\w*|msedge\\w*|firefox|opera(_\\w+)?|brave|vivaldi|"
    "chromium|spotify|vlc|mpc-\\w+|itunes|kodi|plex( .*|htpc|mediaplayer)?|rtss\\w*|msiafterburner|nvidia.*|nvcp\\w*|"
    "geforce\\w*|radeon\\w*|amd\\w*|razer.*|lghub\\w*|icue|steelseries.*|armoury.*|ds4windows|x360ce\\w*|rewasd\\w*|"
    "joytokey|antimicrox?|xoutput|3dmark.*|furmark\\w*|wallpaper(32|64)|cpuz.*|gpu-z.*|unity|unity hub|"
    "unreal(editor|engine|versionselector|cefsubprocess|pak|frontend|insights)\\w*|ue4editor|godot.*|gamemaker.*|"
    "rpg(maker|mv|mz|vxace).*|blender\\w*|maya|3dsmax|photoshop|gimp.*|krita|code|devenv|notepad\\+*|java\\w*|"
    "powershell.*|pwsh|cmd|explorer|rundll32|msiexec|wscript|mmc|git.*|bash|docker.*|cheatengine.*|reshade.*|dgvoodoo\\w*)\\.exe$"),
    QRegularExpression::CaseInsensitiveOption);
  return re.match(file).hasMatch();
}

QString executableName(const QString &path) { return QFileInfo(path).fileName(); }

QString steamCover(const QString &root, const QString &id) {
  const QString cache = QDir(root).filePath(QStringLiteral("appcache/librarycache"));
  const QStringList candidates{
    QDir(cache).filePath(id + QStringLiteral("/library_600x900.jpg")),
    QDir(cache).filePath(id + QStringLiteral("/library_capsule.jpg")),
    QDir(cache).filePath(id + QStringLiteral("_library_600x900.jpg")),
    QDir(cache).filePath(id + QStringLiteral("_library_capsule.jpg")),
  };
  for (const QString &candidate : candidates) if (isFile(candidate)) return normalizedPath(candidate);
  QDir own(QDir(cache).filePath(id));
  if (own.exists()) {
    for (const QString &entry : own.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      for (const QString &name : {QStringLiteral("library_600x900.jpg"), QStringLiteral("library_capsule.jpg")}) {
        const QString candidate = own.filePath(entry + QLatin1Char('/') + name);
        if (isFile(candidate)) return normalizedPath(candidate);
      }
    }
  }
  return QString();
}

QString uniqueAppName(const QString &wanted, const QString &source, const QJsonArray &existing) {
  QStringList names;
  for (const QJsonValue &value : existing) names.push_back(plainValue(value.toObject().value(QStringLiteral("name")).toString()).trimmed().toLower());
  if (!names.contains(wanted.trimmed().toLower())) return wanted;
  QString name = QStringLiteral("%1 (%2)").arg(wanted, source);
  for (int n = 2; names.contains(name.toLower()); ++n) name = QStringLiteral("%1 (%2 %3)").arg(wanted, source).arg(n);
  return name;
}

QString scanScriptText() {
  return QString::fromUtf8(R"PS($ErrorActionPreference = 'SilentlyContinue'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false
function Read-Uninstall([string]$root) {
  $out = @()
  if (-not (Test-Path -LiteralPath $root)) { return ,$out }
  foreach ($key in @(Get-ChildItem -LiteralPath $root -ErrorAction SilentlyContinue)) {
    $item = Get-ItemProperty -LiteralPath $key.PSPath -ErrorAction SilentlyContinue
    if ($item -and $item.DisplayName) {
      $out += [pscustomobject]@{
        name = [string]$item.DisplayName
        dir = [string]$item.InstallLocation
        publisher = [string]$item.Publisher
        uninstall = [string]$item.UninstallString
        icon = [string]$item.DisplayIcon
      }
    }
  }
  return $out
}
$gog = @()
if (Test-Path 'HKLM:\SOFTWARE\WOW6432Node\GOG.com\Games') {
  foreach ($key in @(Get-ChildItem 'HKLM:\SOFTWARE\WOW6432Node\GOG.com\Games')) {
    $e = Get-ItemProperty -LiteralPath $key.PSPath
    $gog += [pscustomobject]@{ id = $key.PSChildName; name = [string]$e.gameName; exe = [string]$e.exe; dir = [string]$e.workingDir; params = [string]$e.launchParam; dependsOn = [string]$e.dependsOn }
  }
}
$ubisoft = @()
if (Test-Path 'HKLM:\SOFTWARE\WOW6432Node\Ubisoft\Launcher\Installs') {
  foreach ($key in @(Get-ChildItem 'HKLM:\SOFTWARE\WOW6432Node\Ubisoft\Launcher\Installs')) {
    $id = $key.PSChildName
    $dir = [string](Get-ItemProperty -LiteralPath $key.PSPath).InstallDir
    $un = Get-ItemProperty -LiteralPath ('HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Uplay Install ' + $id)
    $name = [string]$un.DisplayName
    if (-not $name) { $name = Split-Path -Path $dir -Leaf }
    $ubisoft += [pscustomobject]@{ id = $id; name = $name; dir = $dir }
  }
}
$xbox = @()
foreach ($package in @(Get-AppxPackage -ErrorAction SilentlyContinue | Where-Object { $_.InstallLocation -and -not $_.IsFramework -and $_.Name -notmatch '^Microsoft\.(Xbox|Gaming)' })) {
  $config = Test-Path -LiteralPath (Join-Path $package.InstallLocation 'MicrosoftGame.config')
  $live = $false
  if (-not $config -and $package.SignatureKind -eq 'Store') {
    $live = (Select-String -LiteralPath (Join-Path $package.InstallLocation 'AppxManifest.xml') -Pattern 'ms-xbl-[0-9a-f]{8}' -Quiet)
  }
  if (-not ($config -or $live)) { continue }
  $family = $package.PackageFamilyName
  $app = @(Get-StartApps | Where-Object { $_.AppID -like ($family + '!*') })[0]
  if (-not $app) { continue }
  $logo = ''
  if ($config) {
    $visuals = ([xml](Get-Content -LiteralPath (Join-Path $package.InstallLocation 'MicrosoftGame.config') -Raw -Encoding UTF8)).Game.ShellVisuals
    $candidates = @(@($visuals.Square480x480Logo, $visuals.Square150x150Logo, $visuals.StoreLogo) | Where-Object { $_ })
    if ($candidates.Count -gt 0) { $logo = Join-Path $package.InstallLocation $candidates[0] }
  }
  $xbox += [pscustomobject]@{ id = $family; name = [string]$app.Name; app = [string]$app.AppID; dir = $package.InstallLocation; logo = $logo; old = (-not $config) }
}
$installed = @()
$installed += @(Read-Uninstall 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall')
$installed += @(Read-Uninstall 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall')
$installed += @(Read-Uninstall 'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall')
$played = @()
if (Test-Path 'HKCU:\System\GameConfigStore\Children') {
  foreach ($key in @(Get-ChildItem 'HKCU:\System\GameConfigStore\Children')) {
    $exe = [string](Get-ItemProperty -LiteralPath $key.PSPath).MatchedExeFullPath
    if ($exe) { $played += $exe }
  }
}
$links = @()
$shell = New-Object -ComObject WScript.Shell
$folders = @("$env:APPDATA\Microsoft\Windows\Start Menu\Programs", "$env:ProgramData\Microsoft\Windows\Start Menu\Programs", "$env:USERPROFILE\Desktop", "$env:PUBLIC\Desktop")
foreach ($folder in $folders) {
  if (-not (Test-Path -LiteralPath $folder)) { continue }
  foreach ($entry in @(Get-ChildItem -LiteralPath $folder -Filter *.lnk -Recurse -ErrorAction SilentlyContinue)) {
    $shortcut = $shell.CreateShortcut($entry.FullName)
    if ($shortcut.TargetPath) {
      $links += [pscustomobject]@{ name = $entry.BaseName; target = [string]$shortcut.TargetPath; args = [string]$shortcut.Arguments; cwd = [string]$shortcut.WorkingDirectory; link = $entry.FullName }
    }
  }
}
[pscustomobject]@{
  steam = [string](Get-ItemProperty 'HKCU:\Software\Valve\Steam').SteamPath
  gog = $gog
  ubisoft = $ubisoft
  xbox = $xbox
  installed = $installed
  played = $played
  links = $links
} | ConvertTo-Json -Depth 5 -Compress
)PS");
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
  QString clean = normalizedPath(folder);
  if (!QRegularExpression(QStringLiteral("^[A-Za-z]:/")).match(clean).hasMatch()) return QString();
  const QStringList parts = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
  if (parts.size() < 3 || clean.contains(QLatin1Char('"'))) return QString();
  const QString script = QDir(baseDir()).filePath(QStringLiteral("config/close-game.ps1"));
  QDir().mkpath(QFileInfo(script).absolutePath());
  QFile file(script);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QString();
  const QString content = QString::fromLatin1(R"PS(# Written by Solstice. The engine runs this when a Deck quits a game.
param([Parameter(Mandatory = $true)][string]$Folder)
$ErrorActionPreference = 'SilentlyContinue'
$inside = $Folder.TrimEnd('\') + '\'
function Get-Running {
  @(Get-Process | Where-Object { $_.Path -and $_.Path.StartsWith($inside, [StringComparison]::OrdinalIgnoreCase) })
}
$left = @(Get-Running)
foreach ($process in $left) { [void]$process.CloseMainWindow() }
for ($i = 0; $i -lt 16 -and $left.Count; $i++) {
  Start-Sleep -Milliseconds 500
  $left = @(Get-Running)
}
$left | Stop-Process -Force
exit 0
)PS");
  file.write(QByteArray("\xEF\xBB\xBF") + content.toUtf8());
  file.close();
  const QString windowsFolder = QString(clean).replace(QLatin1Char('/'), QLatin1Char('\\'));
  return QStringLiteral("powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"%1\" \"%2\"")
    .arg(QDir::toNativeSeparators(script), windowsFolder);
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
  HostGame game;
  game.id = QStringLiteral("program:") + info.fileName();
  game.name = info.completeBaseName();
  game.source = QStringLiteral("program");
  game.cmd = QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(info.absoluteFilePath()));
  game.dir = QDir::toNativeSeparators(info.absolutePath());
  game.folder = game.dir;
  return addGame(game, message);
}

QString HostManager::appsPath() const {
  return QDir(engineDir()).filePath(QStringLiteral("config/apps.json"));
}

namespace {
QJsonArray appsFromFile(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("apps")).toArray();
}

QString entryCommand(const QJsonObject &entry) {
  QJsonArray detached = entry.value(QStringLiteral("detached")).toArray();
  if (!detached.isEmpty()) return plainValue(detached.at(0).toString());
  return plainValue(entry.value(QStringLiteral("cmd")).toString());
}
} // namespace

bool HostManager::offered(const HostGame &game) const {
  for (const QJsonValue &value : appsFromFile(appsPath())) {
    const QJsonObject entry = value.toObject();
    if (!game.id.isEmpty() && entry.value(QStringLiteral("solstice-id")).toString() == game.id) return true;
    const QString wanted = game.detached.isEmpty() ? game.cmd : game.detached;
    if (!wanted.isEmpty() && entryCommand(entry).compare(wanted, Qt::CaseInsensitive) == 0) return true;
  }
  return false;
}

bool HostManager::addGame(const HostGame &game, QString *message) {
  if (running() && streaming()) {
    if (message) *message = QStringLiteral("A Deck is streaming, and changing the games would end that. Try again afterwards.");
    return false;
  }
  if (game.name.trimmed().isEmpty()) {
    if (message) *message = QStringLiteral("That game has no name.");
    return false;
  }
  const QJsonArray existing = appsFromFile(appsPath());
  for (const QJsonValue &value : existing) {
    const QJsonObject entry = value.toObject();
    if (!game.id.isEmpty() && entry.value(QStringLiteral("solstice-id")).toString() == game.id) {
      if (message) *message = QStringLiteral("%1 is on offer already.").arg(game.name);
      return false;
    }
  }
  const QString name = uniqueAppName(game.name.trimmed(), game.source.isEmpty() ? QStringLiteral("PC") : game.source, existing);
  QJsonObject body{
    {QStringLiteral("name"), escapeValue(name)},
    {QStringLiteral("solstice-id"), game.id},
  };
  if (!game.cmd.isEmpty()) body.insert(QStringLiteral("cmd"), escapeValue(game.cmd));
  if (!game.detached.isEmpty()) {
    QJsonArray detached;
    detached.append(escapeValue(game.detached));
    body.insert(QStringLiteral("detached"), detached);
  }
  if (!game.dir.isEmpty()) body.insert(QStringLiteral("working-dir"), escapeValue(game.dir));
  if (!game.cover.isEmpty() && isFile(game.cover)) body.insert(QStringLiteral("image-path"), escapeValue(game.cover));
  const QString close = closeCommand(game.folder.isEmpty() ? game.dir : game.folder);
  if (!close.isEmpty()) {
    QJsonArray prep;
    prep.append(QJsonObject{{QStringLiteral("do"), QString()}, {QStringLiteral("undo"), escapeValue(close)},
                            {QStringLiteral("elevated"), false}});
    body.insert(QStringLiteral("prep-cmd"), prep);
  }
  const Answer answer = ask(QStringLiteral("/api/apps"), QStringLiteral("POST"), body, 20000);
  if (!answer.ok) {
    if (message) *message = answer.message;
    return false;
  }
  return true;
}

bool HostManager::offerGame(const HostGame &game, QString *message) {
  const bool ok = addGame(game, message);
  if (ok) {
    for (HostGame &entry : scannedGames_) if (entry.id == game.id) entry.added = true;
    emit changed();
  }
  return ok;
}

void HostManager::scanGames() {
  if (!supported() || scanBusy_) return;
  scanBusy_ = true;
  scannedGames_.clear();
  scanErrors_.clear();
  emit changed();
  scanScriptPath_ = QDir(baseDir()).filePath(QStringLiteral("scan-games.ps1"));
  QDir().mkpath(QFileInfo(scanScriptPath_).absolutePath());
  QFile script(scanScriptPath_);
  if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    scanBusy_ = false;
    scanErrors_.append(QStringLiteral("Solstice could not write its game lookup script."));
    emit gamesScanned();
    emit changed();
    return;
  }
  script.write(QByteArray("\xEF\xBB\xBF") + scanScriptText().toUtf8());
  script.close();
  auto *process = new QProcess(this);
  scanProc_ = process;
  connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    if (scanProc_ == process) scanProc_ = nullptr;
    scanBusy_ = false;
    QFile::remove(scanScriptPath_);
    scanErrors_.append(QStringLiteral("Windows PowerShell could not be started."));
    process->deleteLater();
    emit gamesScanned();
    emit changed();
  });
  connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this, process](int code, QProcess::ExitStatus status) {
    if (scanProc_ != process) return;
    scanProc_ = nullptr;
    const QByteArray out = process->readAllStandardOutput();
    const QString err = QString::fromUtf8(process->readAllStandardError()).trimmed();
    process->deleteLater();
    QFile::remove(scanScriptPath_);
    scanBusy_ = false;
    if (status != QProcess::NormalExit || !out.trimmed().startsWith('{')) {
      scanErrors_.append(QStringLiteral("Windows did not answer about the games on this PC."));
      if (code != 0 && !err.isEmpty()) scanErrors_.append(err.left(300));
    } else {
      parseGames(out);
    }
    emit gamesScanned();
    emit changed();
  });
  process->start(QStringLiteral("powershell"),
                 {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-ExecutionPolicy"),
                  QStringLiteral("Bypass"), QStringLiteral("-File"), scanScriptPath_});
  QTimer::singleShot(90000, process, [process]() {
    if (process->state() != QProcess::NotRunning) process->kill();
  });
}

void HostManager::parseGames(const QByteArray &raw) {
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(raw, &parseError);
  if (!document.isObject()) {
    scanErrors_.append(QStringLiteral("Windows gave no readable answer about the games on this PC."));
    return;
  }
  const QJsonObject root = document.object();
  const QJsonArray existing = appsFromFile(appsPath());
  QList<HostGame> games;
  QSet<QString> ids;
  QSet<QString> seenExecutables;

  auto isOffered = [&](const HostGame &game) {
    const QString wanted = game.detached.isEmpty() ? game.cmd : game.detached;
    for (const QJsonValue &value : existing) {
      const QJsonObject entry = value.toObject();
      if (!game.id.isEmpty() && entry.value(QStringLiteral("solstice-id")).toString() == game.id) return true;
      if (!wanted.isEmpty() && entryCommand(entry).compare(wanted, Qt::CaseInsensitive) == 0) return true;
    }
    return false;
  };
  auto add = [&](HostGame game) {
    game.name = game.name.simplified();
    if (game.name.isEmpty() || game.id.isEmpty() || ids.contains(game.id)) return;
    ids.insert(game.id);
    game.folder = normalizedPath(game.folder);
    game.dir = normalizedPath(game.dir);
    game.cover = normalizedPath(game.cover);
    game.added = isOffered(game);
    games.push_back(game);
  };

  // Steam: each library's installed app manifests and the portrait art Steam keeps.
  QString steamRoot = root.value(QStringLiteral("steam")).toString();
  if (steamRoot.isEmpty()) {
    steamRoot = QDir(qEnvironmentVariable("ProgramFiles(x86)", QStringLiteral("C:/Program Files (x86)"))).filePath(QStringLiteral("Steam"));
  }
  QStringList libraries;
  auto addLibrary = [&](const QString &path) {
    const QString clean = normalizedPath(path);
    if (clean.isEmpty()) return;
    for (const QString &known : libraries) if (known.compare(clean, Qt::CaseInsensitive) == 0) return;
    libraries.push_back(clean);
  };
  addLibrary(steamRoot);
  const QVariantMap libraryFolders = parseVdf(readTextFile(QDir(steamRoot).filePath(QStringLiteral("steamapps/libraryfolders.vdf"))))
                                       .value(QStringLiteral("libraryfolders")).toMap();
  for (auto it = libraryFolders.begin(); it != libraryFolders.end(); ++it) {
    const QString path = it.value().typeId() == QMetaType::QVariantMap
      ? it.value().toMap().value(QStringLiteral("path")).toString() : it.value().toString();
    addLibrary(path);
  }
  for (const QString &library : libraries) {
    QDir appsDir(QDir(library).filePath(QStringLiteral("steamapps")));
    for (const QFileInfo &manifest : appsDir.entryInfoList({QStringLiteral("appmanifest_*.acf")}, QDir::Files)) {
      const QVariantMap app = parseVdf(readTextFile(manifest.absoluteFilePath())).value(QStringLiteral("appstate")).toMap();
      const QString appId = app.value(QStringLiteral("appid")).toString().trimmed();
      if (!QRegularExpression(QStringLiteral("^\\d+$")).match(appId).hasMatch()) continue;
      if (!(app.value(QStringLiteral("stateflags")).toString().toInt() & 4) || appId == QLatin1String("228980")) continue;
      const QString name = app.value(QStringLiteral("name")).toString();
      if (name.trimmed().isEmpty()) continue;
      HostGame game;
      game.id = QStringLiteral("steam:") + appId;
      game.source = QStringLiteral("Steam");
      game.name = name;
      game.detached = QStringLiteral("steam://rungameid/") + appId;
      const QString installDir = app.value(QStringLiteral("installdir")).toString();
      if (!installDir.isEmpty()) game.folder = appsDir.filePath(QStringLiteral("common/") + installDir);
      game.dir = game.folder;
      game.cover = steamCover(steamRoot, appId);
      add(game);
    }
  }

  // Epic Games: one manifest per installed game; the launcher starts it by its catalog address.
  QStringList manifestFolders;
  const QString programData = qEnvironmentVariable("ProgramData", QStringLiteral("C:/ProgramData"));
  manifestFolders << QDir(programData).filePath(QStringLiteral("Epic/EpicGamesLauncher/Data/Manifests"));
  const QString epicData = root.value(QStringLiteral("epic")).toString();
  if (!epicData.isEmpty()) manifestFolders << QDir(epicData).filePath(QStringLiteral("Data/Manifests"));
  QStringList seenManifests;
  for (const QString &folder : manifestFolders) {
    QDir dir(normalizedPath(folder));
    if (!dir.exists()) continue;
    for (const QFileInfo &item : dir.entryInfoList({QStringLiteral("*.item")}, QDir::Files)) {
      if (seenManifests.contains(item.absoluteFilePath())) continue;
      seenManifests.push_back(item.absoluteFilePath());
      const QJsonObject manifest = QJsonDocument::fromJson(readTextFile(item.absoluteFilePath()).toUtf8()).object();
      const QString appName = manifest.value(QStringLiteral("AppName")).toString().trimmed();
      if (appName.isEmpty()) continue;
      const QStringList categories = stringList(manifest.value(QStringLiteral("AppCategories")));
      const bool launchableAddon = categories.contains(QStringLiteral("addons/launchable"));
      const QString mainGame = manifest.value(QStringLiteral("MainGameAppName")).toString();
      const bool addon = (categories.contains(QStringLiteral("addons")) || (!mainGame.isEmpty() && mainGame != appName)) && !launchableAddon;
      bool engine = appName.startsWith(QStringLiteral("UE_"));
      for (const QString &category : categories) {
        if (category.startsWith(QStringLiteral("engines")) || category.startsWith(QStringLiteral("plugins"))
            || category.startsWith(QStringLiteral("editors"))) engine = true;
      }
      for (const QString &compatible : stringList(manifest.value(QStringLiteral("CompatibleApps")))) {
        if (compatible.startsWith(QStringLiteral("UE_"))) engine = true;
      }
      const QString installLocation = manifest.value(QStringLiteral("InstallLocation")).toString();
      if (addon || engine || manifest.value(QStringLiteral("bIsIncompleteInstall")).toBool(false)
          || installLocation.isEmpty() || !isDir(installLocation)) continue;
      const QStringList parts{
        manifest.value(QStringLiteral("CatalogNamespace")).toString(),
        manifest.value(QStringLiteral("CatalogItemId")).toString(),
        appName,
      };
      QStringList encoded;
      for (const QString &part : parts) if (!part.isEmpty()) encoded << QString::fromLatin1(QUrl::toPercentEncoding(part));
      HostGame game;
      game.id = QStringLiteral("epic:") + appName;
      game.source = QStringLiteral("Epic Games");
      game.name = manifest.value(QStringLiteral("DisplayName")).toString();
      if (game.name.trimmed().isEmpty()) game.name = QFileInfo(normalizedPath(installLocation)).fileName();
      game.cmd = QStringLiteral("com.epicgames.launcher://apps/%1?action=launch&silent=true").arg(encoded.join(QStringLiteral("%3A")));
      game.folder = installLocation;
      game.dir = installLocation;
      add(game);
    }
  }

  // GOG and Ubisoft: the registry keys their launchers write.
  for (const QJsonValue &value : arrayValue(root.value(QStringLiteral("gog")))) {
    const QJsonObject entry = value.toObject();
    const QString exe = entry.value(QStringLiteral("exe")).toString();
    if (exe.isEmpty() || !entry.value(QStringLiteral("dependsOn")).toString().isEmpty() || !isFile(exe)) continue;
    HostGame game;
    game.id = QStringLiteral("gog:") + entry.value(QStringLiteral("id")).toString();
    game.source = QStringLiteral("GOG");
    game.name = entry.value(QStringLiteral("name")).toString();
    const QString params = entry.value(QStringLiteral("params")).toString().trimmed();
    game.cmd = QStringLiteral("\"%1\"%2").arg(QDir::toNativeSeparators(exe), params.isEmpty() ? QString() : QStringLiteral(" ") + params);
    game.dir = entry.value(QStringLiteral("dir")).toString();
    if (game.dir.isEmpty()) game.dir = QFileInfo(normalizedPath(exe)).absolutePath();
    game.folder = QFileInfo(normalizedPath(exe)).absolutePath();
    add(game);
  }
  for (const QJsonValue &value : arrayValue(root.value(QStringLiteral("ubisoft")))) {
    const QJsonObject entry = value.toObject();
    const QString id = entry.value(QStringLiteral("id")).toString();
    const QString dir = entry.value(QStringLiteral("dir")).toString();
    if (!QRegularExpression(QStringLiteral("^\\d+$")).match(id).hasMatch() || !isDir(dir)) continue;
    HostGame game;
    game.id = QStringLiteral("ubisoft:") + id;
    game.source = QStringLiteral("Ubisoft");
    game.name = entry.value(QStringLiteral("name")).toString();
    if (game.name.trimmed().isEmpty()) game.name = QFileInfo(normalizedPath(dir)).fileName();
    game.detached = QStringLiteral("uplay://launch/%1/0").arg(id);
    game.folder = dir;
    game.dir = dir;
    add(game);
  }

  // Xbox: apps started through their app-folder identity.
  for (const QJsonValue &value : arrayValue(root.value(QStringLiteral("xbox")))) {
    const QJsonObject entry = value.toObject();
    const QString app = entry.value(QStringLiteral("app")).toString();
    if (app.isEmpty()) continue;
    HostGame game;
    game.id = QStringLiteral("xbox:") + entry.value(QStringLiteral("id")).toString();
    game.source = QStringLiteral("Xbox");
    game.name = entry.value(QStringLiteral("name")).toString();
    game.detached = QStringLiteral("explorer.exe shell:AppsFolder\\") + app;
    game.folder = entry.value(QStringLiteral("dir")).toString();
    game.dir = game.folder;
    game.cover = entry.value(QStringLiteral("logo")).toString();
    game.maybe = entry.value(QStringLiteral("old")).toBool(false);
    add(game);
  }

  // Riot Games and Rockstar Games hide their start command in the uninstall entry.
  static const QRegularExpression riot(QStringLiteral("^\"?(.+?RiotClientServices\\.exe)\"?.*--uninstall-product=(\\S+).*--uninstall-patchline=(\\S+)"),
                                       QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression rockstar(QStringLiteral("^\"?(.+?\\\\Launcher\\.exe)\"?.*-uninstall=(\\w+)"),
                                           QRegularExpression::CaseInsensitiveOption);
  for (const QJsonValue &value : arrayValue(root.value(QStringLiteral("installed")))) {
    const QJsonObject entry = value.toObject();
    const QString uninstall = entry.value(QStringLiteral("uninstall")).toString();
    const QString dir = entry.value(QStringLiteral("dir")).toString();
    const QString name = entry.value(QStringLiteral("name")).toString().trimmed();
    const auto riotMatch = riot.match(uninstall);
    if (riotMatch.hasMatch() && !riotMatch.captured(2).compare(QStringLiteral("riot_client"), Qt::CaseInsensitive)) {
      if (isFile(riotMatch.captured(1))) {
        HostGame game;
        game.id = QStringLiteral("riot:") + riotMatch.captured(2);
        game.source = QStringLiteral("Riot Games");
        game.name = name;
        game.dir = dir;
        game.folder = dir;
        game.detached = QStringLiteral("\"%1\" --launch-product=%2 --launch-patchline=%3")
          .arg(QDir::toNativeSeparators(riotMatch.captured(1)), riotMatch.captured(2), riotMatch.captured(3));
        add(game);
      }
      continue;
    }
    const auto rockstarMatch = rockstar.match(uninstall);
    if (rockstarMatch.hasMatch() && isDir(dir)) {
      HostGame game;
      game.id = QStringLiteral("rockstar:") + rockstarMatch.captured(2);
      game.source = QStringLiteral("Rockstar Games");
      game.name = name;
      game.dir = dir;
      game.folder = dir;
      game.detached = QStringLiteral("\"%1\" -launchTitleInFolder \"%2\"")
        .arg(QDir::toNativeSeparators(rockstarMatch.captured(1)), QDir::toNativeSeparators(normalizedPath(dir)));
      add(game);
    }
  }

  // Programs without a launcher: Start menu and desktop shortcuts to games already installed.
  const QString windowsRoot = qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"));
  const QString ownApp = normalizedPath(QCoreApplication::applicationDirPath());
  QSet<QString> takenFolders;
  for (const HostGame &game : games) if (!game.folder.isEmpty()) takenFolders.insert(game.folder.toLower());
  for (const QJsonValue &value : arrayValue(root.value(QStringLiteral("links")))) {
    const QJsonObject entry = value.toObject();
    const QString target = entry.value(QStringLiteral("target")).toString();
    if (!target.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive) || !isFile(target)) continue;
    const QString exeName = executableName(target);
    if (helperProgram(exeName) || otherProgram(exeName)) continue;
    const QString cleanTarget = normalizedPath(target);
    if (pathInside(cleanTarget, windowsRoot) || pathInside(cleanTarget, ownApp) || pathInside(cleanTarget, engineDir())
        || pathInside(cleanTarget, baseDir()) || seenExecutables.contains(cleanTarget.toLower())) continue;
    bool insideGame = false;
    for (const QString &folder : takenFolders) if (pathInside(cleanTarget, folder)) { insideGame = true; break; }
    if (insideGame) continue;
    QString args = entry.value(QStringLiteral("args")).toString().trimmed();
    HostGame game;
    game.source = QStringLiteral("This PC");
    game.name = entry.value(QStringLiteral("name")).toString();
    if (game.name.trimmed().isEmpty()) game.name = QFileInfo(cleanTarget).completeBaseName();
    game.cmd = QStringLiteral("\"%1\"%2").arg(QDir::toNativeSeparators(cleanTarget), args.isEmpty() ? QString() : QStringLiteral(" ") + args);
    game.id = QStringLiteral("pc:") + QString::fromLatin1(QCryptographicHash::hash(game.cmd.toLower().toUtf8(), QCryptographicHash::Sha256).toHex().left(12));
    const QString cwd = entry.value(QStringLiteral("cwd")).toString();
    game.dir = isDir(cwd) ? normalizedPath(cwd) : QFileInfo(cleanTarget).absolutePath();
    game.folder = QFileInfo(cleanTarget).absolutePath();
    seenExecutables.insert(cleanTarget.toLower());
    add(game);
  }

  std::sort(games.begin(), games.end(), [](const HostGame &a, const HostGame &b) {
    if (a.maybe != b.maybe) return !a.maybe;
    const int order = QString::localeAwareCompare(a.name, b.name);
    return order == 0 ? a.id < b.id : order < 0;
  });
  scannedGames_ = games;
}
