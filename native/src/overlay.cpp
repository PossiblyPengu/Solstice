#include "overlay.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace {
const char *kCardStyle = R"(
QWidget { background: transparent; }
QLabel#oname { font-family: "Outfit"; font-size: 20px; font-weight: 600; color: #f1f2f7; }
QLabel#elapsed { font-family: "Outfit"; font-size: 18px; font-weight: 600; color: #ffb938; }
QLabel#quiet { color: #a7afc8; font-size: 13px; }
QLabel#num { font-family: "Outfit"; font-size: 28px; font-weight: 600; color: #f1f2f7; }
QLabel#numLabel { color: #a7afc8; font-size: 12px; }
QPushButton { background: #222a43; color: #f1f2f7; border: 2px solid transparent; border-radius: 10px; padding: 8px 14px; font-weight: 600; }
QPushButton:hover { background: #303a5a; }
QPushButton:focus { border-color: #f1f2f7; }
QPushButton#plain { background: transparent; color: #a7afc8; padding: 4px 10px; }
QPushButton#plain:hover { background: #222a43; color: #f1f2f7; }
QPushButton#danger { background: #ff8566; color: #2b0d05; }
QPushButton#danger:hover { background: #ff9d84; }
QPushButton#op { padding: 10px 14px; border-radius: 12px; }
QPushButton#op[on="true"] { border-color: #ffb938; }
)";

void repolish(QWidget *widget) {
  widget->style()->unpolish(widget);
  widget->style()->polish(widget);
}

QPushButton *cardButton(const QString &text, const QString &kind, QWidget *parent) {
  auto *button = new QPushButton(text, parent);
  if (!kind.isEmpty()) button->setObjectName(kind);
  button->setCursor(Qt::PointingHandCursor);
  button->setFocusPolicy(Qt::StrongFocus);
  return button;
}

QString formatElapsed(qint64 seconds) {
  if (seconds < 0) seconds = 0;
  if (seconds >= 3600) {
    return QStringLiteral("%1:%2:%3").arg(seconds / 3600)
      .arg((seconds % 3600) / 60, 2, 10, QLatin1Char('0'))
      .arg(seconds % 60, 2, 10, QLatin1Char('0'));
  }
  return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}
} // namespace

OverlayWindow::OverlayWindow(QWidget *parent) : QWidget(parent) {
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
  setAttribute(Qt::WA_TranslucentBackground, true);
  setFixedSize(480, 322);
  setStyleSheet(QString::fromLatin1(kCardStyle));
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(26, 24, 26, 24);
  layout->setSpacing(10);
  auto *head = new QHBoxLayout();
  head->setSpacing(10);
  title_ = new QLabel(QStringLiteral("Stream"), this);
  title_->setObjectName(QStringLiteral("oname"));
  elapsed_ = new QLabel(QStringLiteral("0:00"), this);
  elapsed_->setObjectName(QStringLiteral("elapsed"));
  auto *close = cardButton(QStringLiteral("\u00d7"), QStringLiteral("plain"), this);
  connect(close, &QPushButton::clicked, this, &QWidget::hide);
  head->addWidget(title_, 1);
  head->addWidget(elapsed_);
  head->addWidget(close);
  layout->addLayout(head);
  status_ = new QLabel(QString(), this);
  status_->setObjectName(QStringLiteral("quiet"));
  layout->addWidget(status_);
  layout->addSpacing(4);
  auto *presets = new QHBoxLayout();
  presets->setSpacing(10);
  handheld_ = cardButton(QStringLiteral("Handheld"), QStringLiteral("op"), this);
  docked_ = cardButton(QStringLiteral("Docked"), QStringLiteral("op"), this);
  custom_ = cardButton(QStringLiteral("Custom"), QStringLiteral("op"), this);
  presets->addWidget(handheld_, 1);
  presets->addWidget(docked_, 1);
  presets->addWidget(custom_, 1);
  layout->addLayout(presets);
  auto *actions = new QHBoxLayout();
  actions->setSpacing(10);
  auto *stats = cardButton(QStringLiteral("Stats"), QString(), this);
  auto *quit = cardButton(QStringLiteral("Quit game"), QStringLiteral("danger"), this);
  auto *end = cardButton(QStringLiteral("End stream"), QStringLiteral("danger"), this);
  actions->addWidget(stats);
  actions->addStretch();
  actions->addWidget(quit);
  actions->addWidget(end);
  layout->addLayout(actions);
  connect(stats, &QPushButton::clicked, this, &OverlayWindow::statsRequested);
  connect(quit, &QPushButton::clicked, this, &OverlayWindow::quitRequested);
  connect(end, &QPushButton::clicked, this, &OverlayWindow::stopRequested);
  connect(handheld_, &QPushButton::clicked, this, [this]() { emit presetRequested(QStringLiteral("handheld")); });
  connect(docked_, &QPushButton::clicked, this, [this]() { emit presetRequested(QStringLiteral("docked")); });
  connect(custom_, &QPushButton::clicked, this, [this]() { emit presetRequested(QStringLiteral("custom")); });
}

void OverlayWindow::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setPen(QPen(QColor(48, 58, 90, 150), 1.0));
  painter.setBrush(QColor(14, 18, 32, 246));
  painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 18.0, 18.0);
}

void OverlayWindow::setSession(const QString &app, const QString &mode) {
  title_->setText(app);
  if (mode == QLatin1String("auto")) status_->setText(QStringLiteral("Automatic quality"));
  else if (mode == QLatin1String("handheld")) status_->setText(QStringLiteral("Handheld preset"));
  else if (mode == QLatin1String("docked")) status_->setText(QStringLiteral("Docked preset"));
  else if (mode == QLatin1String("custom")) status_->setText(QStringLiteral("Custom preset"));
  else status_->setText(QString());
  handheld_->setProperty("on", mode == QLatin1String("handheld"));
  docked_->setProperty("on", mode == QLatin1String("docked"));
  custom_->setProperty("on", mode == QLatin1String("custom"));
  repolish(handheld_);
  repolish(docked_);
  repolish(custom_);
}

void OverlayWindow::setElapsed(qint64 seconds) { elapsed_->setText(formatElapsed(seconds)); }

void OverlayWindow::setReconnect(int attempt) {
  status_->setText(QStringLiteral("Reconnecting… (%1 of 2)").arg(attempt));
}

void OverlayWindow::clearSession() {
  title_->setText(QStringLiteral("Stream"));
  elapsed_->setText(QStringLiteral("0:00"));
  status_->clear();
}

void OverlayWindow::mousePressEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton) {
    dragging_ = true;
    dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
  }
  QWidget::mousePressEvent(event);
}

void OverlayWindow::mouseMoveEvent(QMouseEvent *event) {
  if (dragging_ && (event->buttons() & Qt::LeftButton)) {
    move(event->globalPosition().toPoint() - dragOffset_);
    return;
  }
  QWidget::mouseMoveEvent(event);
}

void OverlayWindow::mouseReleaseEvent(QMouseEvent *event) {
  dragging_ = false;
  QWidget::mouseReleaseEvent(event);
}

StatsCard::StatsCard(QWidget *parent) : QWidget(parent) {
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
  setAttribute(Qt::WA_TranslucentBackground, true);
  setFixedSize(376, 196);
  setStyleSheet(QString::fromLatin1(kCardStyle));
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(26, 22, 26, 22);
  layout->setSpacing(10);
  auto *top = new QHBoxLayout();
  auto *caption = new QLabel(QStringLiteral("Stream stats"), this);
  caption->setObjectName(QStringLiteral("quiet"));
  auto *close = cardButton(QStringLiteral("\u00d7"), QStringLiteral("plain"), this);
  top->addWidget(caption);
  top->addStretch();
  top->addWidget(close);
  layout->addLayout(top);
  auto *numbers = new QHBoxLayout();
  numbers->setSpacing(16);
  auto addLabeled = [&](QLabel **value, const QString &unit) {
    auto *box = new QVBoxLayout();
    box->setSpacing(0);
    auto *big = new QLabel(QStringLiteral("—"), this);
    big->setObjectName(QStringLiteral("num"));
    auto *small = new QLabel(unit, this);
    small->setObjectName(QStringLiteral("numLabel"));
    box->addWidget(big);
    box->addWidget(small);
    numbers->addLayout(box, 1);
    *value = big;
  };
  addLabeled(&fps_, QStringLiteral("FPS"));
  addLabeled(&mbps_, QStringLiteral("Mbps"));
  addLabeled(&latency_, QStringLiteral("ms"));
  layout->addLayout(numbers);
  detail_ = new QLabel(QStringLiteral("Codec — · packet loss —"), this);
  detail_->setObjectName(QStringLiteral("quiet"));
  layout->addWidget(detail_);
  connect(close, &QPushButton::clicked, this, &QWidget::hide);
}

void StatsCard::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setPen(QPen(QColor(48, 58, 90, 150), 1.0));
  painter.setBrush(QColor(14, 18, 32, 246));
  painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 18.0, 18.0);
}

void StatsCard::setStats(const StatsInfo &stats) {
  fps_->setText(stats.hasFps ? QString::number(stats.fps, 'f', 0) : QStringLiteral("—"));
  mbps_->setText(stats.hasMbps ? QString::number(stats.mbps, 'f', 1) : QStringLiteral("—"));
  latency_->setText(stats.hasMs ? QString::number(stats.ms, 'f', 0) : QStringLiteral("—"));
  detail_->setText(QStringLiteral("Codec %1 · packet loss %2")
    .arg(stats.codec.isEmpty() ? QStringLiteral("—") : stats.codec)
    .arg(stats.hasLoss ? QString::number(stats.loss, 'f', 2) + QLatin1Char('%') : QStringLiteral("—")));
}

void StatsCard::mousePressEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton) {
    dragging_ = true;
    dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
  }
  QWidget::mousePressEvent(event);
}

void StatsCard::mouseMoveEvent(QMouseEvent *event) {
  if (dragging_ && (event->buttons() & Qt::LeftButton)) {
    move(event->globalPosition().toPoint() - dragOffset_);
    return;
  }
  QWidget::mouseMoveEvent(event);
}

void StatsCard::mouseReleaseEvent(QMouseEvent *event) {
  dragging_ = false;
  QWidget::mouseReleaseEvent(event);
}
