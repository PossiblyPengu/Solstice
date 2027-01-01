#include "moonconfig.h"

#include "address.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <cctype>

namespace {

const char *kFlatpakId = "com.moonlight_stream.Moonlight";
const char *kPlace = "Moonlight Game Streaming Project/Moonlight.conf";
const char *kAddressKeys[] = {"manualaddress", "localaddress", "remoteaddress", "ipv6address"};

QList<QByteArray> readLines(const QString &where) {
  QList<QByteArray> lines;
  QFile file(where);
  if (!file.open(QIODevice::ReadOnly)) return lines;
  const QByteArray data = file.readAll();
  for (QByteArray line : data.split('\n')) {
    if (line.endsWith('\r')) line.chop(1);
    lines.append(line);
  }
  return lines;
}

struct Section {
  bool found = false;
  int start = -1;
  int end = -1;
};

Section sectionOf(const QList<QByteArray> &lines, const QByteArray &name) {
  Section found;
  const QByteArray heading = '[' + name.toLower() + ']';
  for (int i = 0; i < lines.size(); ++i) {
    if (lines.at(i).trimmed().toLower() == heading) {
      found.start = i;
      break;
    }
  }
  if (found.start < 0) return found;
  found.found = true;
  int end = lines.size();
  for (int i = found.start + 1; i < lines.size(); ++i) {
    if (QRegularExpression(QStringLiteral("^\\s*\\[.*\\]\\s*$")).match(QString::fromLatin1(lines.at(i))).hasMatch()) {
      end = i;
      break;
    }
  }
  while (end > found.start + 1 && lines.at(end - 1).trimmed().isEmpty()) end -= 1;
  found.end = end;
  return found;
}

QHash<QByteArray, QByteArray> valuesOf(const QList<QByteArray> &lines, const QByteArray &name) {
  QHash<QByteArray, QByteArray> out;
  const Section found = sectionOf(lines, name);
  if (!found.found) return out;
  for (int i = found.start + 1; i < found.end; ++i) {
    const int equals = lines.at(i).indexOf('=');
    if (equals > 0) out.insert(lines.at(i).left(equals).trimmed(), lines.at(i).mid(equals + 1).trimmed());
  }
  return out;
}

struct Located {
  QByteArray list;
  QHash<QByteArray, QByteArray> entries;
  int size = 0;
  int number = -1;
};

bool sameText(const QByteArray &a, const QByteArray &b) {
  return !b.isEmpty() && a.toLower() == b.toLower();
}

Located locate(const QList<QByteArray> &lines, const QString &address, const QString &uid) {
  Located out;
  out.list = "hosts";
  for (const char *name : {"hostsbackup", "hosts"}) {
    const QHash<QByteArray, QByteArray> entries = valuesOf(lines, name);
    if (entries.value("size").toInt() > 0) {
      out.list = name;
      break;
    }
  }
  out.entries = valuesOf(lines, out.list);
  out.size = out.entries.value("size").toInt();
  const QStringList addressKeys = {QStringLiteral("manualaddress"), QStringLiteral("localaddress"),
                                   QStringLiteral("remoteaddress"), QStringLiteral("ipv6address")};
  const QByteArray wantedUid = uid.toLatin1();
  const QByteArray wantedAddress = Address::split(address).host.toLatin1();
  auto is = [&](int number, const char *key, const QByteArray &value) {
    const QByteArray raw = out.entries.value(QByteArray::number(number) + '\\' + key);
    return sameText(MoonConfig::decode(raw), value);
  };
  for (int number = 1; number <= out.size && out.number < 0; ++number) {
    if (is(number, "uuid", wantedUid)) out.number = number;
  }
  if (out.number < 0) {
    for (int number = 1; number <= out.size && out.number < 0; ++number) {
      const bool hasId = uid.isEmpty() || !MoonConfig::decode(out.entries.value(QByteArray::number(number) + "\\serverid")).isEmpty();
      if (!hasId) continue;
      for (const QString &key : addressKeys) {
        if (is(number, key.toLatin1().constData(), wantedAddress)) {
          out.number = number;
          break;
        }
      }
    }
  }
  return out;
}

} // namespace

namespace MoonConfig {

QString file(bool flatpak) {
#ifdef Q_OS_WIN
  Q_UNUSED(flatpak);
  return QString();
#else
  if (flatpak) {
    return QDir::home().filePath(QStringLiteral(".var/app/") + QString::fromLatin1(kFlatpakId)
                                 + QStringLiteral("/config/") + QString::fromLatin1(kPlace));
  }
  QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
  if (base.isEmpty()) base = QDir::home().filePath(QStringLiteral(".config"));
  return QDir(base).filePath(QString::fromLatin1(kPlace));
#endif
}

QByteArray decode(const QByteArray &raw) {
  QByteArray text;
  text.reserve(raw.size());
  for (int at = 0; at < raw.size(); at += 1) {
    const char ch = raw.at(at);
    if (ch == '"') continue;
    if (ch != '\\') {
      text.append(ch);
      continue;
    }
    at += 1;
    if (at >= raw.size()) break;
    const char code = raw.at(at);
    if (code == 'x') {
      int digits = 0;
      unsigned int value = 0;
      while (at + 1 + digits < raw.size()) {
        const char digit = raw.at(at + 1 + digits);
        int nibble = -1;
        if (digit >= '0' && digit <= '9') nibble = digit - '0';
        else if (digit >= 'a' && digit <= 'f') nibble = digit - 'a' + 10;
        else if (digit >= 'A' && digit <= 'F') nibble = digit - 'A' + 10;
        if (nibble < 0) break;
        value = (value << 4) | static_cast<unsigned int>(nibble);
        digits += 1;
      }
      text.append(static_cast<char>(value & 0xFF));
      at += digits;
      continue;
    }
    switch (code) {
    case 'a': text.append('\a'); break;
    case 'b': text.append('\b'); break;
    case 'f': text.append('\f'); break;
    case 'n': text.append('\n'); break;
    case 'r': text.append('\r'); break;
    case 't': text.append('\t'); break;
    case 'v': text.append('\v'); break;
    case '0': text.append('\0'); break;
    default: text.append(code); break;
    }
  }
  if (text.startsWith("@ByteArray(") && text.endsWith(')')) {
    return text.mid(11, text.size() - 12);
  }
  return text;
}

QByteArray encode(const QByteArray &value) {
  // QSettings reads \x escapes as characters, so non-ASCII text is written
  // that way: the bytes of UTF-8 would come back as the wrong characters.
  const QString text = QString::fromUtf8(value);
  QByteArray out;
  out.append('"');
  bool afterNumber = false;
  for (const QChar character : text) {
    const ushort unit = character.unicode();
    if (unit == '\n') {
      out.append("\\n");
      afterNumber = false;
    } else if (unit == '"' || unit == '\\') {
      out.append('\\');
      out.append(static_cast<char>(unit));
      afterNumber = false;
    } else if (unit < 0x20 || unit > 0x7e
               || (afterNumber && unit < 0x80 && std::isxdigit(static_cast<unsigned char>(unit)))) {
      out.append("\\x");
      out.append(QByteArray::number(static_cast<unsigned int>(unit), 16));
      afterNumber = true;
    } else {
      out.append(static_cast<char>(unit));
      afterNumber = false;
    }
  }
  out.append('"');
  return out;
}

QByteArray encodeBytes(const QByteArray &value) {
  return encode(QByteArray("@ByteArray(") + value + ')');
}

bool identity(const QString &where, QByteArray *certificate, QByteArray *key) {
  if (where.isEmpty()) return false;
  const QHash<QByteArray, QByteArray> general = valuesOf(readLines(where), "general");
  const QByteArray cert = decode(general.value("certificate"));
  const QByteArray privateKey = decode(general.value("key"));
  if (!cert.contains("BEGIN CERTIFICATE") || !privateKey.contains("PRIVATE KEY")) return false;
  if (certificate) *certificate = cert;
  if (key) *key = privateKey;
  return true;
}

QByteArray computerCertificate(const QString &where, const QString &address, const QString &uid) {
  if (where.isEmpty()) return QByteArray();
  const Located located = locate(readLines(where), address, uid);
  if (located.number < 0) return QByteArray();
  const QByteArray certificate = decode(located.entries.value(
    QByteArray::number(located.number) + "\\srvcert"));
  return certificate.contains("BEGIN CERTIFICATE") ? certificate : QByteArray();
}

bool saveComputer(const QString &where, const QString &address, int port, const QString &uid,
                  const QString &name, const QByteArray &certificate) {
  if (where.isEmpty()) return false;
  QList<QByteArray> lines = readLines(where);
  Located located = locate(lines, address, uid);
  Section place = sectionOf(lines, located.list);
  if (!place.found) {
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
    lines.append(QByteArray());
    lines.append('[' + located.list + ']');
    lines.append("size=0");
    lines.append(QByteArray());
    place = sectionOf(lines, located.list);
    if (!place.found) return false;
  }
  auto set = [&](const QByteArray &key, const QByteArray &value) {
    for (int i = place.start + 1; i < place.end; ++i) {
      const int equals = lines.at(i).indexOf('=');
      if (equals > 0 && lines.at(i).left(equals).trimmed() == key) {
        lines[i] = key + '=' + value;
        return;
      }
    }
    lines.insert(place.end, key + '=' + value);
    place.end += 1;
  };
  const int target = located.number > 0 ? located.number : located.size + 1;
  if (located.number < 0) {
    const QByteArray prefix = QByteArray::number(target) + '\\';
    set(prefix + "hostname", encode((name.isEmpty() ? address : name).toLatin1()));
    set(prefix + "uuid", encode(uid.toLatin1()));
    set(prefix + "manualaddress", encode(Address::split(address).host.toLatin1()));
    set(prefix + "manualport", QByteArray::number(port));
    set("size", QByteArray::number(target));
  }
  set(QByteArray::number(target) + "\\srvcert", encodeBytes(certificate));

  const QString temporary = where + QStringLiteral(".solstice");
  QDir().mkpath(QFileInfo(where).absolutePath());
  QFile::Permissions permissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
  if (QFileInfo::exists(where)) permissions = QFile::permissions(where);
  QFile output(temporary);
  if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  QByteArray data;
  for (int i = 0; i < lines.size(); ++i) {
    if (i > 0) data.append('\n');
    data.append(lines.at(i));
  }
  output.write(data);
  output.close();
  QFile::setPermissions(temporary, permissions);
  QFile::remove(where);
  return QFile::rename(temporary, where);
}

} // namespace MoonConfig
