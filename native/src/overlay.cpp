#include "overlay.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QStyle>
#include <QVBoxLayout>

namespace {
const char *kOverlayStyle = R"(
QWidget { background: #121a30; color: #eef2ff; font-family: sans-serif; }
QLabel#title { font-size: 20px; font-weight: 600; }
QLabel#elapsed { font-size: 34px; font-weight: 700; color: #ffb938; }
QLabel#status { color: #9aa7c7; font-size: 13px; }
QPushButton { background: #1c2745; color: #eef2ff; border: 1px solid #2b3a61; border-radius: 10px; padding: 10px 14px; font-size: 14px; font-weight: 600; }
QPushButton:hover, QPushButton:focus { background: #27365f; border-color: #ffb938; }
QPushButton#danger { background: #3a1f2a; border-color: #7b354a; }
QPushButton#danger:hover, QPushButton#danger:focus { background: #512a39; border-color: #ff7d91; }
QPushButton#on { border-color: #ffb938; background: #2b3154; }
)";

QPushButton *button(const QString &text, QWidget *parent) {
  auto *b = new QPushButton(text, parent);
  b->setCursor(Qt::PointingHandCursor);
  b->setFocusPolicy(Qt::StrongFocus);
  return b;
}
} // namespace

OverlayWindow::OverlayWindow(QWidget *parent) : QWidget(parent) {
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
  setAttribute(Qt::WA_TranslucentBackground, false);
  setFixedSize(460, 320);
  setStyleSheet(QString::fromLatin1(kOverlayStyle));
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(26, 24, 26, 24);
  layout->setSpacing(10);
  title_ = new QLabel(QStringLiteral("Stream"), this);
  title_->setObjectName(QStringLiteral("title"));
  elapsed_ = new QLabel(QStringLiteral("0:00"), this);
  elapsed_->setObjectName(QStringLiteral("elapsed"));
  status_ = new QLabel(QString(), this);
  status_->setObjectName(QStringLiteral("status"));
  layout->addWidget(title_);
  layout->addWidget(elapsed_);
  layout->addWidget(status_);
  auto *presets = new QHBoxLayout();
  handheld_ = button(QStringLiteral("Handheld"), this);
  docked_ = button(QStringLiteral("Docked"), this);
  custom_ = button(QStringLiteral("Custom"), this);
  presets->addWidget(handheld_);
  presets->addWidget(docked_);
  presets->addWidget(custom_);
  layout->addLayout(presets);
  auto *actions = new QHBoxLayout();
  auto *stats = button(QStringLiteral("Stats"), this);
  auto *quit = button(QStringLiteral("Quit game"), this);
  quit->setObjectName(QStringLiteral("danger"));
  auto *end = button(QStringLiteral("End stream"), this);
  end->setObjectName(QStringLiteral("danger"));
  actions->addWidget(stats);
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

void OverlayWindow::setSession(const QString &app, const QString &mode) {
  title_->setText(app);
  status_->setText(mode == QLatin1String("auto") ? QStringLiteral("Automatic quality") : QStringLiteral("%1 preset").arg(mode));
  handheld_->setObjectName(mode == QLatin1String("handheld") ? QStringLiteral("on") : QString());
  docked_->setObjectName(mode == QLatin1String("docked") ? QStringLiteral("on") : QString());
  custom_->setObjectName(mode == QLatin1String("custom") ? QStringLiteral("on") : QString());
  for (QWidget *widget : {static_cast<QWidget *>(handheld_), static_cast<QWidget *>(docked_), static_cast<QWidget *>(custom_)}) {
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
  }
}

void OverlayWindow::setElapsed(qint64 seconds) {
  if (seconds < 0) seconds = 0;
  elapsed_->setText(QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')));
}

void OverlayWindow::setReconnect(int attempt) {
  status_->setText(QStringLiteral("Reconnecting… (%1 of 2)").arg(attempt));
}

void OverlayWindow::clearSession() {
  title_->setText(QStringLiteral("Stream"));
  elapsed_->setText(QStringLiteral("0:00"));
  status_->clear();
}

void OverlayWindow::mousePressEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton) dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
  QWidget::mousePressEvent(event);
  if (event->button() == Qt::LeftButton) {
    // Dragging an always-on-top card is handled by move() below.
  }
}

StatsCard::StatsCard(QWidget *parent) : QWidget(parent) {
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
  setFixedSize(330, 190);
  setStyleSheet(QString::fromLatin1(kOverlayStyle));
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(20, 16, 20, 16);
  auto *top = new QHBoxLayout();
  auto *caption = new QLabel(QStringLiteral("Stream stats"), this);
  caption->setObjectName(QStringLiteral("status"));
  auto *close = button(QStringLiteral("×"), this);
  close->setFixedSize(32, 32);
  top->addWidget(caption);
  top->addStretch();
  top->addWidget(close);
  layout->addLayout(top);
  auto *numbers = new QHBoxLayout();
  auto addNumber = [&](const QString &value, const QString &label) {
    auto *box = new QVBoxLayout();
    auto *big = new QLabel(value, this);
    big->setStyleSheet(QStringLiteral("font-size: 28px; font-weight: 700;"));
    auto *small = new QLabel(label, this);
    small->setObjectName(QStringLiteral("status"));
    box->addWidget(big);
    box->addWidget(small);
    numbers->addLayout(box);
    return small;
  };
  fps_ = new QLabel(QStringLiteral("—"), this);
  mbps_ = new QLabel(QStringLiteral("—"), this);
  latency_ = new QLabel(QStringLiteral("—"), this);
  for (QLabel *value : {fps_, mbps_, latency_}) {
    value->setStyleSheet(QStringLiteral("font-size: 28px; font-weight: 700;"));
  }
  auto addLabeled = [&](QLabel *value, const QString &label) {
    auto *box = new QVBoxLayout();
    box->addWidget(value);
    auto *small = new QLabel(label, this);
    small->setObjectName(QStringLiteral("status"));
    box->addWidget(small);
    numbers->addLayout(box);
  };
  addLabeled(fps_, QStringLiteral("FPS"));
  addLabeled(mbps_, QStringLiteral("Mbps"));
  addLabeled(latency_, QStringLiteral("ms"));
  layout->addLayout(numbers);
  detail_ = new QLabel(QStringLiteral("Codec — · packet loss —"), this);
  detail_->setObjectName(QStringLiteral("status"));
  layout->addWidget(detail_);
  connect(close, &QPushButton::clicked, this, &QWidget::hide);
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
  if (event->button() == Qt::LeftButton) dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
  QWidget::mousePressEvent(event);
}
