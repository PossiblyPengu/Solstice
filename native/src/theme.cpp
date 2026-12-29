#include "theme.h"

#include <QAbstractScrollArea>
#include <QAbstractButton>
#include <QApplication>
#include <QEnterEvent>
#include <QEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QShowEvent>
#include <QSizePolicy>
#include <QTimer>
#include <QVBoxLayout>
#include <QtMath>

namespace {

const char *kStyle = R"QSS(
QWidget { color: #f1f2f7; font-family: "Figtree"; font-size: 15px; }
QMainWindow, QWidget#root { background: #0e1220; }
QWidget#page, QWidget#transparent, QWidget#scrollContent { background: transparent; }
QStackedWidget { background: #0e1220; }
QDialog { background: #171d30; }
QDialog#sheetDialog { background: transparent; }
QWidget#sheetCard { background: #171d30; border: 1px solid #303a5a; border-radius: 20px; }
QLabel { background: transparent; }
QLabel#muted, QLabel#quiet { color: #a7afc8; }
QLabel#eyebrow { color: #d3d7e4; }
QLabel#brand { font-family: "Outfit"; font-size: 22px; font-weight: 600; }
QLabel#title { font-family: "Outfit"; font-size: 30px; font-weight: 600; }
QLabel#welcome { font-family: "Outfit"; font-size: 42px; font-weight: 600; }
QLabel#big { font-family: "Outfit"; font-size: 54px; font-weight: 600; }
QLabel#section { font-family: "Outfit"; font-size: 24px; font-weight: 600; }
QLabel#subhead { font-family: "Outfit"; font-size: 19px; font-weight: 600; }
QLabel#sheetTitle { font-family: "Outfit"; font-size: 25px; font-weight: 600; }
QLabel#factLabel { color: #a7afc8; font-size: 12px; font-weight: 600; letter-spacing: 1px; }
QLabel#factValue { font-family: "Outfit"; font-size: 24px; font-weight: 600; }
QLabel#pin { font-family: "Outfit"; font-size: 76px; font-weight: 600; color: #ffb938; letter-spacing: 14px; }
QLabel#optionTitle { font-weight: 600; }
QLabel#optionHint { color: #a7afc8; font-size: 13px; font-weight: 400; }
QLabel#rowTitle { font-weight: 600; }
QLabel#kbd { background: #222a43; border-radius: 7px; padding: 4px 11px; font-weight: 600; }
QLabel#toast { background: #f1f2f7; color: #0e1220; border-radius: 14px; padding: 13px 22px; font-size: 16px; font-weight: 600; }
QLabel#toast[error="true"] { background: #ff8566; color: #2b0d05; }
QLabel#hintBanner { background: #222a43; border-radius: 10px; padding: 8px 12px; }
QPushButton { background: #222a43; color: #f1f2f7; border: 2px solid transparent; border-radius: 10px; padding: 8px 16px; font-weight: 600; }
QPushButton:hover { background: #303a5a; }
QPushButton:pressed { background: #3a4870; }
QPushButton:focus { border-color: #f1f2f7; }
QPushButton:disabled { color: rgba(241, 242, 247, 110); }
QPushButton#primary { background: #ffb938; color: #251a04; }
QPushButton#primary:hover { background: #ffc861; }
QPushButton#primary:focus { border-color: #f1f2f7; }
QPushButton#primary:disabled { background: #6b5a33; color: #2c2415; }
QPushButton#danger { background: #ff8566; color: #2b0d05; }
QPushButton#danger:hover { background: #ff9d84; }
QPushButton#plain { background: transparent; color: #a7afc8; }
QPushButton#plain:hover { background: #222a43; color: #f1f2f7; }
QPushButton#small { padding: 4px 12px; font-size: 14px; }
QPushButton#big { padding: 14px 36px; font-family: "Outfit"; font-size: 21px; font-weight: 600; border-radius: 15px; }
QPushButton#bigPrimary { background: #ffb938; color: #251a04; padding: 14px 36px; font-family: "Outfit"; font-size: 21px; font-weight: 600; border-radius: 15px; }
QPushButton#bigPrimary:hover { background: #ffc861; }
QPushButton#bigPrimary:focus { border-color: #f1f2f7; }
QPushButton#bigPrimary:disabled { background: #6b5a33; color: #2c2415; }
QPushButton#tab { background: transparent; color: #a7afc8; border: none; border-bottom: 3px solid transparent; border-radius: 0; padding: 10px 14px; font-family: "Outfit"; font-size: 17px; font-weight: 600; }
QPushButton#tab:hover { color: #f1f2f7; background: transparent; }
QPushButton#tab[on="true"] { color: #f1f2f7; border-bottom: 3px solid #ffb938; }
QPushButton#tab:focus { color: #f1f2f7; border-bottom: 3px solid #f1f2f7; }
QPushButton#chip { background: #171d30; border-radius: 10px; padding: 8px 14px; }
QPushButton#chip:hover, QPushButton#chip[open="true"] { background: #222a43; border-color: transparent; }
QPushButton#pane { background: transparent; color: #a7afc8; text-align: left; padding: 10px 16px; }
QPushButton#pane:hover { background: #171d30; color: #f1f2f7; }
QPushButton#pane[on="true"] { background: #222a43; color: #f1f2f7; }
QPushButton#option { background: #222a43; text-align: left; padding: 12px 18px; border-radius: 14px; }
QPushButton#option:hover { background: #303a5a; }
QPushButton#mode { background: #222a43; text-align: left; padding: 13px 18px; border-radius: 14px; }
QPushButton#mode:hover { background: #303a5a; }
QPushButton#mode[on="true"] { border-color: #ffb938; }
QPushButton#choice { background: #222a43; text-align: left; padding: 11px 16px; border-radius: 12px; }
QPushButton#choice:hover { background: #303a5a; }
QPushButton#choice[on="true"] { border-color: #ffb938; }
QPushButton#pick { padding: 8px 14px; }
QPushButton#remove { background: rgba(14, 18, 32, 230); border-radius: 14px; padding: 0; }
QPushButton#remove:hover { background: #ff8566; }
QToolButton#coverchoice { background: #222a43; color: #f1f2f7; border: 2px solid transparent; border-radius: 12px; padding: 8px 4px; font-weight: 600; font-size: 13px; }
QToolButton#coverchoice:hover { background: #303a5a; }
QToolButton#coverchoice:focus { border-color: #f1f2f7; }
QPushButton#pcmenuitem { background: transparent; text-align: left; padding: 9px 12px; border: none; border-radius: 10px; font-weight: 500; }
QPushButton#pcmenuitem:hover { background: #222a43; }
QPushButton#pcmenuitem:focus { background: #222a43; }
QLineEdit, QComboBox, QSpinBox, QTextEdit, QPlainTextEdit, QListWidget { background: #0e1220; color: #f1f2f7; border: 1px solid #303a5a; border-radius: 9px; padding: 8px 12px; selection-background-color: #ffb938; selection-color: #251a04; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QTextEdit:focus, QPlainTextEdit:focus, QListWidget:focus { border-color: #ffb938; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox QAbstractItemView { background: #171d30; color: #f1f2f7; border: 1px solid #303a5a; selection-background-color: #222a43; }
QFrame#card { background: #171d30; border-radius: 20px; }
QFrame#request { background: #171d30; border: 2px solid #ffb938; border-radius: 16px; }
QFrame#divider { background: #222a43; border: none; }
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget#qt_scrollarea_viewport { background: transparent; }
QScrollBar:vertical { width: 10px; background: transparent; margin: 2px; }
QScrollBar::handle:vertical { background: #222a43; border-radius: 5px; min-height: 32px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { height: 10px; background: transparent; }
QScrollBar::handle:horizontal { background: #222a43; border-radius: 5px; min-width: 32px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }
QMenu { background: #171d30; border: 1px solid #303a5a; border-radius: 14px; padding: 6px; }
QMenu::item { padding: 8px 10px; border-radius: 10px; }
QMenu::item:selected { background: #222a43; }
QToolTip { background: #222a43; color: #f1f2f7; border: none; padding: 4px 8px; }
)QSS";

QColor mixColor(const QColor &a, const QColor &b, qreal t) {
  return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                          a.greenF() + (b.greenF() - a.greenF()) * t,
                          a.blueF() + (b.blueF() - a.blueF()) * t);
}

int tileCoverHeight(int width) { return (width - 8) * 3 / 2; }

int tileHeight(int width, bool hasHint) {
  return 4 + tileCoverHeight(width) + 8 + 20 + (hasHint ? 16 : 0) + 6;
}

QPainterPath iconPath(const QString &name) {
  QPainterPath path;
  if (name == QLatin1String("pin")) {
    path.moveTo(9, 4);
    path.lineTo(15, 4);
    path.moveTo(10, 4);
    path.lineTo(10, 9);
    path.lineTo(7, 12);
    path.lineTo(17, 12);
    path.lineTo(14, 9);
    path.lineTo(14, 4);
    path.moveTo(12, 12);
    path.lineTo(12, 20);
  } else if (name == QLatin1String("check")) {
    path.moveTo(5, 12.5);
    path.lineTo(9.5, 17);
    path.lineTo(19, 7.5);
  } else if (name == QLatin1String("close")) {
    path.moveTo(6, 6);
    path.lineTo(18, 18);
    path.moveTo(18, 6);
    path.lineTo(6, 18);
  } else if (name == QLatin1String("next")) {
    path.moveTo(9, 5);
    path.lineTo(16, 12);
    path.lineTo(9, 19);
  } else if (name == QLatin1String("back")) {
    path.moveTo(15, 5);
    path.lineTo(8, 12);
    path.lineTo(15, 19);
  }
  return path;
}

} // namespace

namespace Theme {

void apply(QApplication *app) {
  for (const char *file : {":/solstice/resources/fonts/Outfit-SemiBold.ttf",
                           ":/solstice/resources/fonts/Outfit-Bold.ttf",
                           ":/solstice/resources/fonts/Figtree-Regular.ttf",
                           ":/solstice/resources/fonts/Figtree-SemiBold.ttf"}) {
    QFontDatabase::addApplicationFont(QString::fromLatin1(file));
  }
  QFont body(QStringLiteral("Figtree"));
  body.setPixelSize(15);
  app->setFont(body);
  app->setStyleSheet(QString::fromLatin1(kStyle));
}

int toneFor(const QString &name) {
  quint32 sum = 0;
  for (const QChar ch : name) sum = (sum * 31u + static_cast<quint32>(ch.unicode())) % 9973u;
  return static_cast<int>(sum % 6u);
}

void paintCover(QPainter &painter, const QRect &rect, const QString &name, const QString &artPath, bool showName) {
  if (rect.width() <= 0 || rect.height() <= 0) return;
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
  const qreal radius = qMin(rect.width(), rect.height()) * 0.06;
  QPainterPath clip;
  clip.addRoundedRect(QRectF(rect), radius, radius);
  painter.setClipPath(clip);
  QPixmap art;
  if (!artPath.isEmpty()) art.load(artPath);
  if (!art.isNull()) {
    const QPixmap scaled = art.scaled(rect.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    painter.drawPixmap(rect.left() + (rect.width() - scaled.width()) / 2,
                       rect.top() + (rect.height() - scaled.height()) / 2, scaled);
  } else {
    static const QColor tops[6] = {QColor(0x27, 0x32, 0x5e), QColor(0x17, 0x3f, 0x5f), QColor(0x3b, 0x2a, 0x5c),
                                   QColor(0x5a, 0x2b, 0x3d), QColor(0x1d, 0x4a, 0x44), QColor(0x2a, 0x35, 0x50)};
    static const QColor lows[6] = {QColor(0xa0, 0x50, 0x6a), QColor(0x3f, 0x8f, 0x94), QColor(0x7d, 0x5a, 0xa6),
                                   QColor(0xc4, 0x63, 0x3f), QColor(0x6a, 0x9a, 0x5b), QColor(0x6f, 0x86, 0xad)};
    static const QColor suns[6] = {QColor(0xff, 0xb9, 0x38), QColor(0xff, 0xe0, 0xa3), QColor(0xff, 0x9f, 0x7a),
                                   QColor(0xff, 0xd2, 0x7a), QColor(0xff, 0xf0, 0xb8), QColor(0xff, 0xff, 0xff)};
    const int tone = toneFor(name);
    const qreal horizon = rect.top() + rect.height() * 0.72;
    QLinearGradient gradient(rect.left(), rect.top(), rect.left(), rect.bottom());
    gradient.setColorAt(0.0, tops[tone]);
    gradient.setColorAt(0.72, lows[tone]);
    gradient.setColorAt(1.0, mixColor(tops[tone], QColor(0x06, 0x09, 0x13), 0.55));
    painter.fillRect(rect, gradient);
    const qreal sunWidth = rect.width() * 0.46;
    const qreal sunHeight = sunWidth / 2.0;
    const QRectF sunRect(rect.center().x() - sunWidth / 2.0, horizon - sunHeight, sunWidth, sunHeight * 2.0);
    painter.save();
    painter.setClipRect(QRectF(rect.left(), rect.top(), rect.width(), horizon - rect.top()));
    painter.setPen(Qt::NoPen);
    painter.setBrush(suns[tone]);
    painter.drawEllipse(sunRect);
    painter.restore();
  }
  if (showName) {
    QFont font(QStringLiteral("Outfit"));
    font.setPixelSize(qBound(14, static_cast<int>(rect.width() * 0.115), 40));
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    painter.setPen(Text);
    const QRect textRect = rect.adjusted(static_cast<int>(rect.width() * 0.08),
                                         static_cast<int>(rect.height() * 0.055),
                                         -static_cast<int>(rect.width() * 0.08), 0);
    painter.drawText(textRect, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, name);
  }
  painter.restore();
}

QPixmap coverPixmap(const QString &name, const QString &artPath, const QSize &size, bool showName) {
  QPixmap result(size);
  result.fill(Qt::transparent);
  QPainter painter(&result);
  paintCover(painter, QRect(QPoint(0, 0), size), name, artPath, showName);
  return result;
}

QPixmap backdropPixmap(const QString &name, const QString &artPath, const QSize &size) {
  const QSize small(qMax(24, size.width() / 10), qMax(24, size.height() / 10));
  QPixmap low(small);
  low.fill(Qt::transparent);
  {
    QPainter painter(&low);
    paintCover(painter, QRect(QPoint(0, 0), small), name, artPath, false);
  }
  QPixmap result = low.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  QPainter painter(&result);
  painter.fillRect(result.rect(), QColor(6, 8, 16, 160));
  return result;
}

QLabel *label(const QString &text, const QString &role, QWidget *parent) {
  auto *widget = new QLabel(text, parent);
  if (!role.isEmpty()) widget->setObjectName(role);
  return widget;
}

QPushButton *button(const QString &text, const QString &kind, QWidget *parent) {
  auto *widget = new QPushButton(text, parent);
  if (!kind.isEmpty()) widget->setObjectName(kind);
  widget->setCursor(Qt::PointingHandCursor);
  widget->setFocusPolicy(Qt::StrongFocus);
  return widget;
}

QIcon icon(const QString &name, const QColor &color, int size) {
  QPixmap pixmap(size, size);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.scale(size / 24.0, size / 24.0);
  painter.setPen(QPen(color, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(iconPath(name));
  painter.end();
  return QIcon(pixmap);
}

QFrame *divider(QWidget *parent) {
  auto *line = new QFrame(parent);
  line->setObjectName(QStringLiteral("divider"));
  line->setFixedHeight(1);
  line->setFrameShape(QFrame::NoFrame);
  return line;
}

QWidget *row(const QString &title, const QString &hint, QWidget *control, QWidget *parent) {
  auto *container = new QWidget(parent);
  container->setObjectName(QStringLiteral("transparent"));
  auto *layout = new QVBoxLayout(container);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  auto *line = new QHBoxLayout();
  line->setContentsMargins(0, 10, 0, 10);
  line->setSpacing(16);
  auto *text = new QVBoxLayout();
  text->setSpacing(2);
  auto *titleLabel = label(title, QStringLiteral("rowTitle"), container);
  titleLabel->setWordWrap(true);
  text->addWidget(titleLabel);
  if (!hint.isEmpty()) {
    auto *hintLabel = label(hint, QStringLiteral("muted"), container);
    hintLabel->setWordWrap(true);
    text->addWidget(hintLabel);
  }
  line->addLayout(text, 1);
  if (control) {
    control->setParent(container);
    line->addWidget(control, 0, Qt::AlignVCenter);
  }
  layout->addLayout(line);
  layout->addWidget(divider(container));
  return container;
}

QPushButton *optionButton(const QString &title, const QString &hint, QWidget *parent) {
  auto *widget = new QPushButton(parent);
  widget->setObjectName(QStringLiteral("option"));
  widget->setCursor(Qt::PointingHandCursor);
  widget->setFocusPolicy(Qt::StrongFocus);
  widget->setMinimumHeight(58);
  widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  auto *layout = new QVBoxLayout(widget);
  layout->setContentsMargins(18, 11, 18, 12);
  layout->setSpacing(1);
  auto *titleLabel = label(title, QStringLiteral("optionTitle"), widget);
  auto *hintLabel = label(hint, QStringLiteral("optionHint"), widget);
  titleLabel->setWordWrap(true);
  hintLabel->setWordWrap(true);
  titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  hintLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  layout->addWidget(titleLabel);
  layout->addWidget(hintLabel);
  return widget;
}

QLabel *kbd(const QString &text, QWidget *parent) {
  return label(text, QStringLiteral("kbd"), parent);
}

} // namespace Theme

// ---- the sun mark -----------------------------------------------------------------

Theme::SunMark::SunMark(QWidget *parent) : QWidget(parent) {
  setFixedSize(16, 16);
  setAttribute(Qt::WA_TransparentForMouseEvents, true);
}

void Theme::SunMark::setState(int state) {
  if (state_ == state) return;
  state_ = state;
  update();
}

void Theme::SunMark::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QRectF area = QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0);
  const qreal diameter = qMin(area.width(), area.height());
  const QRectF circle(area.center().x() - diameter / 2.0, area.center().y() - diameter / 2.0, diameter, diameter);
  if (state_ == 1) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::Sun);
    painter.drawEllipse(circle);
  } else if (state_ == -1) {
    painter.setPen(QPen(Theme::Sun, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(circle);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::Sun);
    painter.save();
    painter.setClipRect(QRectF(circle.center().x(), circle.top() - 1.0, circle.width(), circle.height() + 2.0));
    painter.drawEllipse(circle);
    painter.restore();
  } else {
    painter.setPen(QPen(Theme::Quiet, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(circle);
  }
}

// ---- the sky ------------------------------------------------------------------------

Theme::Sky::Sky(QWidget *parent) : QWidget(parent) {
  setAttribute(Qt::WA_TransparentForMouseEvents, true);
}

void Theme::Sky::setState(const QString &state) {
  if (state_ == state) return;
  state_ = state;
  update();
}

void Theme::Sky::setRadius(int radius) { radius_ = radius; }
void Theme::Sky::setHorizon(qreal fraction) { horizon_ = fraction; }
void Theme::Sky::setSunScale(qreal fraction) { sunScale_ = fraction; }

void Theme::Sky::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QRectF area = rect();
  if (area.width() <= 0 || area.height() <= 0) return;
  if (radius_ > 0) {
    QPainterPath clip;
    clip.addRoundedRect(area, radius_, radius_);
    painter.setClipPath(clip);
  }
  const qreal horizon = area.top() + area.height() * horizon_;
  QLinearGradient base(area.topLeft(), area.bottomLeft());
  base.setColorAt(0.0, QColor(0x0f, 0x15, 0x30));
  base.setColorAt(1.0, QColor(0x23, 0x2c, 0x56));
  painter.fillRect(area, base);
  qreal glow = 0.0;
  qreal lift = -1.0;
  if (state_ == QLatin1String("rising")) { glow = 0.55; lift = 0.33; }
  else if (state_ == QLatin1String("up")) { glow = 0.85; lift = 0.82; }
  else if (state_ == QLatin1String("high")) { glow = 1.0; lift = 1.36; }
  if (glow > 0.0) {
    QLinearGradient dawn(area.topLeft(), QPointF(area.left(), horizon));
    dawn.setColorAt(0.0, QColor(0x24, 0x30, 0x5f));
    dawn.setColorAt(qMax(0.0, (horizon - area.height() * 0.14 - area.top()) / qMax<qreal>(1.0, horizon - area.top())),
                    QColor(0xb4, 0x5a, 0x5f));
    dawn.setColorAt(1.0, QColor(0xff, 0xb6, 0x67));
    painter.save();
    painter.setOpacity(glow);
    painter.fillRect(QRectF(area.left(), area.top(), area.width(), horizon - area.top()), dawn);
    painter.restore();
  }
  const qreal sunDiameter = qMax<qreal>(36.0, area.height() * sunScale_);
  if (lift >= 0.0) {
    painter.save();
    painter.setClipRect(QRectF(area.left(), area.top(), area.width(), horizon - area.top()));
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::Sun);
    const qreal top = horizon - sunDiameter * lift;
    painter.drawEllipse(QRectF(area.center().x() - sunDiameter / 2.0, top, sunDiameter, sunDiameter));
    painter.restore();
  }
  painter.fillRect(QRectF(area.left(), horizon, area.width(), area.bottom() - horizon), QColor(0x0a, 0x0d, 0x18));
}

// ---- the switch -----------------------------------------------------------------------

Theme::Switch::Switch(QWidget *parent) : QAbstractButton(parent) {
  setCheckable(true);
  setCursor(Qt::PointingHandCursor);
  setFocusPolicy(Qt::StrongFocus);
  setFixedSize(54, 31);
}

bool Theme::Switch::event(QEvent *event) {
  if (event->type() == QEvent::Enter) { hover_ = true; update(); }
  else if (event->type() == QEvent::Leave) { hover_ = false; update(); }
  return QAbstractButton::event(event);
}

void Theme::Switch::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QRectF pill = QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0);
  painter.setPen(Qt::NoPen);
  painter.setBrush(isChecked() ? Theme::Sun : (hover_ ? QColor(0x3a, 0x45, 0x6c) : Theme::Line));
  painter.drawRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
  const qreal knob = pill.height() - 8.0;
  const qreal x = isChecked() ? pill.right() - knob - 4.0 : pill.left() + 4.0;
  painter.setBrush(isChecked() ? Theme::SunInk : Theme::Text);
  painter.drawEllipse(QRectF(x, pill.top() + 4.0, knob, knob));
  if (hasFocus()) {
    painter.setPen(QPen(Theme::Text, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), pill.height() / 2.0, pill.height() / 2.0);
  }
}

// ---- a game on a shelf ------------------------------------------------------------------

Theme::CoverTile::CoverTile(const QString &name, const QString &artPath, const QString &tag, bool pinned,
                            int width, QWidget *parent)
    : QAbstractButton(parent), name_(name), artPath_(artPath), tag_(tag), pinned_(pinned), width_(width) {
  setCursor(Qt::PointingHandCursor);
  setFocusPolicy(Qt::StrongFocus);
  setFixedSize(width_, tileHeight(width_, !hint_.isEmpty()));
}

void Theme::CoverTile::setTag(const QString &tag) {
  if (tag_ == tag) return;
  tag_ = tag;
  update();
}

void Theme::CoverTile::setHint(const QString &hint) {
  if (hint_ == hint) return;
  hint_ = hint;
  setFixedSize(width_, tileHeight(width_, !hint_.isEmpty()));
  update();
}

void Theme::CoverTile::setSelected(bool selected) {
  if (selected_ == selected) return;
  selected_ = selected;
  update();
}

void Theme::CoverTile::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  if (!isEnabled()) painter.setOpacity(0.55);
  const int coverHeight = tileCoverHeight(width_);
  const QRect cover(4, 4, width_ - 8, coverHeight);
  if (hasFocus() || hover_ || selected_) {
    painter.setPen(QPen(hasFocus() ? Theme::Text : Theme::Sun, 3.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(cover).adjusted(-1.5, -1.5, 1.5, 1.5), 11.0, 11.0);
  }
  Theme::paintCover(painter, cover, name_, artPath_, false);
  if (selected_) {
    const QPointF center(cover.right() - 16, cover.top() + 16);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::Sun);
    painter.drawEllipse(center, 12.0, 12.0);
    painter.save();
    painter.translate(center.x() - 8.0, center.y() - 8.0);
    painter.scale(16.0 / 24.0, 16.0 / 24.0);
    painter.setPen(QPen(Theme::SunInk, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(iconPath(QStringLiteral("check")));
    painter.restore();
  }
  if (!tag_.isEmpty()) {
    QFont font(QStringLiteral("Figtree"));
    font.setPixelSize(12);
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    const QFontMetrics metrics(font);
    const int textWidth = metrics.horizontalAdvance(tag_);
    const QRectF pill(cover.left() + 8, cover.bottom() - 30, textWidth + 18, 22);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::Text);
    painter.drawRoundedRect(pill, 11.0, 11.0);
    painter.setPen(Theme::Night);
    painter.drawText(pill, Qt::AlignCenter, tag_);
  }
  const int nameTop = cover.bottom() + 8;
  int textLeft = 4;
  if (pinned_) {
    painter.save();
    painter.translate(5, nameTop + 2);
    painter.scale(16.0 / 24.0, 16.0 / 24.0);
    painter.setPen(QPen(Theme::Sun, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(iconPath(QStringLiteral("pin")));
    painter.restore();
    textLeft = 27;
  }
  QFont nameFont(QStringLiteral("Figtree"));
  nameFont.setPixelSize(15);
  nameFont.setWeight(QFont::DemiBold);
  painter.setFont(nameFont);
  painter.setPen(Theme::Text);
  const QFontMetrics metrics(nameFont);
  const QRect nameRect(textLeft, nameTop, width_ - textLeft - 4, 20);
  painter.drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                   metrics.elidedText(name_, Qt::ElideRight, nameRect.width()));
  if (!hint_.isEmpty()) {
    QFont hintFont(QStringLiteral("Figtree"));
    hintFont.setPixelSize(12);
    painter.setFont(hintFont);
    painter.setPen(Theme::Quiet);
    const QFontMetrics hintMetrics(hintFont);
    const QRect hintRect(textLeft, nameTop + 20, width_ - textLeft - 4, 16);
    painter.drawText(hintRect, Qt::AlignLeft | Qt::AlignVCenter,
                     hintMetrics.elidedText(hint_, Qt::ElideRight, hintRect.width()));
  }
}

void Theme::CoverTile::keyPressEvent(QKeyEvent *event) {
  if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
    click();
    return;
  }
  QAbstractButton::keyPressEvent(event);
}

void Theme::CoverTile::enterEvent(QEnterEvent *event) {
  hover_ = true;
  update();
  QAbstractButton::enterEvent(event);
}

void Theme::CoverTile::leaveEvent(QEvent *event) {
  hover_ = false;
  update();
  QAbstractButton::leaveEvent(event);
}

// ---- a sheet over the window ----------------------------------------------------------------

Theme::Sheet::Sheet(QWidget *parent, bool wide) : QDialog(parent) {
  setObjectName(QStringLiteral("sheetDialog"));
  setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
  setAttribute(Qt::WA_TranslucentBackground, true);
  setModal(true);
  auto *outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  auto *card = new QWidget(this);
  card->setObjectName(QStringLiteral("sheetCard"));
  card->setAttribute(Qt::WA_StyledBackground, true);
  outer->addWidget(card);
  auto *layout = new QVBoxLayout(card);
  layout->setContentsMargins(28, 24, 28, 26);
  layout->setSpacing(14);
  title_ = new QLabel(card);
  title_->setObjectName(QStringLiteral("sheetTitle"));
  title_->setWordWrap(true);
  layout->addWidget(title_);
  content_ = new QVBoxLayout();
  content_->setSpacing(10);
  layout->addLayout(content_);
  actions_ = new QHBoxLayout();
  actions_->setSpacing(10);
  actions_->addStretch();
  layout->addLayout(actions_);
  if (wide) resize(980, 700);
  else setMinimumWidth(440);
}

void Theme::Sheet::setSheetTitle(const QString &title) { title_->setText(title); }

void Theme::Sheet::showEvent(QShowEvent *event) {
  QDialog::showEvent(event);
  if (QWidget *owner = parentWidget()) {
    const QRect window = owner->window()->geometry();
    if (window.width() > 0 && window.height() > 0) {
      const int fitWidth = qMax(360, window.width() - 48);
      const int fitHeight = qMax(280, window.height() - 48);
      if (width() > fitWidth || height() > fitHeight) {
        resize(qMin(width(), fitWidth), qMin(height(), fitHeight));
      }
    }
    move(window.center().x() - width() / 2, window.center().y() - height() / 2);
  }
  // The controller has somewhere to start: a marked first, then the choice in
  // hand, then the main button, then whatever comes first. Looked at once the
  // sheet is really on screen, so what was hidden inside it is known.
  QTimer::singleShot(0, this, [this]() {
    QWidget *marked = nullptr;
    QWidget *chosen = nullptr;
    QWidget *primary = nullptr;
    QWidget *firstFocusable = nullptr;
    for (QWidget *widget : findChildren<QWidget *>()) {
      if (!widget->isVisible() || !widget->isEnabled() || widget->focusPolicy() == Qt::NoFocus) continue;
      if (qobject_cast<QScrollBar *>(widget) || qobject_cast<QAbstractScrollArea *>(widget)) continue;
      if (!firstFocusable) firstFocusable = widget;
      if (widget->property("first").toBool()) { marked = widget; break; }
      if (!chosen && widget->property("on").toBool()) chosen = widget;
      if (!primary && (widget->objectName() == QLatin1String("primary")
                       || widget->objectName() == QLatin1String("bigPrimary"))) primary = widget;
    }
    QWidget *target = marked ? marked : chosen ? chosen : primary ? primary : firstFocusable;
    if (target) target->setFocus(Qt::OtherFocusReason);
  });
}
