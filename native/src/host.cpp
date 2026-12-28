#include "host.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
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
#include <memory>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
const QString kServiceName = QStringLiteral("SolsticeHost");
const QString kFirewallRule = QStringLiteral("Solstice Host");
const QString kEngineFolder = QStringLiteral("Solstice Host");
const int kWebUiPort = 47990;

QString quotePs(const QString &value) {
  // PowerShell also takes the typographic single quotes as delimiters.
  QString out;
  for (const QChar ch : value) {
    out.append(ch);
    const ushort unit = ch.unicode();
    if (ch == QLatin1Char('\'') || (unit >= 0x2018 && unit <= 0x201b)) out.append(ch);
  }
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

QString scanScriptText(const QStringList &folders) {
  QStringList quoted;
  for (const QString &folder : folders) quoted << quotePs(folder);
  return QString::fromUtf8(R"PS($ErrorActionPreference = 'SilentlyContinue'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false
$myFolders = @(__FOLDERS__)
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
$folderGames = @()
foreach ($root in $myFolders) {
  if (-not (Test-Path -LiteralPath $root)) { continue }
  foreach ($file in @(Get-ChildItem -LiteralPath $root -Filter *.exe -Recurse -Depth 3 -ErrorAction SilentlyContinue)) {
    $folderGames += [pscustomobject]@{ name = $file.BaseName; exe = $file.FullName; dir = $file.DirectoryName }
  }
}
[pscustomobject]@{
  steam = [string](Get-ItemProperty 'HKCU:\Software\Valve\Steam').SteamPath
  epic = [string](Get-ItemProperty 'HKCU:\Software\Epic Games\EpicGamesLauncher').AppDataPath
  gog = $gog
  ubisoft = $ubisoft
  xbox = $xbox
  installed = $installed
  played = $played
  links = $links
  folderGames = $folderGames
} | ConvertTo-Json -Depth 5 -Compress
)PS").replace(QStringLiteral("__FOLDERS__"), quoted.join(QLatin1Char(',')));
}

// ---- covering the games on offer, from Sunshine's own cover finder ----------
// The GameDB LizardByte publishes, a copy of IGDB's list as plain files, and
// the pictures at IGDB. No account and no key. The list is split by the first
// two letters of a game's name; what matches in such a part is found here, and
// only the entries that are are asked for.

QString plainName(QString text) {
  text.remove(QRegularExpression(QStringLiteral("\\((tm|r|c)\\)|[\\x{2122}\\x{2120}\\x{00ae}\\x{00a9}]"),
                                QRegularExpression::CaseInsensitiveOption));
  text = text.normalized(QString::NormalizationForm_KD).toLower();
  text.remove(QRegularExpression(QStringLiteral("[\\x{0300}-\\x{036f}'\\x{2018}\\x{2019}`]")));
  text.replace(QLatin1Char('&'), QStringLiteral(" and "));
  text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+"), QRegularExpression::UseUnicodePropertiesOption),
               QStringLiteral(" "));
  static const QHash<QString, QString> numerals{
    {QStringLiteral("ii"), QStringLiteral("2")}, {QStringLiteral("iii"), QStringLiteral("3")},
    {QStringLiteral("iv"), QStringLiteral("4")}, {QStringLiteral("vi"), QStringLiteral("6")},
    {QStringLiteral("vii"), QStringLiteral("7")}, {QStringLiteral("viii"), QStringLiteral("8")},
    {QStringLiteral("ix"), QStringLiteral("9")}, {QStringLiteral("xi"), QStringLiteral("11")},
    {QStringLiteral("xii"), QStringLiteral("12")}, {QStringLiteral("xiii"), QStringLiteral("13")},
    {QStringLiteral("xiv"), QStringLiteral("14")}, {QStringLiteral("xv"), QStringLiteral("15")},
    {QStringLiteral("xvi"), QStringLiteral("16")}};
  QStringList words;
  for (const QString &word : text.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
    words << numerals.value(word, word);
  }
  return words.join(QLatin1Char(' '));
}

struct WebResult {
  bool ok = false;
  int status = 0;
  QByteArray body;
  QString error;
};

WebResult httpGetText(const QString &url, int timeoutMs, int limit = 0) {
  WebResult out;
  QEventLoop loop;
  QNetworkAccessManager manager;
  QNetworkRequest request{QUrl(url)};
  request.setRawHeader("User-Agent", "solstice");
  QNetworkReply *reply = manager.get(request);
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  timer.start(timeoutMs);
  loop.exec();
  timer.stop();
  if (!reply->isFinished()) {
    reply->abort();
    out.error = QStringLiteral("No answer in time");
    reply->deleteLater();
    return out;
  }
  out.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  out.body = reply->readAll();
  if (reply->error() != QNetworkReply::NoError && out.status == 0) out.error = reply->errorString();
  if (limit > 0 && out.body.size() > limit) out.error = QStringLiteral("The picture is too large");
  out.ok = out.error.isEmpty() && out.status >= 200 && out.status < 300;
  reply->deleteLater();
  return out;
}

QList<QByteArray> httpGetMany(const QStringList &urls, int timeoutMs) {
  auto results = std::make_shared<QList<QByteArray>>();
  for (int i = 0; i < urls.size(); ++i) results->append(QByteArray());
  auto pending = std::make_shared<int>(0);
  if (urls.isEmpty()) return *results;
  QEventLoop loop;
  QNetworkAccessManager manager;
  for (int i = 0; i < urls.size(); ++i) {
    QNetworkRequest request{QUrl(urls.at(i))};
    request.setRawHeader("User-Agent", "solstice");
    QNetworkReply *reply = manager.get(request);
    *pending += 1;
    QObject::connect(reply, &QNetworkReply::finished, &loop, [reply, results, pending, i, &loop]() {
      const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
      if (status >= 200 && status < 300) (*results)[i] = reply->readAll();
      reply->deleteLater();
      *pending -= 1;
      if (*pending <= 0) loop.quit();
    });
  }
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
  timer.start(timeoutMs);
  if (*pending > 0) loop.exec();
  timer.stop();
  return *results;
}

const QString kGameDb = QStringLiteral("https://raw.githubusercontent.com/LizardByte/GameDB/gh-pages");

struct DbEntry {
  QString id;
  QString name;
  QString plain;
};

QList<DbEntry> dbPart(const QString &text) {
  QString letters = text.left(2).toLower();
  letters.remove(QRegularExpression(QStringLiteral("[^a-z0-9]")));
  if (letters.isEmpty()) letters = QStringLiteral("@");
  const WebResult got = httpGetText(kGameDb + QStringLiteral("/buckets/%1.json").arg(letters), 15000);
  QList<DbEntry> out;
  if (!got.ok) return out;
  const QJsonObject root = QJsonDocument::fromJson(got.body).object();
  for (auto it = root.begin(); it != root.end(); ++it) {
    const QString name = it.value().toObject().value(QStringLiteral("name")).toString();
    if (name.isEmpty()) continue;
    out.push_back(DbEntry{it.key(), name, plainName(name)});
  }
  return out;
}

struct DbDetail {
  QString key;
  QString name;
  QString plain;
  QString year;
  QString thumb;
  QString url;
  QList<QPair<int, QString>> shops;
};

DbDetail dbDetail(const DbEntry &entry) {
  DbDetail detail;
  const WebResult got = httpGetText(kGameDb + QStringLiteral("/games/%1.json").arg(entry.id), 15000);
  if (!got.ok) return detail;
  const QJsonObject game = QJsonDocument::fromJson(got.body).object();
  const QString coverUrl = game.value(QStringLiteral("cover")).toObject().value(QStringLiteral("url")).toString();
  const auto slugMatch = QRegularExpression(QStringLiteral("/(\\w+)\\.\\w+$")).match(coverUrl);
  if (!slugMatch.hasMatch()) return detail;
  const QString slug = slugMatch.captured(1);
  int year = 0;
  for (const QJsonValue &release : game.value(QStringLiteral("release_dates")).toArray()) {
    const int y = release.toObject().value(QStringLiteral("y")).toInt();
    if (y > 0 && (year == 0 || y < year)) year = y;
  }
  detail.key = QStringLiteral("igdb-") + entry.id;
  detail.name = entry.name;
  detail.plain = entry.plain;
  detail.year = year > 0 ? QString::number(year) : QString();
  detail.thumb = QStringLiteral("https://images.igdb.com/igdb/image/upload/t_cover_big/%1.jpg").arg(slug);
  detail.url = QStringLiteral("https://images.igdb.com/igdb/image/upload/t_cover_big_2x/%1.png").arg(slug);
  for (const QJsonValue &external : game.value(QStringLiteral("external_games")).toArray()) {
    const QJsonObject object = external.toObject();
    const int source = object.value(QStringLiteral("external_game_source")).toObject().value(QStringLiteral("id")).toInt();
    const QJsonValue uid = object.value(QStringLiteral("uid"));
    const QString uidText = uid.isString() ? uid.toString() : QString::number(static_cast<qint64>(uid.toDouble()));
    detail.shops.append({source, uidText});
  }
  return detail;
}

QList<DbDetail> dbDetails(const QList<DbEntry> &entries, int limit) {
  QList<DbDetail> out;
  QStringList urls;
  QList<DbEntry> chosen;
  for (const DbEntry &entry : entries) {
    if (chosen.size() >= limit) break;
    chosen.push_back(entry);
    urls << kGameDb + QStringLiteral("/games/%1.json").arg(entry.id);
  }
  const QList<QByteArray> bodies = httpGetMany(urls, 20000);
  for (int i = 0; i < chosen.size(); ++i) {
    if (bodies.value(i).isEmpty()) continue;
    const QJsonObject game = QJsonDocument::fromJson(bodies.at(i)).object();
    const QString coverUrl = game.value(QStringLiteral("cover")).toObject().value(QStringLiteral("url")).toString();
    const auto slugMatch = QRegularExpression(QStringLiteral("/(\\w+)\\.\\w+$")).match(coverUrl);
    if (!slugMatch.hasMatch()) continue;
    const QString slug = slugMatch.captured(1);
    DbDetail detail;
    detail.key = QStringLiteral("igdb-") + chosen.at(i).id;
    detail.name = chosen.at(i).name;
    detail.plain = chosen.at(i).plain;
    int year = 0;
    for (const QJsonValue &release : game.value(QStringLiteral("release_dates")).toArray()) {
      const int y = release.toObject().value(QStringLiteral("y")).toInt();
      if (y > 0 && (year == 0 || y < year)) year = y;
    }
    detail.year = year > 0 ? QString::number(year) : QString();
    detail.thumb = QStringLiteral("https://images.igdb.com/igdb/image/upload/t_cover_big/%1.jpg").arg(slug);
    detail.url = QStringLiteral("https://images.igdb.com/igdb/image/upload/t_cover_big_2x/%1.png").arg(slug);
    for (const QJsonValue &external : game.value(QStringLiteral("external_games")).toArray()) {
      const QJsonObject object = external.toObject();
      const int source = object.value(QStringLiteral("external_game_source")).toObject().value(QStringLiteral("id")).toInt();
      const QJsonValue uid = object.value(QStringLiteral("uid"));
      const QString uidText = uid.isString() ? uid.toString() : QString::number(static_cast<qint64>(uid.toDouble()));
      detail.shops.append({source, uidText});
    }
    out.push_back(detail);
  }
  return out;
}

QList<DbDetail> dbSearch(const QString &text) {
  const QString words = plainName(text);
  if (words.isEmpty()) return {};
  const QString typed = text.trimmed();
  QList<DbEntry> names;
  for (const QString &query : {typed, QStringLiteral("The ") + typed}) {
    const QString wanted = plainName(query);
    const QList<DbEntry> part = dbPart(query);
    QStringList queryWords = wanted.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QList<DbEntry> matches;
    for (const DbEntry &game : part) {
      bool every = true;
      for (const QString &word : queryWords) {
        if (!(QStringLiteral(" ") + game.plain).contains(QStringLiteral(" ") + word)) { every = false; break; }
      }
      if (every) matches.push_back(game);
    }
    std::sort(matches.begin(), matches.end(), [&](const DbEntry &a, const DbEntry &b) {
      auto rank = [&](const DbEntry &g) { return g.plain == wanted ? 0 : g.plain.startsWith(wanted) ? 1 : 2; };
      const int ra = rank(a), rb = rank(b);
      if (ra != rb) return ra < rb;
      return a.plain.size() < b.plain.size();
    });
    names = matches;
    if (!names.isEmpty()) break;
  }
  QList<DbDetail> found = dbDetails(names, 40);
  std::sort(found.begin(), found.end(), [&](const DbDetail &a, const DbDetail &b) {
    auto exact = [&](const DbDetail &g) { return (g.plain == words || g.plain == QStringLiteral("the ") + words) ? 0 : 1; };
    if (exact(a) != exact(b)) return exact(a) < exact(b);
    return a.shops.size() > b.shops.size();
  });
  if (found.size() > 24) found = found.mid(0, 24);
  return found;
}

const QString kSteamPictures = QStringLiteral("https://shared.steamstatic.com/store_item_assets/steam/apps");
const QString kIgdbPictures = QStringLiteral("https://images.igdb.com/igdb/image/upload");

QString steamPictureUrl(const QString &appId) {
  return QStringLiteral("%1/%2/library_600x900.jpg").arg(kSteamPictures, QString::number(appId.toLongLong()));
}

QByteArray steamPicture(const QString &appId) {
  if (appId.isEmpty()) return QByteArray();
  const WebResult got = httpGetText(steamPictureUrl(appId), 15000, 24 * 1024 * 1024);
  return got.ok ? got.body : QByteArray();
}

QString coverGameId(const QJsonObject &entry, QString *cleanName) {
  const QString own = entry.value(QStringLiteral("solstice-id")).toString();
  const QString name = plainValue(entry.value(QStringLiteral("name")).toString()).trimmed();
  QString command = plainValue(entry.value(QStringLiteral("cmd")).toString());
  for (const QJsonValue &detached : entry.value(QStringLiteral("detached")).toArray()) command += QLatin1Char(' ') + plainValue(detached.toString());
  const auto steam = QRegularExpression(QStringLiteral("steam://(?:rungameid|run)/(\\d+)"),
                                        QRegularExpression::CaseInsensitiveOption).match(command);
  if (cleanName) *cleanName = name;
  if (cleanName) {
    cleanName->remove(QRegularExpression(QStringLiteral(" \\((Steam|Epic Games|GOG|Ubisoft|Xbox|Riot Games|Rockstar Games|This PC|program)( \\d+)?\\)$")));
  }
  if (!own.isEmpty()) return own;
  if (steam.hasMatch()) return QStringLiteral("steam:") + steam.captured(1);
  return QStringLiteral("own:") + name;
}

QString powerShellOutput(const QString &script, int timeoutMs) {
  QProcess process;
  process.setProcessChannelMode(QProcess::MergedChannels);
  process.start(QStringLiteral("powershell"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
      QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-Command"), script});
  if (!process.waitForStarted(3000)) return QString();
  if (!process.waitForFinished(timeoutMs)) {
    process.kill();
    process.waitForFinished(1000);
    return QString();
  }
  return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
}

} // namespace

HostManager::HostManager(QObject *parent) : QObject(parent), network_(new QNetworkAccessManager(this)) {
  keepAwake_ = settings().value(QStringLiteral("keepAwake")).toBool(false);
  awakeTimer_ = new QTimer(this);
  awakeTimer_->setInterval(2000);
  connect(awakeTimer_, &QTimer::timeout, this, [this]() { refreshKeepAwake(); });
  if (keepAwake_) awakeTimer_->start();
  refreshKeepAwake();
}

HostManager::~HostManager() {
  if (awakeTimer_) awakeTimer_->stop();
  setSystemAwake(false);
}

// Keeps the system itself awake (the display may still sleep) while hosting
// runs with no stream active. Nothing is held while an operation is changing
// the service, while a stream is playing, or when the switch is off.
void HostManager::refreshKeepAwake() {
  if (!supported() || !keepAwake_ || busy_) {
    setSystemAwake(false);
    return;
  }
  setSystemAwake(running() && !streaming());
}

void HostManager::setSystemAwake(bool awake) {
  if (systemAwake_ == awake) return;
#ifdef Q_OS_WIN
  if (awake) {
    if (SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED) == 0) return;
    systemAwake_ = true;
  } else {
    SetThreadExecutionState(ES_CONTINUOUS);
    systemAwake_ = false;
  }
#else
  systemAwake_ = awake;
#endif
}

void HostManager::setKeepAwake(bool enabled) {
  if (keepAwake_ == enabled) return;
  keepAwake_ = enabled;
  QJsonObject stored = settings();
  stored.insert(QStringLiteral("keepAwake"), enabled);
  saveSettings(stored);
  if (awakeTimer_) {
    if (enabled) awakeTimer_->start();
    else awakeTimer_->stop();
  }
  refreshKeepAwake();
  emit changed();
}

bool HostManager::supported() const {
#ifdef Q_OS_WIN
  return true;
#else
  // The UI test drives the host pages where no host engine can run.
  return qEnvironmentVariableIsSet("SOLSTICE_HOST_TEST");
#endif
}

QString HostManager::engineDir() const {
  const QString testDir = qEnvironmentVariable("SOLSTICE_HOST_DIR");
  if (!testDir.isEmpty()) return testDir;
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

// Where Solstice's own copies of the host engine live: the installed service's
// folder, the folder the engine used before it became a service, and the copy
// bundled beside Solstice.
QStringList HostManager::engineFolders() const {
  QStringList folders;
  folders << QDir(engineDir()).absolutePath();
  folders << QDir(baseDir()).filePath(QStringLiteral("engine"));
  const QString bundled = bundledRoot();
  if (!bundled.isEmpty()) folders << QFileInfo(bundled).absoluteFilePath();
  return folders;
}

// A process of the engine left running outside the service would hold the
// host's ports: the service then starts its own, which cannot bind them, and
// every request goes to the stray copy instead. Before hosting starts, the
// copies in Solstice's folders are stopped; the service's own is left alone.
void HostManager::stopStrayEngines(std::function<void()> done) {
  if (!supported()) {
    if (done) done();
    return;
  }
  // While the service runs, its own engine lives in the installed folder and
  // has to stay; copies in any other Solstice folder are strays.
  QStringList folders = engineFolders();
  if (running()) {
    const QString installed = QDir(engineDir()).absolutePath();
    folders.erase(std::remove_if(folders.begin(), folders.end(), [&installed](const QString &folder) {
      return QDir(folder).absolutePath().compare(installed, Qt::CaseInsensitive) == 0;
    }), folders.end());
  }
  QStringList quoted;
  for (const QString &folder : folders) quoted << quotePs(QDir(folder).absolutePath());
  if (quoted.isEmpty()) {
    if (done) done();
    return;
  }
  const QString script = QStringLiteral(
    "$ErrorActionPreference = 'SilentlyContinue'\n"
    "$folders = @(%1)\n"
    "function Get-Ours { @(Get-Process sunshine -ErrorAction SilentlyContinue | Where-Object { $p = $_.Path; $p -and ($folders | Where-Object { $p.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }) }) }\n"
    "$ours = @(Get-Ours)\n"
    "if ($ours) { $ours | Stop-Process -Force -ErrorAction SilentlyContinue }\n"
    "for ($i = 0; $i -lt 20 -and (Get-Ours); $i++) { Start-Sleep -Milliseconds 150 }\n"
    "exit 0\n").arg(quoted.join(QLatin1Char(',')));
  auto *process = new QProcess(this);
  auto once = std::make_shared<bool>(false);
  auto finish = [once, done]() {
    if (*once) return;
    *once = true;
    if (done) done();
  };
  connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [process, finish](int, QProcess::ExitStatus) {
    process->deleteLater();
    finish();
  });
  connect(process, &QProcess::errorOccurred, this, [process, finish](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    process->deleteLater();
    finish();
  });
  process->start(QStringLiteral("powershell"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
      QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-Command"), script});
}

// Sunshine processes that are not Solstice's own: a copy the user installed
// or started elsewhere keeps the host's ports for itself.
QStringList HostManager::otherSunshine() {
  if (!supported()) return {};
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (now - otherCheckedAt_ < 8000) return otherCache_;
  otherCheckedAt_ = now;
  otherCache_.clear();
  const QString testDir = qEnvironmentVariable("SOLSTICE_HOST_DIR");
  if (!testDir.isEmpty()) return otherCache_; // nothing of the sort runs where the host pages are only tested
  QStringList quoted;
  for (const QString &folder : engineFolders()) quoted << quotePs(QDir(folder).absolutePath());
  const QString script = QStringLiteral(
    "$ErrorActionPreference = 'SilentlyContinue'\n"
    "$folders = @(%1)\n"
    "Get-Process sunshine -ErrorAction SilentlyContinue | ForEach-Object {\n"
    "  $p = $_.Path\n"
    "  if (-not $p) { $p = 'sunshine.exe' }\n"
    "  if (-not ($folders | Where-Object { $p.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) })) { 'proc|' + $p }\n"
    "}\n"
    "$s = Get-Service -Name 'SunshineService'\n"
    "if ($s -and $s.Status -eq 'Running') { 'service|Sunshine Service' }\n"
    "exit 0\n").arg(quoted.join(QLatin1Char(',')));
  const QString output = powerShellOutput(script, 5000);
  for (const QString &line : output.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts)) {
    const QString entry = line.trimmed();
    if (entry.startsWith(QLatin1String("service|"))) {
      if (!otherCache_.contains(QStringLiteral("Sunshine Service"))) otherCache_ << QStringLiteral("Sunshine Service");
      continue;
    }
    const QString path = entry.startsWith(QLatin1String("proc|")) ? entry.mid(5) : entry;
    if (!path.isEmpty() && !otherCache_.contains(path)) otherCache_ << path;
  }
  return otherCache_;
}

QString HostManager::serviceState() const {
  const QString testState = qEnvironmentVariable("SOLSTICE_HOST_STATE");
  if (!testState.isEmpty()) return testState;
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

// What the host engine says about the streams it is serving right now. A
// false return means the engine could not be asked, so the screen keeps what
// it last showed rather than claiming nothing is streaming.
bool HostManager::activeStreams(QList<HostStream> *streams) {
  if (streams) streams->clear();
  if (!supported() || !installed() || !running()) return true;
  // Where the host pages are only tested there is no web API to ask.
  if (!qEnvironmentVariable("SOLSTICE_HOST_DIR").isEmpty()) return true;
  const Answer answer = ask(QStringLiteral("/api/streams"), QStringLiteral("GET"), {}, 1000);
  if (!answer.ok) return false;
  const QJsonArray list = answer.data.object().value(QStringLiteral("streams")).toArray();
  for (const QJsonValue &value : list) {
    const QJsonObject entry = value.toObject();
    HostStream stream;
    stream.state = entry.value(QStringLiteral("state")).toString();
    if (!stream.state.isEmpty() && stream.state != QLatin1String("running")) continue;
    stream.clientName = entry.value(QStringLiteral("client_name")).toString().trimmed();
    if (stream.clientName.isEmpty()) stream.clientName = entry.value(QStringLiteral("address")).toString().trimmed();
    stream.address = entry.value(QStringLiteral("address")).toString().trimmed();
    stream.width = entry.value(QStringLiteral("width")).toInt();
    stream.height = entry.value(QStringLiteral("height")).toInt();
    stream.fps = entry.value(QStringLiteral("fps")).toInt();
    stream.bitrate = entry.value(QStringLiteral("bitrate")).toInt();
    stream.codec = entry.value(QStringLiteral("codec")).toString();
    stream.hdr = entry.value(QStringLiteral("hdr")).toBool();
    stream.encoder = entry.value(QStringLiteral("encoder")).toString().trimmed();
    if (streams) streams->append(stream);
  }
  return true;
}

QString HostManager::controllerDriver() const {
  if (!supported()) return QString();
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (now - driverCheckedAt_ < 10000) return driverCache_;
  driverCheckedAt_ = now;
  driverCache_.clear();
  QProcess reg;
  reg.start(QStringLiteral("reg"), {QStringLiteral("query"), QStringLiteral("HKLM\\SYSTEM\\CurrentControlSet\\Enum\\ROOT\\LIBVIRTUALHID")});
  if (reg.waitForFinished(1500) && reg.exitCode() == 0) {
    driverCache_ = QStringLiteral("virtualhid");
    return driverCache_;
  }
  const QString root = qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"));
  if (QFileInfo::exists(QDir(root).filePath(QStringLiteral("System32/drivers/ViGEmBus.sys")))) {
    driverCache_ = QStringLiteral("vigembus");
  }
  return driverCache_;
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
  // The answer is waited for with an event loop of its own, so the window
  // stays alive meanwhile. Anything that asks in that time is told to wait
  // for the next look rather than nesting another loop inside this one.
  if (asking_) {
    answer.message = QStringLiteral("The host is busy answering.");
    return answer;
  }
  asking_ = true;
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
  if (!reply->isFinished()) loop.exec();
  asking_ = false;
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
  auto once = std::make_shared<bool>(false);
  auto finish = [process, path, done, once](int code) {
    if (*once) return;
    *once = true;
    process->deleteLater();
    QFile::remove(path);
    if (done) done(code);
  };
  connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [finish](int code, QProcess::ExitStatus) {
    finish(code);
  });
  connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    finish(1);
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
  $folders = "$target\", "$before\engine\", "$source\"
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
  $old = Join-Path $before 'engine\config'
  $state = Join-Path $config 'sunshine_state.json'
  if (-not (Test-Path -LiteralPath $state) -and (Test-Path -LiteralPath (Join-Path $old 'sunshine_state.json'))) {
    if (Test-Path -LiteralPath (Join-Path $old 'credentials')) {
      Get-ChildItem -LiteralPath (Join-Path $old 'credentials') | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $keys -Force }
    }
    foreach ($file in (Join-Path $before 'config\sunshine.conf'), (Join-Path $old 'apps.json'), (Join-Path $old 'sunshine_state.json')) {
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
    New-Service -Name '@NAME@' -DisplayName 'Solstice Host' -StartupType Manual -BinaryPathName ('"' + (Join-Path $target 'tools\sunshinesvc.exe') + '"') -Description 'Streams games from this PC to a Steam Deck. Solstice starts and stops it.' | Out-Null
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
    driverCheckedAt_ = 0;
    firewallCheckedAt_ = 0;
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
  auto once = std::make_shared<bool>(false);
  auto finish = [process, done, once](int code) {
    if (*once) return;
    *once = true;
    process->deleteLater();
    if (done) done(code);
  };
  connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [finish](int code, QProcess::ExitStatus) {
    finish(code);
  });
  connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    finish(-1);
  });
  process->start(QStringLiteral("sc.exe"), args);
}

void HostManager::finishOperation(bool ok, const QString &message) {
  busy_ = false;
  cachedStateAt_ = 0;
  refreshKeepAwake();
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
  sawUnauthorized_ = false;
  stopStrayEngines([this]() {
    runSc({QStringLiteral("start"), kServiceName}, [this](int code) {
      cachedStateAt_ = 0;
      if (code != 0 && code != 1056) {
        finishOperation(false, QStringLiteral("Windows could not start the host engine (error %1).").arg(code));
        return;
      }
      pollStart(QDateTime::currentMSecsSinceEpoch());
    });
  });
}

void HostManager::pollStart(qint64 startedAt) {
  const Answer answer = ask(QStringLiteral("/api/config"), QStringLiteral("GET"), {}, 1000);
  if (answer.ok) {
    QJsonObject stored = settings();
    stored.insert(QStringLiteral("startedWith"), setupHash());
    saveSettings(stored);
    finishOperation(true, QString());
    return;
  }
  if (answer.unauthorized) sawUnauthorized_ = true;
  if (QDateTime::currentMSecsSinceEpoch() - startedAt > 45000) {
    if (sawUnauthorized_) {
      finishOperation(false, QStringLiteral("Something else answered on the host engine's web port. Another Sunshine may already be running on this PC; close it, then try again."));
      return;
    }
    const QStringList others = otherSunshine();
    if (!others.isEmpty()) {
      finishOperation(false, QStringLiteral("The host engine was started, but another Sunshine is in the way (%1). Close it, then try again.").arg(others.join(QStringLiteral(", "))));
      return;
    }
    finishOperation(false, QStringLiteral("The host engine was started, but it does not answer."));
    return;
  }
  QTimer::singleShot(500, this, [this, startedAt]() { pollStart(startedAt); });
}

void HostManager::stop() {
  if (!supported()) return;
  if (busy_) return;
  busy_ = true;
  refreshKeepAwake();
  emit changed();
  launchServiceStop(false);
}

void HostManager::restart() {
  if (!supported() || busy_) return;
  busy_ = true;
  refreshKeepAwake();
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
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (now - firewallCheckedAt_ < 10000) return firewallCache_;
  firewallCheckedAt_ = now;
  QProcess process;
  process.start(QStringLiteral("netsh"), {QStringLiteral("advfirewall"), QStringLiteral("firewall"), QStringLiteral("show"),
                                          QStringLiteral("rule"), QStringLiteral("name=%1 (TCP)").arg(kFirewallRule)});
  firewallCache_ = process.waitForFinished(3000) && process.exitCode() == 0
    && QString::fromUtf8(process.readAllStandardOutput()).contains(QStringLiteral("%1 (TCP)").arg(kFirewallRule));
  return firewallCache_;
}

void HostManager::openFirewall() {
  if (!supported()) return;
  const QString script = QStringLiteral("$ErrorActionPreference = 'Stop'\ntry {\n  %1\n  exit 0\n} catch {\n  exit 19\n}\n").arg(firewallScript());
  runElevated(script, [this](int code) {
    cachedStateAt_ = 0;
    firewallCheckedAt_ = 0;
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
  const QString storedDriver = configValue(QStringLiteral("gamepad_driver"));
  out.gamepadDriver = QStringList{QStringLiteral("all"), QStringLiteral("virtualhid"), QStringLiteral("vigembus")}.contains(storedDriver)
    ? storedDriver : QStringLiteral("all");
  const QString screen = configValue(QStringLiteral("dd_configuration_option"));
  out.matchScreen = !screen.isEmpty() && screen != QLatin1String("disabled");
  return out;
}

bool HostManager::setOptions(bool matchScreen, const QString &gamepad, const QString &gamepadDriver, QString *message) {
  QJsonObject lines;
  lines.insert(QStringLiteral("dd_configuration_option"), matchScreen ? QStringLiteral("verify_only") : QStringLiteral("disabled"));
  lines.insert(QStringLiteral("dd_config_revert_on_disconnect"), QStringLiteral("enabled"));
  lines.insert(QStringLiteral("gamepad"), gamepad);
  lines.insert(QStringLiteral("gamepad_driver"),
               QStringList{QStringLiteral("all"), QStringLiteral("virtualhid"), QStringLiteral("vigembus")}.contains(gamepadDriver)
                 ? gamepadDriver : QStringLiteral("all"));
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
  dropDoubles();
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
    const QString image = plainValue(entry.value(QStringLiteral("image-path")).toString()).trimmed();
    if (!image.isEmpty()) {
      const QStringList candidates{QDir(engineDir()).filePath(QStringLiteral("assets/") + image), image};
      for (const QString &candidate : candidates) {
        if (isFile(candidate)) { app.art = QFileInfo(candidate).absoluteFilePath(); break; }
      }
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
    {QStringLiteral("index"), -1},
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
  script.write(QByteArray("\xEF\xBB\xBF") + scanScriptText(gameFolders()).toUtf8());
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

QString HostManager::webUiUser() const {
  return credentials().username;
}

QString HostManager::webUiPassword() const {
  return credentials().password;
}

bool HostManager::isTrusted(const QString &address) const {
  for (const HostDevice &entry : trustedDevices()) {
    if (entry.address == address) return true;
  }
  return false;
}

int HostManager::autoApproveTrusted() {
  if (!supported() || !installed() || !running()) return 0;
  int approved = 0;
  for (const HostPending &request : pendingPairings()) {
    if (request.pin.isEmpty() || request.address.isEmpty() || !isTrusted(request.address)) continue;
    const QJsonObject body{{QStringLiteral("pairing_id"), request.id}, {QStringLiteral("pin"), request.pin},
                           {QStringLiteral("name"), request.name}};
    const Answer answer = ask(QStringLiteral("/api/pin"), QStringLiteral("POST"), body, 20000);
    if (answer.ok && answer.data.object().value(QStringLiteral("status")).toBool()) approved += 1;
  }
  if (approved > 0) dropDoubles();
  return approved;
}

int HostManager::dropDoubles() {
  QFile file(QDir(engineDir()).filePath(QStringLiteral("config/sunshine_state.json")));
  if (!file.open(QIODevice::ReadOnly)) return 0;
  const QJsonArray devices = QJsonDocument::fromJson(file.readAll()).object()
    .value(QStringLiteral("root")).toObject().value(QStringLiteral("named_devices")).toArray();
  auto plainCert = [](const QString &cert) { return QString(cert).remove(QRegularExpression(QStringLiteral("\\s+"))); };
  QHash<QString, int> newest;
  for (int i = 0; i < devices.size(); ++i) {
    const QString cert = devices.at(i).toObject().value(QStringLiteral("cert")).toString();
    if (!cert.isEmpty()) newest.insert(plainCert(cert), i);
  }
  int removed = 0;
  for (int i = 0; i < devices.size(); ++i) {
    const QJsonObject device = devices.at(i).toObject();
    const QString cert = device.value(QStringLiteral("cert")).toString();
    const QString uuid = device.value(QStringLiteral("uuid")).toString();
    if (cert.isEmpty() || uuid.isEmpty()) continue;
    if (newest.value(plainCert(cert)) == i) continue;
    QString message;
    if (unpairClient(uuid, &message)) removed += 1;
  }
  return removed;
}

QStringList HostManager::gameFolders() const {
  QStringList out;
  for (const QJsonValue &value : settings().value(QStringLiteral("gameFolders")).toArray()) {
    if (value.isString() && !value.toString().trimmed().isEmpty()) out << value.toString();
  }
  return out;
}

bool HostManager::setGameFolder(const QString &folder, bool wanted) {
  const QString clean = normalizedPath(folder);
  if (clean.isEmpty()) return false;
  QStringList kept;
  for (const QString &one : gameFolders()) {
    if (one.compare(clean, Qt::CaseInsensitive) != 0) kept << one;
  }
  if (wanted) kept << clean;
  QJsonObject stored = settings();
  stored.insert(QStringLiteral("gameFolders"), QJsonArray::fromStringList(kept));
  saveSettings(stored);
  return true;
}

QString HostManager::coversDir() const {
  return QDir(baseDir()).filePath(QStringLiteral("config/covers"));
}

QString HostManager::saveCoverData(const QString &id, const QByteArray &data, QString *error) {
  QByteArray png = data;
  const bool isPng = data.size() > 24 && data.mid(1, 3) == "PNG";
  if (!isPng) {
    QImage image = QImage::fromData(data);
    if (image.isNull()) {
      if (error) *error = QStringLiteral("it cannot be read");
      return QString();
    }
    if (image.height() > 1200) image = image.scaledToHeight(1200, Qt::SmoothTransformation);
    QByteArray encoded;
    QBuffer buffer(&encoded);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    png = encoded;
  }
  QString clean = id;
  clean.replace(QRegularExpression(QStringLiteral("[^\\w.-]+")), QStringLiteral("-"));
  const QString version = QString::fromLatin1(QCryptographicHash::hash(png, QCryptographicHash::Sha256).toHex().left(8));
  const QString file = QDir(coversDir()).filePath(QStringLiteral("%1-%2.png").arg(clean, version));
  QDir().mkpath(coversDir());
  QFile out(file);
  if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    if (error) *error = QStringLiteral("the picture could not be saved");
    return QString();
  }
  out.write(png);
  out.close();
  return file;
}

QJsonObject HostManager::appEntryAt(int index) const {
  const QJsonArray apps = appsFromFile(appsPath());
  if (index < 0 || index >= apps.size()) return QJsonObject();
  return apps.at(index).toObject();
}

bool HostManager::setCoverEntry(int index, const QString &file, QString *message) {
  if (running() && streaming()) {
    if (message) *message = QStringLiteral("A Deck is streaming, and changing the games would end that. Try again afterwards.");
    return false;
  }
  const QJsonObject entry = appEntryAt(index);
  if (entry.isEmpty()) {
    if (message) *message = QStringLiteral("That game is no longer on offer.");
    return false;
  }
  const QString before = plainValue(entry.value(QStringLiteral("image-path")).toString());
  QJsonObject body;
  for (auto it = entry.begin(); it != entry.end(); ++it) {
    if (it.key() != QLatin1String("image-path")) body.insert(it.key(), it.value());
  }
  // The engine names an entry by its place in the list, and edits the one at
  // that place.
  body.insert(QStringLiteral("index"), index);
  if (!file.isEmpty()) body.insert(QStringLiteral("image-path"), escapeValue(file));
  const Answer saved = ask(QStringLiteral("/api/apps"), QStringLiteral("POST"), body, 20000);
  if (!saved.ok) {
    if (message) *message = saved.message;
    return false;
  }
  bool used = false;
  for (const QJsonValue &other : appsFromFile(appsPath())) {
    if (plainValue(other.toObject().value(QStringLiteral("image-path")).toString()) == before) used = true;
  }
  if (!before.isEmpty() && !used && QFileInfo(before).absolutePath() == QFileInfo(coversDir()).absoluteFilePath()) {
    QFile::remove(before);
  }
  return true;
}

QString HostManager::findCoverFor(const QString &id, const QString &name, const QString &preferred) {
  const auto steamMatch = QRegularExpression(QStringLiteral("^steam:(\\d+)$")).match(id);
  QString error;
  auto saveFromFile = [&](const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QString();
    return saveCoverData(id, file.readAll(), &error);
  };
  if (steamMatch.hasMatch()) {
    if (!preferred.isEmpty() && isFile(preferred)) {
      const QString saved = saveFromFile(preferred);
      if (!saved.isEmpty()) return saved;
    }
    const QByteArray own = steamPicture(steamMatch.captured(1));
    if (!own.isEmpty()) {
      const QString saved = saveCoverData(id, own, &error);
      if (!saved.isEmpty()) return saved;
    }
  }
  QStringList names{name};
  QString edition = name;
  edition.remove(QRegularExpression(QStringLiteral("[\\s:\\x{2013}-]+(the )?[\\w' ]*\\bedition$"),
                                    QRegularExpression::CaseInsensitiveOption));
  if (!edition.trimmed().isEmpty() && edition != name) names << edition.trimmed();
  const QString shop = id.section(QLatin1Char(':'), 0, 0);
  const QString number = id.section(QLatin1Char(':'), 1);
  int shopId = 0;
  if (shop == QLatin1String("steam")) shopId = 1;
  else if (shop == QLatin1String("gog")) shopId = 5;
  else if (shop == QLatin1String("xbox")) shopId = 11;
  else if (shop == QLatin1String("epic")) shopId = 26;
  auto closeText = [](const QString &value) { return QString(value).remove(QLatin1Char(' ')); };
  for (const QString &wanted : names) {
    const QString wantedPlain = plainName(wanted);
    if (wantedPlain.isEmpty()) continue;
    const QList<DbEntry> listed = dbPart(wanted);
    QList<DbEntry> same;
    for (const DbEntry &game : listed) {
      if (game.plain == wantedPlain) same << game;
    }
    if (same.isEmpty()) {
      for (const DbEntry &game : listed) {
        if (closeText(game.plain) == closeText(wantedPlain)) same << game;
      }
    }
    if (same.isEmpty()) continue;
    if (same.size() > 24) same = same.mid(0, 24);
    const QList<DbDetail> found = dbDetails(same, 24);
    if (found.isEmpty()) continue;
    DbDetail best;
    int bestScore = -1;
    for (const DbDetail &game : found) {
      int score = game.shops.size();
      bool hasShop = false;
      bool hasNumber = false;
      for (const auto &entry : game.shops) {
        if (entry.first == shopId) {
          hasShop = true;
          if (!number.isEmpty() && entry.second == number) hasNumber = true;
        }
      }
      if (hasNumber) score += 2000;
      if (hasShop) score += 1000;
      if (score > bestScore) {
        bestScore = score;
        best = game;
      }
    }
    if (best.url.isEmpty()) continue;
    const WebResult picture = httpGetText(best.url, 20000, 24 * 1024 * 1024);
    if (picture.ok) {
      const QString saved = saveCoverData(id, picture.body, &error);
      if (!saved.isEmpty()) return saved;
    }
  }
  if (!steamMatch.hasMatch() && !preferred.isEmpty() && isFile(preferred)) {
    const QString saved = saveFromFile(preferred);
    if (!saved.isEmpty()) return saved;
  }
  return QString();
}

QList<HostManager::CoverChoice> HostManager::searchCovers(int index, const QString &query, QString *message) {
  QList<CoverChoice> out;
  const QJsonObject entry = appEntryAt(index);
  if (entry.isEmpty()) {
    if (message) *message = QStringLiteral("That game is no longer on offer.");
    return out;
  }
  QString name;
  const QString id = coverGameId(entry, &name);
  const QString typed = query.trimmed().isEmpty() ? name : query.trimmed().left(100);
  coverUrls_.clear();
  const auto steamMatch = QRegularExpression(QStringLiteral("^steam:(\\d+)$")).match(id);
  if (steamMatch.hasMatch() && typed == name) {
    const QString url = steamPictureUrl(steamMatch.captured(1));
    const WebResult own = httpGetText(url, 15000, 24 * 1024 * 1024);
    if (own.ok && !own.body.isEmpty()) {
      CoverChoice choice;
      choice.key = QStringLiteral("steam");
      choice.name = QStringLiteral("From Steam");
      choice.thumb = url;
      coverUrls_.insert(choice.key, url);
      out.append(choice);
    }
  }
  for (const DbDetail &detail : dbSearch(typed)) {
    CoverChoice choice;
    choice.key = detail.key;
    choice.name = detail.name;
    choice.year = detail.year;
    choice.thumb = detail.thumb;
    coverUrls_.insert(detail.key, detail.url);
    out.append(choice);
  }
  return out;
}

bool HostManager::useCover(int index, const QString &key, QString *message) {
  const QString url = coverUrls_.value(key);
  if (url.isEmpty()) {
    if (message) *message = QStringLiteral("Search again: that cover is no longer listed.");
    return false;
  }
  const QJsonObject entry = appEntryAt(index);
  if (entry.isEmpty()) {
    if (message) *message = QStringLiteral("That game is no longer on offer.");
    return false;
  }
  QString name;
  const QString id = coverGameId(entry, &name);
  const WebResult picture = httpGetText(url, 20000, 24 * 1024 * 1024);
  if (!picture.ok) {
    if (message) *message = QStringLiteral("The picture could not be used: %1.").arg(picture.error);
    return false;
  }
  QString error;
  const QString file = saveCoverData(id, picture.body, &error);
  if (file.isEmpty()) {
    if (message) *message = QStringLiteral("The picture could not be used: %1.").arg(error);
    return false;
  }
  return setCoverEntry(index, file, message);
}

bool HostManager::setCoverFile(int index, const QString &file, QString *message) {
  const QJsonObject entry = appEntryAt(index);
  if (entry.isEmpty()) {
    if (message) *message = QStringLiteral("That game is no longer on offer.");
    return false;
  }
  QString name;
  const QString id = coverGameId(entry, &name);
  QFile picture(file);
  if (!picture.open(QIODevice::ReadOnly)) {
    if (message) *message = QStringLiteral("That picture could not be read.");
    return false;
  }
  QString error;
  const QString saved = saveCoverData(id, picture.readAll(), &error);
  if (saved.isEmpty()) {
    if (message) *message = QStringLiteral("The picture could not be used: %1.").arg(error);
    return false;
  }
  return setCoverEntry(index, saved, message);
}

bool HostManager::clearCover(int index, QString *message) {
  return setCoverEntry(index, QString(), message);
}

int HostManager::findMissingCovers(QString *message) {
  if (running() && streaming()) {
    if (message) *message = QStringLiteral("A Deck is streaming, and changing the games would end that. Try again afterwards.");
    return -1;
  }
  const QJsonArray apps = appsFromFile(appsPath());
  int found = 0;
  for (int i = 0; i < apps.size(); ++i) {
    const QJsonObject entry = apps.at(i).toObject();
    const QString image = plainValue(entry.value(QStringLiteral("image-path")).toString());
    bool hasArt = false;
    if (!image.isEmpty()) {
      hasArt = isFile(image) || isFile(QDir(engineDir()).filePath(QStringLiteral("assets/") + image));
    }
    if (hasArt) continue;
    QString name;
    const QString id = coverGameId(entry, &name);
    const QString file = findCoverFor(id, name);
    if (file.isEmpty()) continue;
    // Saving a cover makes the engine sort its list, so the place an entry
    // had when this started can be another game's by now.
    const QString entryName = plainValue(entry.value(QStringLiteral("name")).toString()).trimmed();
    int index = -1;
    const QJsonArray now = appsFromFile(appsPath());
    for (int at = 0; at < now.size(); ++at) {
      const QJsonObject candidate = now.at(at).toObject();
      if (coverGameId(candidate, nullptr) == id
          && plainValue(candidate.value(QStringLiteral("name")).toString()).trimmed() == entryName) {
        index = at;
        break;
      }
    }
    if (index >= 0 && setCoverEntry(index, file, nullptr)) found += 1;
  }
  return found;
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
    if (riotMatch.hasMatch()) {
      if (riotMatch.captured(2).compare(QStringLiteral("riot_client"), Qt::CaseInsensitive) != 0
          && isFile(riotMatch.captured(1))) {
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

  // Programs in the folders the user pointed Solstice at.
  for (const QJsonValue &value : arrayValue(root.value(QStringLiteral("folderGames")))) {
    const QJsonObject entry = value.toObject();
    const QString exe = entry.value(QStringLiteral("exe")).toString();
    if (exe.isEmpty() || !isFile(exe)) continue;
    const QString exeName = executableName(exe);
    if (helperProgram(exeName) || otherProgram(exeName)) continue;
    HostGame game;
    game.source = QStringLiteral("This PC");
    game.name = entry.value(QStringLiteral("name")).toString();
    if (game.name.trimmed().isEmpty()) game.name = QFileInfo(normalizedPath(exe)).completeBaseName();
    game.cmd = QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(normalizedPath(exe)));
    game.dir = normalizedPath(entry.value(QStringLiteral("dir")).toString());
    if (game.dir.isEmpty()) game.dir = QFileInfo(normalizedPath(exe)).absolutePath();
    game.folder = game.dir;
    game.id = QStringLiteral("pc:") + QString::fromLatin1(QCryptographicHash::hash(game.cmd.toLower().toUtf8(), QCryptographicHash::Sha256).toHex().left(12));
    game.maybe = true;
    add(game);
  }

  std::sort(games.begin(), games.end(), [](const HostGame &a, const HostGame &b) {
    if (a.maybe != b.maybe) return !a.maybe;
    const int order = QString::localeAwareCompare(a.name, b.name);
    return order == 0 ? a.id < b.id : order < 0;
  });
  scannedGames_ = games;
}
