#include "streamlog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

namespace {
QString appDir() {
#ifdef Q_OS_WIN
  QString base = qEnvironmentVariable("APPDATA");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/AppData/Roaming");
#else
  QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
#endif
  return QDir(base).filePath(QStringLiteral("Solstice"));
}

QString logPath() {
  return QDir(appDir()).filePath(QStringLiteral("last-stream.log"));
}

QString reasonPath() {
  return QDir(appDir()).filePath(QStringLiteral("last-stream.json"));
}
} // namespace

namespace StreamLog {
QString path() {
  return logPath();
}

void begin() {
  QDir().mkpath(appDir());
  QFile file(logPath());
  if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.close();
  QFile::remove(reasonPath());
}

void append(const QByteArray &data) {
  if (data.isEmpty()) return;
  QDir().mkpath(appDir());
  const QString filePath = logPath();
  QFile file(filePath);
  const qint64 current = QFileInfo(filePath).size();
  if (current + data.size() <= MaxBytes) {
    if (file.open(QIODevice::WriteOnly | QIODevice::Append)) {
      file.write(data);
      file.close();
    }
    return;
  }
  QByteArray combined;
  if (file.open(QIODevice::ReadOnly)) {
    combined = file.read(MaxBytes);
    file.close();
  }
  combined.append(data);
  if (combined.size() > MaxBytes) {
    // Keep the newest output rather than stopping the log, since the reason a
    // stream failed is usually nearest its end. Trimming in bulk also keeps
    // once-full logs from being rewritten on every engine line.
    const int keep = static_cast<int>(MaxBytes * 3 / 4);
    combined = combined.right(keep);
    const int newline = static_cast<int>(combined.indexOf('\n'));
    if (newline >= 0 && newline < 4096) combined.remove(0, newline + 1);
  }
  if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    file.write(combined);
    file.close();
  }
}

void finish(const QString &reason) {
  QDir().mkpath(appDir());
  QFile file(reasonPath());
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
  file.write(QJsonDocument(QJsonObject{{QStringLiteral("reason"), reason}}).toJson(QJsonDocument::Compact));
  file.close();
}

QString read() {
  QFile file(logPath());
  if (!file.open(QIODevice::ReadOnly)) return QString();
  return QString::fromUtf8(file.readAll());
}

bool exists() {
  return QFileInfo::exists(logPath());
}

QString endReason() {
  QFile file(reasonPath());
  if (!file.open(QIODevice::ReadOnly)) return QString();
  return QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("reason")).toString();
}
} // namespace StreamLog
