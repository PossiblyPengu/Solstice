#pragma once

#include <QByteArray>
#include <QString>

namespace StreamLog {
// How much engine output is kept for the most recent stream.
inline constexpr qint64 MaxBytes = 512 * 1024;

QString path();
void begin();
void append(const QByteArray &data);
void finish(const QString &reason);
QString read();
bool exists();
QString endReason();
}
