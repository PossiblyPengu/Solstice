#pragma once

#include "engine.h"

#include <QWidget>

class QLabel;
class QPushButton;

class OverlayWindow : public QWidget {
  Q_OBJECT
public:
  explicit OverlayWindow(QWidget *parent = nullptr);
  void setSession(const QString &app, const QString &mode);
  void setElapsed(qint64 seconds);
  void setReconnect(int attempt);
  void clearSession();

signals:
  void stopRequested();
  void quitRequested();
  void presetRequested(const QString &mode);
  void statsRequested();

protected:
  void mousePressEvent(QMouseEvent *event) override;

private:
  QLabel *title_;
  QLabel *elapsed_;
  QLabel *status_;
  QPushButton *handheld_;
  QPushButton *docked_;
  QPushButton *custom_;
  QPoint dragOffset_;
};

class StatsCard : public QWidget {
  Q_OBJECT
public:
  explicit StatsCard(QWidget *parent = nullptr);
  void setStats(const StatsInfo &stats);

protected:
  void mousePressEvent(QMouseEvent *event) override;

private:
  QLabel *fps_;
  QLabel *mbps_;
  QLabel *latency_;
  QLabel *detail_;
  QPoint dragOffset_;
};
