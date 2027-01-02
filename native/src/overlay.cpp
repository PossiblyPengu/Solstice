#include "overlay.h"

#include "battery.h"
#include "theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace {
const char *kCardStyle = R"(
QWidget { background: transparent; color: @text; }
QLabel#oname { font-family: "Fraunces"; font-size: 24px; font-weight: 600; color: @text; }
QLabel#ohost { color: @muted; font-size: 15px; }
QLabel#elapsed { font-family: "Fraunces"; font-size: 20px; font-weight: 600; color: @accentDeep; }
QLabel#quiet { color: @muted; font-size: 14px; }
QLabel#padtext { color: @muted; font-size: 13px; font-weight: 700; }
QLabel#notice { color: @text; font-size: 15px; font-weight: 700; }
QLabel#num { font-family: "Fraunces"; font-size: 30px; font-weight: 600; color: @text; }
QLabel#numLabel { color: @muted; font-size: 12px; font-weight: 800; }
QPushButton { background: @raised; color: @text; border: 3px solid @raised; border-radius: 20px; padding: 8px 18px; font-family: "Nunito"; font-size: 15px; font-weight: 700; }
QPushButton:hover { background: @raisedHi; border-color: @raisedHi; }
QPushButton:focus { background: @accent; border-color: @accentInk; color: @accentInk; }
QPushButton#plain { background: transparent; color: @muted; border-color: transparent; padding: 4px 10px; }
QPushButton#plain:hover { background: @raised; color: @text; }
QPushButton#plain:focus { background: @accent; border-color: @accentInk; color: @accentInk; }
QPushButton#primary { background: @accent; border-color: @accent; color: @accentInk; }
QPushButton#primary:hover { background: @accentHi; border-color: @accentHi; }
QPushButton#primary:focus { background: @accent; border-color: @accentInk; }
QPushButton#danger { background: @surface; border-color: @line; color: @danger; }
QPushButton#danger:hover { background: @accentSoft; border-color: @warn; }
QPushButton#danger:focus { background: @warn; border-color: @accentInk; color: @accentInk; }
QPushButton#op { padding: 10px 14px; border-radius: 22px; }
QPushButton#op[on="true"] { background: @accentSoft; border-color: @accent; color: @text; }
)";

QString cardStyle() {
  return Theme::resolveColors(QString::fromLatin1(kCardStyle));
}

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
} // namespace

QString formatStreamTime(qint64 seconds) {
  if (seconds < 0) seconds = 0;
  if (seconds >= 3600) {
    return QStringLiteral("%1:%2:%3").arg(seconds / 3600)
      .arg((seconds % 3600) / 60, 2, 10, QLatin1Char('0'))
      .arg(seconds % 60, 2, 10, QLatin1Char('0'));
  }
  return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

OverlayWindow::OverlayWindow(QWidget *parent) : QWidget(parent) {
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
  setAttribute(Qt::WA_TranslucentBackground, true);
  setFixedWidth(500);
  resize(500, 366);
  setStyleSheet(cardStyle());
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(26, 24, 26, 22);
  layout->setSpacing(9);
  auto *head = new QHBoxLayout();
  head->setSpacing(10);
  title_ = new QLabel(QStringLiteral("Stream"), this);
  title_->setObjectName(QStringLiteral("oname"));
  title_->setWordWrap(true);
  host_ = new QLabel(QString(), this);
  host_->setObjectName(QStringLiteral("ohost"));
  host_->setWordWrap(true);
  elapsed_ = new QLabel(QStringLiteral("0:00"), this);
  elapsed_->setObjectName(QStringLiteral("elapsed"));
  battery_ = new BatteryIndicator(this);
  auto *close = cardButton(QStringLiteral("\u00d7"), QStringLiteral("plain"), this);
  connect(close, &QPushButton::clicked, this, &QWidget::hide);
  head->addWidget(title_);
  head->addWidget(host_);
  head->addStretch();
  head->addWidget(battery_);
  head->addWidget(elapsed_);
  head->addWidget(close);
  layout->addLayout(head);
  status_ = new QLabel(QString(), this);
  status_->setObjectName(QStringLiteral("quiet"));
  layout->addWidget(status_);
  auto *presets = new QHBoxLayout();
  presets->setSpacing(10);
  handheld_ = cardButton(QStringLiteral("Handheld"), QStringLiteral("op"), this);
  handheld_->setProperty("first", true);
  docked_ = cardButton(QStringLiteral("Docked"), QStringLiteral("op"), this);
  custom_ = cardButton(QStringLiteral("Custom"), QStringLiteral("op"), this);
  presets->addWidget(handheld_, 1);
  presets->addWidget(docked_, 1);
  presets->addWidget(custom_, 1);
  layout->addLayout(presets);
  presetDetail_ = new QLabel(QString(), this);
  presetDetail_->setObjectName(QStringLiteral("quiet"));
  presetDetail_->setWordWrap(true);
  layout->addWidget(presetDetail_);
  layout->addStretch();

  actions_ = new QWidget(this);
  actions_->setObjectName(QStringLiteral("transparent"));
  auto *actionRow = new QHBoxLayout(actions_);
  actionRow->setContentsMargins(0, 0, 0, 0);
  actionRow->setSpacing(10);
  auto *stats = cardButton(QStringLiteral("Stats"), QString(), actions_);
  auto *paste = cardButton(QStringLiteral("Paste"), QString(), actions_);
  paste->setToolTip(QStringLiteral("Type the text on the Deck's clipboard into the PC (Select + L1 + R1 + Y). Up to 2000 characters."));
  auto *quit = cardButton(QStringLiteral("Quit game on PC"), QString(), actions_);
  auto *end = cardButton(QStringLiteral("End stream"), QStringLiteral("primary"), actions_);
  actionRow->addWidget(stats);
  actionRow->addWidget(paste);
  actionRow->addStretch();
  actionRow->addWidget(quit);
  actionRow->addWidget(end);
  layout->addWidget(actions_);
  connect(stats, &QPushButton::clicked, this, &OverlayWindow::statsRequested);
  connect(paste, &QPushButton::clicked, this, &OverlayWindow::pasteRequested);
  connect(quit, &QPushButton::clicked, this, [this]() {
    if (confirmQuit_) showConfirm(true);
    else emit quitRequested();
  });
  connect(end, &QPushButton::clicked, this, [this]() {
    if (confirmQuit_) showConfirm(false);
    else emit stopRequested();
  });
  connect(handheld_, &QPushButton::clicked, this, [this]() { emit presetRequested(QStringLiteral("handheld")); });
  connect(docked_, &QPushButton::clicked, this, [this]() { emit presetRequested(QStringLiteral("docked")); });
  connect(custom_, &QPushButton::clicked, this, [this]() { emit presetRequested(QStringLiteral("custom")); });

  confirm_ = new QWidget(this);
  confirm_->setObjectName(QStringLiteral("transparent"));
  auto *confirmLayout = new QVBoxLayout(confirm_);
  confirmLayout->setContentsMargins(0, 0, 0, 0);
  confirmLayout->setSpacing(8);
  confirmText_ = new QLabel(QString(), confirm_);
  confirmText_->setWordWrap(true);
  confirmLayout->addWidget(confirmText_);
  auto *confirmRow = new QHBoxLayout();
  confirmRow->setSpacing(10);
  confirmRow->addStretch();
  auto *cancel = cardButton(QStringLiteral("Cancel"), QString(), confirm_);
  confirmCancel_ = cancel;
  confirmButton_ = cardButton(QStringLiteral("End stream"), QStringLiteral("primary"), confirm_);
  confirmRow->addWidget(cancel);
  confirmRow->addWidget(confirmButton_);
  confirmLayout->addLayout(confirmRow);
  layout->addWidget(confirm_);
  confirm_->hide();
  connect(cancel, &QPushButton::clicked, this, [this]() { hideConfirm(); });
  connect(confirmButton_, &QPushButton::clicked, this, [this]() {
    const bool quitting = confirmingQuit_;
    hideConfirm();
    if (quitting) emit quitRequested();
    else emit stopRequested();
  });
  shortcutHint_ = new QLabel(QString(), this);
  shortcutHint_->setObjectName(QStringLiteral("quiet"));
  shortcutHint_->setWordWrap(true);
  layout->addWidget(shortcutHint_);
  auto *padRow = new QHBoxLayout();
  padRow->setSpacing(7);
  auto addPad = [this, padRow](const QString &glyph, const QString &word) {
    padRow->addWidget(new Theme::PadGlyph(glyph, this));
    auto *text = new QLabel(word, this);
    text->setObjectName(QStringLiteral("padtext"));
    padRow->addWidget(text);
    padRow->addSpacing(7);
  };
  addPad(QStringLiteral("a"), QStringLiteral("Choose"));
  addPad(QStringLiteral("b"), QStringLiteral("Close"));
  addPad(QStringLiteral("start"), QStringLiteral("Hide"));
  padRow->addStretch();
  layout->addLayout(padRow);
  fitHeight();
}

void OverlayWindow::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setPen(QPen(Theme::Line, 1.0));
  painter.setBrush(Theme::Surface);
  painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 30.0, 30.0);
}

void OverlayWindow::refreshTheme() {
  setStyleSheet(cardStyle());
  update();
}

void OverlayWindow::showConfirm(bool quitting) {
  confirmingQuit_ = quitting;
  confirmText_->setText(quitting
    ? QStringLiteral("Quit the game on the PC? The game may not have saved.")
    : QStringLiteral("End the stream? The game on the PC may not have saved."));
  confirmButton_->setText(quitting ? QStringLiteral("Quit game on PC") : QStringLiteral("End stream"));
  confirmButton_->setObjectName(quitting ? QStringLiteral("danger") : QStringLiteral("primary"));
  repolish(confirmButton_);
  actions_->hide();
  confirm_->show();
  if (confirmCancel_) confirmCancel_->setFocus(Qt::OtherFocusReason);
  fitHeight();
}

void OverlayWindow::hideConfirm() {
  confirm_->hide();
  actions_->show();
  if (handheld_ && isVisible()) handheld_->setFocus(Qt::OtherFocusReason);
}

void OverlayWindow::fitHeight() {
  if (QLayout *grid = layout()) grid->activate();
  const int needed = sizeHint().height();
  if (needed > height()) resize(width(), needed);
}

void OverlayWindow::setSession(const QString &app, const QString &host, const QString &mode, const QString &detail) {
  hideConfirm();
  title_->setText(app);
  host_->setText(host.isEmpty() ? QString() : QStringLiteral("from %1").arg(host));
  if (mode == QLatin1String("auto")) status_->setText(QStringLiteral("Streaming with the engine's own settings."));
  else status_->clear();
  presetDetail_->setText(detail);
  handheld_->setProperty("on", mode == QLatin1String("handheld"));
  docked_->setProperty("on", mode == QLatin1String("docked"));
  custom_->setProperty("on", mode == QLatin1String("custom"));
  custom_->setVisible(mode == QLatin1String("custom"));
  repolish(handheld_);
  repolish(docked_);
  repolish(custom_);
  fitHeight();
}

void OverlayWindow::setElapsed(qint64 seconds) { elapsed_->setText(formatStreamTime(seconds)); }

void OverlayWindow::setBattery(bool present, int percent, bool charging) {
  if (battery_) battery_->setBattery(present, percent, charging);
}

void OverlayWindow::setReconnect(int attempt) {
  status_->setText(QStringLiteral("Reconnecting… (%1 of 2)").arg(attempt));
  fitHeight();
}

void OverlayWindow::setShortcutHint(const QString &text) {
  shortcutHint_->setText(text);
  fitHeight();
}

void OverlayWindow::clearSession() {
  title_->setText(QStringLiteral("Stream"));
  host_->clear();
  elapsed_->setText(QStringLiteral("0:00"));
  status_->clear();
  presetDetail_->clear();
  hideConfirm();
  fitHeight();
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
  setStyleSheet(cardStyle());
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
  painter.setPen(QPen(Theme::Line, 1.0));
  painter.setBrush(Theme::Surface);
  painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 26.0, 26.0);
}

void StatsCard::refreshTheme() {
  setStyleSheet(cardStyle());
  update();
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

NoticeCard::NoticeCard(QWidget *parent) : QWidget(parent) {
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
  setAttribute(Qt::WA_TranslucentBackground, true);
  setAttribute(Qt::WA_ShowWithoutActivating, true);
  setAttribute(Qt::WA_TransparentForMouseEvents, true);
  setFocusPolicy(Qt::NoFocus);
  setStyleSheet(cardStyle());
  auto *layout = new QHBoxLayout(this);
  layout->setContentsMargins(22, 14, 22, 14);
  text_ = new QLabel(QString(), this);
  text_->setObjectName(QStringLiteral("notice"));
  text_->setWordWrap(true);
  text_->setAlignment(Qt::AlignCenter);
  text_->setMaximumWidth(440);
  layout->addWidget(text_);
}

void NoticeCard::showNotice(const QString &text) {
  text_->setText(text);
  text_->adjustSize();
  adjustSize();
}

void NoticeCard::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setPen(QPen(Theme::Accent, 2.0));
  painter.setBrush(Theme::Surface);
  painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 22.0, 22.0);
}

void NoticeCard::refreshTheme() {
  setStyleSheet(cardStyle());
  update();
}
