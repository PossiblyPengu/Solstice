#include "covers.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <memory>

namespace {

// The GameDB LizardByte publishes, a copy of IGDB's list as plain files, and
// the pictures at IGDB. No account and no key. The list is split by the first
// two letters of a game's name; what matches in such a part is found here, and
// only the entries that are are asked for.
const QString kGameDb = QStringLiteral("https://raw.githubusercontent.com/LizardByte/GameDB/gh-pages");
const QString kSteamPictures = QStringLiteral("https://shared.steamstatic.com/store_item_assets/steam/apps");

QString coverDir() {
#ifdef Q_OS_WIN
  QString base = qEnvironmentVariable("APPDATA");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/AppData/Roaming");
#else
  QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
#endif
  return QDir(base).filePath(QStringLiteral("Solstice/covers"));
}

QString cleanPart(const QString &value, const QString &fallback) {
  QString out = value;
  out.replace(QRegularExpression(QStringLiteral("[^\\w.-]+")), QStringLiteral("-"));
  out = out.left(60);
  return out.isEmpty() ? fallback : out;
}

} // namespace

namespace Covers {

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

WebResult httpGetText(const QString &url, int timeoutMs, int limit) {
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

QString steamPictureUrl(const QString &appId) {
  return QStringLiteral("%1/%2/library_600x900.jpg").arg(kSteamPictures, QString::number(appId.toLongLong()));
}

QByteArray steamPicture(const QString &appId) {
  if (appId.isEmpty()) return QByteArray();
  const WebResult got = httpGetText(steamPictureUrl(appId), 15000, 24 * 1024 * 1024);
  return got.ok ? got.body : QByteArray();
}

QString saveCover(const QString &hostId, const QString &app, const QByteArray &data, QString *error) {
  QImage image = QImage::fromData(data);
  if (image.isNull()) {
    if (error) *error = QStringLiteral("it cannot be read");
    return QString();
  }
  if (image.height() > 1200) image = image.scaledToHeight(1200, Qt::SmoothTransformation);
  QByteArray png;
  QBuffer buffer(&png);
  if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
    if (error) *error = QStringLiteral("the picture could not be saved");
    return QString();
  }
  buffer.close();
  const QString folder = QDir(coverDir()).filePath(cleanPart(hostId, QStringLiteral("host")));
  if (!QDir().mkpath(folder)) {
    if (error) *error = QStringLiteral("the picture could not be saved");
    return QString();
  }
  const QString tag = QString::fromLatin1(QCryptographicHash::hash((hostId + QLatin1Char('\n') + app).toUtf8(),
                                                                  QCryptographicHash::Sha256).toHex().left(10));
  const QString file = QDir(folder).filePath(QStringLiteral("%1-%2.png").arg(cleanPart(app, QStringLiteral("game")), tag));
  QFile out(file);
  if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(png) != png.size()) {
    if (error) *error = QStringLiteral("the picture could not be saved");
    return QString();
  }
  out.close();
  return file;
}

} // namespace Covers
