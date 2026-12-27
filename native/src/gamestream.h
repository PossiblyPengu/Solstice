#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <functional>

// Talking to a PC the way the streaming engine does, for what the engine only
// does with a window of its own on the screen: pairing with a PC, listing its
// games and their pictures, and closing the game that is open there.
//
// Pairing proves to both sides that the same PIN was typed on the PC as is
// shown here, and leaves each with the other's certificate. The PIN never goes
// over the network: it makes a key, and each side has to show it has that key.
// This is the handshake of Moonlight's nvpairingmanager.cpp, and what
// Sunshine's nvhttp.cpp answers.
//
// Every call here blocks; the engine runs them on a worker thread.
namespace Gamestream {

struct ServerInfo {
  QString uid;
  QString name;
  int game = 0;
  int securePort = 47984;
  bool valid = false;
};

struct Game {
  int id = 0;
  QString name;
};

// What this machine and the PC each showed the other, as kept in the engine's
// own settings file (moonconfig.cpp).
struct Known {
  QString address;
  int securePort = 47984;
  QString uid;
  QByteArray certificate;
  QByteArray key;
  QByteArray serverCertificate;
  bool valid = false;
};

struct PairResult {
  bool ok = false;
  QString reason;   // unreachable, denied, expired, busy, pin, twice, failed, cancelled
  QString message;
  int port = 47989;
  QString uid;
  QString name;
  QByteArray certificate;
};

QString machineName();

// The PC's id and name, or an invalid answer for anything that is not a
// streaming host or does not answer in time.
ServerInfo identify(const QString &address, int timeoutMs = 1500, int port = 47989);

// Whether the PC lets this machine in.
bool knows(const Known &known, QString *detail = nullptr);

// What the PC offers: [{ id, name }]. A game's id changes with its picture.
QList<Game> games(const Known &known, QString *error = nullptr);

// A game's picture as the PC has it, or empty when it has none to give.
QByteArray picture(const Known &known, int id, QString *error = nullptr);

// Ask a paired PC to close the game that is open on it.
bool closeGame(const Known &known, QString *error = nullptr);

// Pair with a PC. It waits for as long as the PC keeps the request open, which
// is until somebody types the PIN there; `cancelled` is asked now and then so
// that giving up here does not leave whoever typed the PIN waiting.
PairResult pair(const QString &address, const QString &pin, const QByteArray &certificate,
                const QByteArray &key, const QString &name, const std::function<bool()> &cancelled,
                int settleMs = 8000);

} // namespace Gamestream
