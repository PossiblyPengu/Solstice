#pragma once

#include <QString>

// A saved PC is "host", or "host:port" when its engine's port was changed.
// The port is Sunshine's base one; its other ports are offsets from it.
namespace Address {

constexpr int kDefaultPort = 47989;

struct Parts {
  QString host;
  int port = kDefaultPort;
  bool hasPort = false;
};

inline Parts split(const QString &address) {
  Parts out;
  out.host = address;
  int colon = -1;
  if (address.startsWith(QLatin1Char('['))) {
    const int end = address.indexOf(QLatin1Char(']'));
    if (end < 0) return out;
    out.host = address.mid(1, end - 1);
    if (address.mid(end + 1).startsWith(QLatin1Char(':'))) colon = end + 1;
  } else if (address.count(QLatin1Char(':')) == 1) {
    colon = address.indexOf(QLatin1Char(':'));
    out.host = address.left(colon);
  }
  if (colon >= 0) {
    bool ok = false;
    const int port = address.mid(colon + 1).toInt(&ok);
    if (ok && port > 0 && port <= 65535) {
      out.port = port;
      out.hasPort = true;
    }
  }
  return out;
}

inline QString join(const QString &host, int port) {
  if (port == kDefaultPort) return host;
  const bool ipv6 = host.contains(QLatin1Char(':'));
  return (ipv6 ? QLatin1Char('[') + host + QLatin1Char(']') : host) + QLatin1Char(':') + QString::number(port);
}

} // namespace Address
