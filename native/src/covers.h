#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

// Finding a game's cover by name from the GameDB LizardByte publishes (a copy
// of IGDB's list as plain files) and the pictures at IGDB, and keeping a cover
// chosen on this Deck. Shared by the host's games screen and the Deck.
namespace Covers {

struct WebResult {
  bool ok = false;
  int status = 0;
  QByteArray body;
  QString error;
};

struct DbEntry {
  QString id;
  QString name;
  QString plain;
};

struct DbDetail {
  QString key;
  QString name;
  QString plain;
  QString year;
  QString thumb;
  QString url;
  QList<QPair<int, QString>> shops;
};

QString plainName(QString text);
WebResult httpGetText(const QString &url, int timeoutMs, int limit = 0);
QList<QByteArray> httpGetMany(const QStringList &urls, int timeoutMs);
QList<DbEntry> dbPart(const QString &text);
QList<DbDetail> dbDetails(const QList<DbEntry> &entries, int limit);
QList<DbDetail> dbSearch(const QString &text);
QString steamPictureUrl(const QString &appId);
QByteArray steamPicture(const QString &appId);

// Saves a picture (PNG or JPEG and anything else QImage reads) as a PNG in the
// covers folder of this Deck and returns its path.
QString saveCover(const QString &hostId, const QString &app, const QByteArray &data, QString *error = nullptr);

} // namespace Covers
