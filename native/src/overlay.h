#pragma once

#include "engine.h"

#include <QWidget>

class BatteryIndicator;
class QLabel;
class QPushButton;

QString formatStreamTime(qint64 seconds);

class OverlayWindow : public QWidget {
  Q_OBJECT
public:
  explicit OverlayWindow(QWidget *parent = nullptr);
  void setSession(const QString &app, const QString &host, const QString &mode, const QString &detail);
  void setElapsed(qint64 seconds);
  void setBattery(bool present, int percent, bool charging);
  void refreshTheme();
  void setReconnect(int attempt);
  void setConfirmQuit(bool on) { confirmQuit_ = on; }
  void setShortcutHint(const QString &text);
  bool confirming() const { return confirmingQuit_ && confirm_ && confirm_->isVisible(); }
  void cancelConfirm() { hideConfirm(); }
  void clearSession();

signals:
  void stopRequested();
  void quitRequested();
  void presetRequested(const QString &mode);
  void statsRequested();
  void pasteRequested();

protected:
  void paintEvent(QPaintEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;

private:
  void showConfirm(bool quitting);
  void hideConfirm();
  void fitHeight();

  QLabel *title_;
  QLabel *host_;
  QLabel *elapsed_;
  BatteryIndicator *battery_;
  QLabel *status_;
  QLabel *presetDetail_;
  QLabel *shortcutHint_;
  QPushButton *handheld_;
  QPushButton *docked_;
  QPushButton *custom_;
  QWidget *actions_;
  QWidget *confirm_;
  QLabel *confirmText_;
  QPushButton *confirmCancel_ = nullptr;
  QPushButton *confirmButton_;
  bool confirmQuit_ = true;
  bool confirmingQuit_ = false;
  QPoint dragOffset_;
  bool dragging_ = false;
};

class StatsCard : public QWidget {
  Q_OBJECT
public:
  explicit StatsCard(QWidget *parent = nullptr);
  void setStats(const StatsInfo &stats);
  void refreshTheme();

protected:
  void paintEvent(QPaintEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;

private:
  QLabel *fps_;
  QLabel *mbps_;
  QLabel *latency_;
  QLabel *detail_;
  QPoint dragOffset_;
  bool dragging_ = false;
};

class NoticeCard : public QWidget {
  Q_OBJECT
public:
  explicit NoticeCard(QWidget *parent = nullptr);
  void showNotice(const QString &text);
  void refreshTheme();

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  QLabel *text_;
};
