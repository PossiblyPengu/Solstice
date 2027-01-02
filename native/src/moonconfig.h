#pragma once

#include <QByteArray>
#include <QString>

// The settings store Solstice's embedded Moonlight engine keeps, and only the
// parts of it Solstice needs: the certificate this machine shows to a PC, and,
// for every PC it is paired with, the certificate that PC showed. Solstice
// pairs without the engine's window (gamestream.cpp): it reads the first from
// here and writes the second, so the engine knows the PC the next time it runs.
// Nothing else in the file is changed. The store is Solstice's own, so normal
// Moonlight installs on the device are left alone.
//
// The file is Qt's INI format. A list is kept as one section with numbered
// keys: `1\srvcert=...`, `2\srvcert=...` and `size=2`.
namespace MoonConfig {

// Where an engine of this kind keeps its settings, or empty where they are not
// in a file (Windows keeps them in the registry, and so does its engine).
QString file(bool flatpak);

QByteArray decode(const QByteArray &raw);
QByteArray encode(const QByteArray &value);
QByteArray encodeBytes(const QByteArray &value);

// What this machine is to a PC, or false before the engine has made it up:
// that happens the first time it runs.
bool identity(const QString &where, QByteArray *certificate, QByteArray *key);

// The certificate a paired PC showed, or empty for one that is not paired.
QByteArray computerCertificate(const QString &where, const QString &address, const QString &uid);

// Keep the certificate of a PC that was just paired. The engine must not be
// running: it would write its own idea of the list over this.
bool saveComputer(const QString &where, const QString &address, int port, const QString &uid,
                  const QString &name, const QByteArray &certificate);

} // namespace MoonConfig
