#pragma once

#include <QObject>
#include <QSize>
#include <QString>
#include <QWidget>

class QTimer;

struct BatteryReading {
  bool present = false; // this machine has a battery
  bool valid = false;   // the level could be read this time
  int percent = 0;
  bool charging = false;
};

namespace Battery {
// Reads the device's battery once without waiting on anything: Linux's
// power_supply files, or Windows' power status. A failed read says valid is
// false so the caller can keep the value it last knew.
BatteryReading read();
// The same from a power_supply folder, so a fake one can stand in for a
// machine's battery in tests.
BatteryReading readDirectory(const QString &root);
// "82%" or "82%, charging", for a tooltip or a test.
QString summary(int percent, bool charging);
} // namespace Battery

// The charge beside the top bar's chips and the stream overlay's clock: a
// battery with its fill and a bolt while charging. Hidden without a battery.
class BatteryIndicator : public QWidget {
  Q_OBJECT
public:
  explicit BatteryIndicator(QWidget *parent = nullptr);
  void setBattery(bool present, int percent, bool charging);
  bool present() const { return present_; }
  int percent() const { return percent_; }
  bool charging() const { return charging_; }
  QSize sizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  bool present_ = false;
  int percent_ = 0;
  bool charging_ = false;
};

// Reads the battery when started and then every 30 seconds. An unreadable
// level keeps the last reading rather than blanking the indicator.
class BatteryMonitor : public QObject {
  Q_OBJECT
public:
  explicit BatteryMonitor(QObject *parent = nullptr);
  void start();
  void refresh();

signals:
  void changed(bool present, int percent, bool charging);

private:
  QTimer *timer_ = nullptr;
  bool present_ = false;
  int percent_ = 0;
  bool charging_ = false;
};
