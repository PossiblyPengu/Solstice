#include "battery.h"

#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QtMath>
#include <algorithm>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

QString readSmallFile(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return QString();
  return QString::fromLatin1(file.read(64)).trimmed();
}

bool readNumber(const QString &path, qint64 *out) {
  const QString text = readSmallFile(path);
  if (text.isEmpty()) return false;
  bool ok = false;
  const qint64 value = text.toLongLong(&ok);
  if (!ok || value < 0) return false;
  *out = value;
  return true;
}

int textWidth() {
  QFont font(QStringLiteral("Nunito"));
  font.setPixelSize(13);
  font.setWeight(QFont::DemiBold);
  return QFontMetrics(font).horizontalAdvance(QStringLiteral("100%"));
}

// The bolt inside the battery while it is charging.
QPainterPath boltPath() {
  QPainterPath path;
  path.moveTo(13.6, 4.4);
  path.lineTo(9.8, 10.6);
  path.lineTo(12.4, 10.6);
  path.lineTo(11.2, 17.6);
  path.lineTo(15.4, 10.2);
  path.lineTo(12.7, 10.2);
  path.closeSubpath();
  return path;
}

} // namespace

namespace Battery {

BatteryReading readDirectory(const QString &root) {
  BatteryReading reading;
  QDir dir(root);
  if (!dir.exists()) {
    reading.valid = true; // nothing here to read: no battery
    return reading;
  }
  QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
  // A machine's own battery comes before the ones peripherals report.
  std::stable_sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
    const bool aBattery = a.startsWith(QLatin1String("BAT"), Qt::CaseInsensitive);
    const bool bBattery = b.startsWith(QLatin1String("BAT"), Qt::CaseInsensitive);
    return aBattery && !bBattery;
  });
  for (const QString &name : names) {
    const QString path = dir.filePath(name);
    if (readSmallFile(path + QStringLiteral("/type")).compare(QLatin1String("Battery"), Qt::CaseInsensitive) != 0) {
      continue;
    }
    if (readSmallFile(path + QStringLiteral("/present")) == QLatin1String("0")) continue;
    reading.present = true;
    int percent = -1;
    const QString capacity = readSmallFile(path + QStringLiteral("/capacity"));
    if (!capacity.isEmpty()) {
      bool ok = false;
      const int value = capacity.toInt(&ok);
      if (ok) percent = qBound(0, value, 100);
    }
    if (percent < 0) {
      qint64 now = 0;
      qint64 full = 0;
      bool haveNow = readNumber(path + QStringLiteral("/energy_now"), &now);
      bool haveFull = readNumber(path + QStringLiteral("/energy_full"), &full);
      if (!haveNow || !haveFull) {
        now = 0;
        full = 0;
        haveNow = readNumber(path + QStringLiteral("/charge_now"), &now);
        haveFull = readNumber(path + QStringLiteral("/charge_full"), &full);
      }
      if (haveNow && haveFull && full > 0) percent = qBound(0, qRound(now * 100.0 / full), 100);
    }
    if (percent < 0) continue;
    reading.valid = true;
    reading.percent = percent;
    reading.charging = readSmallFile(path + QStringLiteral("/status"))
                         .compare(QLatin1String("Charging"), Qt::CaseInsensitive) == 0;
    return reading;
  }
  if (!reading.present) reading.valid = true; // no battery entries: no battery
  return reading;
}

BatteryReading read() {
#ifdef Q_OS_LINUX
  const QString override = qEnvironmentVariable("SOLSTICE_POWER_SUPPLY_DIR");
  return readDirectory(override.isEmpty() ? QStringLiteral("/sys/class/power_supply") : override);
#elif defined(Q_OS_WIN)
  BatteryReading reading;
  SYSTEM_POWER_STATUS status{};
  if (!GetSystemPowerStatus(&status)) {
    reading.present = true;
    reading.valid = false;
    return reading;
  }
  if (status.BatteryFlag != 255 && (status.BatteryFlag & 128)) {
    reading.present = false;
    reading.valid = true;
    return reading;
  }
  if (status.BatteryFlag == 255 || status.BatteryLifePercent == 255) {
    reading.present = true;
    reading.valid = false;
    return reading;
  }
  reading.present = true;
  reading.valid = true;
  reading.percent = qBound(0, static_cast<int>(status.BatteryLifePercent), 100);
  reading.charging = (status.BatteryFlag & 8) != 0;
  return reading;
#else
  BatteryReading reading;
  reading.present = false;
  reading.valid = true;
  return reading;
#endif
}

QString summary(int percent, bool charging) {
  const int level = qBound(0, percent, 100);
  return charging ? QStringLiteral("%1%, charging").arg(level)
                  : QStringLiteral("%1%").arg(level);
}

} // namespace Battery

BatteryIndicator::BatteryIndicator(QWidget *parent) : QWidget(parent) {
  setAttribute(Qt::WA_TransparentForMouseEvents, true);
  setFocusPolicy(Qt::NoFocus);
  setFixedSize(30 + textWidth() + 2, 22);
  hide();
}

QSize BatteryIndicator::sizeHint() const {
  return QSize(30 + textWidth() + 2, 22);
}

void BatteryIndicator::setBattery(bool present, int percent, bool charging) {
  present_ = present;
  percent_ = qBound(0, percent, 100);
  charging_ = charging;
  if (!present_) {
    hide();
    return;
  }
  setToolTip(QStringLiteral("Battery %1").arg(Battery::summary(percent_, charging_)));
  setAccessibleName(QStringLiteral("Battery %1").arg(Battery::summary(percent_, charging_)));
  show();
  update();
}

void BatteryIndicator::paintEvent(QPaintEvent *) {
  if (!present_) return;
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QColor ink = Theme::Muted;
  const QRectF body(1.0, 4.0, 21.0, 14.0);
  painter.setPen(QPen(ink, 1.6));
  painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(body, 3.0, 3.0);
  painter.setPen(Qt::NoPen);
  painter.setBrush(ink);
  painter.drawRoundedRect(QRectF(22.4, 8.0, 2.4, 6.0), 1.0, 1.0);
  const qreal innerLeft = body.left() + 2.4;
  const qreal innerRight = body.right() - 2.4;
  const qreal innerWidth = (innerRight - innerLeft) * percent_ / 100.0;
  if (innerWidth > 0.5) {
    painter.setBrush(charging_ ? Theme::Accent : ink);
    painter.drawRoundedRect(QRectF(innerLeft, body.top() + 2.4, innerWidth, body.height() - 4.8), 1.2, 1.2);
  }
  if (charging_) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::AccentInk);
    painter.drawPath(boltPath());
  }
  QFont font(QStringLiteral("Nunito"));
  font.setPixelSize(13);
  font.setWeight(QFont::DemiBold);
  painter.setFont(font);
  painter.setPen(ink);
  painter.drawText(QRect(30, 0, width() - 30, height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("%1%").arg(percent_));
}

BatteryMonitor::BatteryMonitor(QObject *parent) : QObject(parent) {
  timer_ = new QTimer(this);
  timer_->setInterval(30000);
  connect(timer_, &QTimer::timeout, this, &BatteryMonitor::refresh);
}

void BatteryMonitor::start() {
  if (!timer_->isActive()) timer_->start();
  QTimer::singleShot(0, this, &BatteryMonitor::refresh);
}

void BatteryMonitor::refresh() {
  const BatteryReading reading = Battery::read();
  if (!reading.valid) return; // keep the last value we had
  if (!reading.present) {
    if (!present_) return;
    present_ = false;
    percent_ = 0;
    charging_ = false;
    emit changed(false, 0, false);
    return;
  }
  const int percent = qBound(0, reading.percent, 100);
  if (present_ && percent_ == percent && charging_ == reading.charging) return;
  present_ = true;
  percent_ = percent;
  charging_ = reading.charging;
  emit changed(true, percent_, charging_);
}
