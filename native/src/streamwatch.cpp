#include "streamwatch.h"

void StreamWatch::reset() {
  poorSince_ = -1;
  goodSince_ = -1;
  warned_ = false;
}

bool StreamWatch::feed(qint64 nowMs, bool hasLoss, double lossPercent, bool hasMs, double ms) {
  if (!hasLoss && !hasMs) {
    poorSince_ = goodSince_ = -1;
    return false;
  }
  const bool poor = (hasLoss && lossPercent > MaxLoss) || (hasMs && ms > MaxMs);
  if (poor) {
    goodSince_ = -1;
    if (warned_) return false;
    if (poorSince_ < 0) poorSince_ = nowMs;
    if (nowMs - poorSince_ < PoorForMs) return false;
    warned_ = true;
    poorSince_ = -1;
    return true;
  }
  // Good values: a poor stretch that never reached five seconds starts over,
  // and after a warning both values have to stay good for ten seconds first.
  poorSince_ = -1;
  if (!warned_) return false;
  if (!hasLoss || !hasMs) {
    goodSince_ = -1;
    return false;
  }
  if (goodSince_ < 0) goodSince_ = nowMs;
  if (nowMs - goodSince_ >= GoodForMs) {
    warned_ = false;
    goodSince_ = -1;
  }
  return false;
}
