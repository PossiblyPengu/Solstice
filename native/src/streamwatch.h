#pragma once

#include <QtGlobal>

// Watches the latency and packet loss a stream reports and decides when the
// connection has been poor long enough to warn about, and when it has been good
// long enough that a warning makes sense again.
class StreamWatch {
public:
  static constexpr double MaxLoss = 2.0;   // percent
  static constexpr double MaxMs = 80.0;    // round-trip, milliseconds
  static constexpr qint64 PoorForMs = 5000;   // poor this long → warn once
  static constexpr qint64 GoodForMs = 10000;  // good this long → armed again

  // Drops whatever was being counted: a new stream, a reconnect or a preset
  // switch starts the check from nothing.
  void reset();
  // Feeds the values the engine just reported, at `nowMs` on any steady clock in
  // milliseconds. Returns true at the one reading where the user should be told.
  bool feed(qint64 nowMs, bool hasLoss, double lossPercent, bool hasMs, double ms);

private:
  qint64 poorSince_ = -1;
  qint64 goodSince_ = -1;
  bool warned_ = false;
};
