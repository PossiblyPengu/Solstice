#include "steam.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <cstring>
#include <memory>

namespace {
struct Field;
using Entry = QMap<QString, Field>;

struct Field {
  quint8 type = 0;
  QString text;
  quint64 raw = 0;
  std::shared_ptr<Entry> children;
};

using Entries = QMap<QString, Entry>;

quint32 crc32(const QByteArray &bytes) {
  static quint32 table[256];
  static bool ready = false;
  if (!ready) {
    ready = true;
    for (int n = 0; n < 256; ++n) {
      quint32 c = static_cast<quint32>(n);
      for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
      table[n] = c;
    }
  }
  quint32 crc = 0xffffffffu;
  for (char byte : bytes) crc = table[(crc ^ static_cast<quint8>(byte)) & 0xff] ^ (crc >> 8);
  return crc ^ 0xffffffffu;
}

bool readString(const QByteArray &buffer, int &offset, QString *out) {
  const int end = buffer.indexOf('\0', offset);
  if (end < 0) return false;
  *out = QString::fromUtf8(buffer.mid(offset, end - offset));
  offset = end + 1;
  return true;
}

bool readMap(const QByteArray &buffer, int &offset, Entry &map) {
  while (offset < buffer.size()) {
    const quint8 type = static_cast<quint8>(buffer.at(offset++));
    if (type == 0x08) return true;
    QString key;
    if (!readString(buffer, offset, &key)) return false;
    Field field;
    field.type = type;
    if (type == 0x00) {
      field.children = std::make_shared<Entry>();
      if (!readMap(buffer, offset, *field.children)) return false;
    } else if (type == 0x01) {
      if (!readString(buffer, offset, &field.text)) return false;
    } else if (type == 0x02 || type == 0x03) {
      if (offset + 4 > buffer.size()) return false;
      quint32 value = 0;
      memcpy(&value, buffer.constData() + offset, 4);
      offset += 4;
      field.raw = value;
    } else if (type == 0x07) {
      if (offset + 8 > buffer.size()) return false;
      memcpy(&field.raw, buffer.constData() + offset, 8);
      offset += 8;
    } else {
      return false;
    }
    map.insert(key, field);
  }
  return false;
}

void writeField(QByteArray &out, const QString &key, const Field &field);

QByteArray writeMap(const Entry &map) {
  QByteArray out;
  for (auto it = map.begin(); it != map.end(); ++it) writeField(out, it.key(), it.value());
  out.append('\x08');
  return out;
}

void writeField(QByteArray &out, const QString &key, const Field &field) {
  out.append(static_cast<char>(field.type));
  out.append(key.toUtf8());
  out.append('\0');
  if (field.type == 0x00) {
    out.append(writeMap(field.children ? *field.children : Entry{}));
  } else if (field.type == 0x01) {
    out.append(field.text.toUtf8());
    out.append('\0');
  } else if (field.type == 0x02 || field.type == 0x03) {
    const quint32 value = static_cast<quint32>(field.raw);
    out.append(reinterpret_cast<const char *>(&value), 4);
  } else if (field.type == 0x07) {
    out.append(reinterpret_cast<const char *>(&field.raw), 8);
  }
}

QByteArray serialize(const Entries &entries) {
  QByteArray out;
  out.append('\0');
  out.append("shortcuts");
  out.append('\0');
  for (auto it = entries.begin(); it != entries.end(); ++it) {
    out.append('\0');
    out.append(it.key().toUtf8());
    out.append('\0');
    out.append(writeMap(it.value()));
  }
  out.append('\x08');
  return out;
}

bool readShortcuts(const QString &path, Entries *entries) {
  QFile file(path);
  if (!file.exists()) return true;
  if (!file.open(QIODevice::ReadOnly)) return false;
  const QByteArray buffer = file.readAll();
  if (buffer.isEmpty()) return true;
  int offset = 0;
  if (static_cast<quint8>(buffer.at(offset++)) != 0x00) return false;
  QString root;
  if (!readString(buffer, offset, &root) || root != QLatin1String("shortcuts")) return false;
  Entry map;
  if (!readMap(buffer, offset, map)) return false;
  for (auto it = map.begin(); it != map.end(); ++it) {
    if (it.value().type != 0x00 || !it.value().children) return false;
    entries->insert(it.key(), *it.value().children);
  }
  return true;
}

QString entryString(const Entry &entry, const QString &key) {
  const auto it = entry.constFind(key);
  if (it == entry.constEnd() || it.value().type != 0x01) return QString();
  return it.value().text;
}

void setString(Entry &entry, const QString &key, const QString &value) {
  Field field;
  field.type = 0x01;
  field.text = value;
  entry.insert(key, field);
}

void setInt(Entry &entry, const QString &key, quint32 value) {
  Field field;
  field.type = 0x02;
  field.raw = value;
  entry.insert(key, field);
}

QStringList steamRoots() {
  QStringList roots;
  const QString testRoot = qEnvironmentVariable("SOLSTICE_STEAM_DIR");
  if (!testRoot.isEmpty()) return {testRoot};
#ifdef Q_OS_WIN
  QString programFiles = qEnvironmentVariable("ProgramFiles(x86)");
  if (programFiles.isEmpty()) programFiles = qEnvironmentVariable("ProgramFiles", QStringLiteral("C:/Program Files (x86)"));
  roots << QDir(programFiles).filePath(QStringLiteral("Steam"));
  const QString local = qEnvironmentVariable("LOCALAPPDATA");
  if (!local.isEmpty()) roots << QDir(local).filePath(QStringLiteral("Steam"));
#else
  const QString home = QDir::homePath();
  roots << QDir(home).filePath(QStringLiteral(".local/share/Steam"))
        << QDir(home).filePath(QStringLiteral(".steam/steam"))
        << QDir(home).filePath(QStringLiteral(".var/app/com.valvesoftware.Steam/.local/share/Steam"));
#endif
  return roots;
}

QString findShortcutsFile() {
  for (const QString &root : steamRoots()) {
    const QDir userdata(QDir(root).filePath(QStringLiteral("userdata")));
    if (!userdata.exists()) continue;
    QString bestFile;
    qint64 bestTime = -1;
    for (const QString &account : userdata.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      const QDir config(userdata.filePath(account + QStringLiteral("/config")));
      if (!config.exists()) continue;
      const QFileInfo local(config.filePath(QStringLiteral("localconfig.vdf")));
      const qint64 mtime = local.exists() ? local.lastModified().toMSecsSinceEpoch() : -1;
      if (bestFile.isEmpty() || mtime > bestTime) {
        bestTime = mtime;
        bestFile = config.filePath(QStringLiteral("shortcuts.vdf"));
      }
    }
    if (!bestFile.isEmpty()) return bestFile;
  }
  return QString();
}

QString encodeApp(const QString &name) {
  return QString::fromLatin1(name.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QString decodeApp(const QString &value) {
  return QString::fromUtf8(QByteArray::fromBase64(value.toLatin1(), QByteArray::Base64UrlEncoding));
}

QString hostOf(const Entry &entry) {
  const QRegularExpression match(QStringLiteral("(?:^|\\s)--solstice-host=([^\\s\"']+)"));
  const auto found = match.match(entryString(entry, QStringLiteral("LaunchOptions")));
  return found.hasMatch() ? found.captured(1) : QString();
}

QString appOf(const Entry &entry) {
  const QRegularExpression match(QStringLiteral("(?:^|\\s)--solstice-app=([^\\s\"']+)"));
  const auto found = match.match(entryString(entry, QStringLiteral("LaunchOptions")));
  return found.hasMatch() ? decodeApp(found.captured(1)) : QString();
}

bool writeShortcuts(const QString &path, const Entries &entries) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  if (QFile::exists(path) && !QFile::exists(path + QStringLiteral(".solstice-backup"))) {
    QFile::copy(path, path + QStringLiteral(".solstice-backup"));
  }
  QFile file(path + QStringLiteral(".solstice-tmp"));
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  file.write(serialize(entries));
  file.close();
  QFile::remove(path);
  return QFile::rename(path + QStringLiteral(".solstice-tmp"), path);
}

QString executablePath() {
  const QString appImage = qEnvironmentVariable("APPIMAGE");
  return appImage.isEmpty() ? QCoreApplication::applicationFilePath() : appImage;
}
} // namespace

bool addGameToSteam(const QString &hostId, const QString &appName, QString *message) {
  const QString file = findShortcutsFile();
  if (file.isEmpty()) {
    if (message) *message = QStringLiteral("Steam was not found on this machine.");
    return false;
  }
  Entries entries;
  if (!readShortcuts(file, &entries)) {
    if (message) *message = QStringLiteral("Steam’s shortcuts file could not be read.");
    return false;
  }
  const QString exe = executablePath();
  const QString name = QStringLiteral("Solstice: ") + appName;
  const QString launch = QStringLiteral("--solstice-host=%1 --solstice-app=%2").arg(hostId, encodeApp(appName));
  const quint32 appid = (crc32((exe + name).toUtf8()) | 0x80000000u);
  QString existingKey;
  for (auto it = entries.begin(); it != entries.end(); ++it) {
    if (hostOf(it.value()) == hostId && appOf(it.value()) == appName) {
      existingKey = it.key();
      break;
    }
  }
  Entry entry;
  if (!existingKey.isEmpty()) entry = entries.value(existingKey);
  setInt(entry, QStringLiteral("appid"), appid);
  setString(entry, QStringLiteral("AppName"), name);
  setString(entry, QStringLiteral("Exe"), exe);
  setString(entry, QStringLiteral("StartDir"), QFileInfo(exe).absolutePath());
  setString(entry, QStringLiteral("Icon"), QString());
  setString(entry, QStringLiteral("ShortcutPath"), QString());
  setString(entry, QStringLiteral("LaunchOptions"), launch);
  setInt(entry, QStringLiteral("IsHidden"), 0);
  setInt(entry, QStringLiteral("AllowDesktopConfig"), 1);
  setInt(entry, QStringLiteral("AllowOverlay"), 1);
  setInt(entry, QStringLiteral("OpenVR"), 0);
  setInt(entry, QStringLiteral("Devkit"), 0);
  setString(entry, QStringLiteral("DevkitGameID"), QString());
  setInt(entry, QStringLiteral("DevkitOverrideAppID"), 0);
  setInt(entry, QStringLiteral("LastPlayTime"), 0);
  setString(entry, QStringLiteral("FlatpakAppID"), QString());
  Field tags;
  tags.type = 0x00;
  tags.children = std::make_shared<Entry>();
  entry.insert(QStringLiteral("tags"), tags);
  if (existingKey.isEmpty()) {
    int next = 0;
    for (const QString &key : entries.keys()) {
      bool ok = false;
      const int number = key.toInt(&ok);
      if (ok && number >= next) next = number + 1;
    }
    existingKey = QString::number(next);
  }
  entries.insert(existingKey, entry);
  if (!writeShortcuts(file, entries)) {
    if (message) *message = QStringLiteral("Steam’s shortcuts file could not be written.");
    return false;
  }
  if (message) *message = QStringLiteral("%1 was added to Steam. Restart Steam to see it.").arg(name);
  return true;
}

bool removeHostSteamShortcuts(const QString &hostId) {
  const QString file = findShortcutsFile();
  if (file.isEmpty()) return true;
  Entries entries;
  if (!readShortcuts(file, &entries)) return false;
  Entries kept;
  int index = 0;
  bool removed = false;
  for (auto it = entries.begin(); it != entries.end(); ++it) {
    if (hostOf(it.value()) == hostId) {
      removed = true;
      continue;
    }
    kept.insert(QString::number(index++), it.value());
  }
  return !removed || writeShortcuts(file, kept);
}
