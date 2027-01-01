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
#include <QRadialGradient>
#include <QPainterPath>
#include <QPalette>
#include <QPushButton>
#include <QScrollBar>
#include <QShowEvent>
#include <QSizePolicy>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>
#include <QtMath>

namespace {

const char *kStyle = R"QSS(
QWidget { color: @text; font-family: "Nunito"; font-size: 16px; font-weight: 600; }
QMainWindow, QWidget#root { background: @ground; }
QWidget#page, QWidget#transparent, QWidget#scrollContent { background: transparent; }
QStackedWidget { background: @ground; }
QWidget#topBar { background: @ground; border-bottom: none; }
QDialog { background: @ground; }
QDialog#sheetDialog { background: transparent; }
QWidget#sheetCard { background: @surface; border: 1px solid @line; border-radius: 30px; }
QLabel { background: transparent; }
QLabel#muted, QLabel#quiet { color: @muted; }
QLabel#caption { color: @muted; font-size: 13px; font-weight: 600; }
QLabel#lead { color: @muted; font-size: 17px; font-weight: 600; }
QLabel#eyebrow { color: @muted; font-size: 13px; font-weight: 700; }
QLabel#overline { color: @muted; font-size: 12px; font-weight: 800; letter-spacing: 1.4px; }
QLabel#brand { font-family: "Fraunces"; font-size: 32px; font-weight: 600; color: @text; }
QLabel#title { font-family: "Fraunces"; font-size: 38px; font-weight: 600; color: @text; }
QLabel#pageTitle { font-family: "Fraunces"; font-size: 34px; font-weight: 600; color: @text; }
QLabel#welcome { font-family: "Fraunces"; font-size: 40px; font-weight: 600; color: @text; }
QLabel#big { font-family: "Fraunces"; font-size: 54px; font-weight: 600; color: @text; }
QLabel#section { font-family: "Fraunces"; font-size: 30px; font-weight: 600; color: @text; }
QLabel#subhead { font-family: "Fraunces"; font-size: 21px; font-weight: 600; color: @text; }
QLabel#sheetTitle { font-family: "Fraunces"; font-size: 28px; font-weight: 600; color: @text; }
QLabel#factLabel { color: @muted; font-size: 12px; font-weight: 800; letter-spacing: 1.2px; }
QLabel#factValue { font-family: "Fraunces"; font-size: 26px; font-weight: 600; color: @text; }
QLabel#pin { font-family: "Fraunces"; font-size: 72px; font-weight: 600; color: @accent; letter-spacing: 14px; }
QLabel#optionTitle { font-weight: 700; font-size: 16px; }
QLabel#optionHint { color: @muted; font-size: 14px; font-weight: 600; }
QLabel#rowTitle { font-weight: 700; }
QLabel#badge { background: @accentSoft; color: @accentSoftText; border-radius: 12px; padding: 4px 12px; font-size: 13px; font-weight: 800; }
QLabel#kbd { background: @raised; color: @text; border: none; border-radius: 12px; padding: 4px 10px; font-weight: 700; font-size: 13px; }
QLabel#toast { background: @surface; color: @text; border: 1px solid @line; border-radius: 22px; padding: 14px 24px; font-size: 17px; font-weight: 700; }
QLabel#toast[error="true"] { background: @warn; color: @accentInk; border-color: @warn; }
QLabel#hintBanner { background: @accentSoft; color: @accentSoftText; border-radius: 14px; padding: 8px 12px; }
QPushButton { background: @raised; color: @text; border: 3px solid @raised; border-radius: 20px; padding: 9px 26px; min-height: 20px; font-size: 17px; font-weight: 700; }
QPushButton:hover { background: @raisedHi; border-color: @raisedHi; }
QPushButton:pressed { background: @accentHi; border-color: @accentHi; color: @accentInk; }
QPushButton:focus { background: @accent; border-color: @accentInk; color: @accentInk; }
QPushButton:disabled { color: @faint; background: @menuRaised; border-color: @menuRaised; }
QPushButton#primary { background: @accent; border-color: @accent; color: @accentInk; }
QPushButton#primary:hover { background: @accentHi; border-color: @accentHi; }
QPushButton#primary:focus { background: @accent; border-color: @accentInk; }
QPushButton#primary:disabled { background: @menuRaised; border-color: @menuRaised; color: @faint; }
QPushButton#danger { background: @surface; border-color: @line; color: @danger; }
QPushButton#danger:hover { background: @accentSoft; border-color: @warn; }
QPushButton#danger:focus { background: @warn; border-color: @accentInk; color: @accentInk; }
QPushButton#plain { background: transparent; color: @muted; border-color: transparent; padding: 7px 16px; border-radius: 18px; }
QPushButton#plain:hover { background: @raised; color: @text; }
QPushButton#plain:focus { background: @accent; border-color: @accentInk; color: @accentInk; }
QPushButton#small { padding: 6px 18px; font-size: 15px; border-radius: 18px; border-width: 2px; min-height: 18px; }
QPushButton#big { padding: 14px 34px; font-family: "Nunito"; font-size: 22px; font-weight: 800; border-radius: 30px; border-width: 3px; }
QPushButton#bigPrimary { background: @accent; border-color: @accent; color: @accentInk; padding: 14px 34px; font-family: "Nunito"; font-size: 22px; font-weight: 800; border-radius: 30px; border-width: 3px; }
QPushButton#bigPrimary:hover { background: @accentHi; border-color: @accentHi; }
QPushButton#bigPrimary:focus { border-color: @accentInk; }
QPushButton#bigPrimary:disabled { background: @menuRaised; border-color: @menuRaised; color: @faint; }
QPushButton#tab { background: transparent; color: @muted; border: 2px solid transparent; border-radius: 20px; padding: 8px 14px; font-family: "Nunito"; font-size: 16px; font-weight: 700; }
QPushButton#tab:hover { color: @text; background: @raised; }
QPushButton#tab[on="true"] { background: @pill; color: @pillText; border-color: @pill; }
QPushButton#tab:focus { background: @accent; color: @accentInk; border-color: @accentInk; }
QPushButton#subtab { background: transparent; color: @muted; border: 2px solid transparent; border-radius: 20px; padding: 8px 14px; font-family: "Nunito"; font-size: 15px; font-weight: 700; }
QPushButton#subtab:hover { color: @text; background: @raised; }
QPushButton#subtab[on="true"] { background: @pill; color: @pillText; border-color: @pill; }
QPushButton#subtab:focus { background: @accent; color: @accentInk; border-color: @accentInk; }
QPushButton#chip { background: @surface; border: 2px solid @line; border-radius: 16px; padding: 0; }
QPushButton#chip:hover, QPushButton#chip[open="true"] { background: @surface; border-color: @accent; }
QPushButton#chip:focus { border-color: @accent; }
QPushButton#pane { background: transparent; color: @text; text-align: left; padding: 8px 14px; border: 2px solid transparent; border-radius: 25px; font-family: "Nunito"; font-size: 18px; font-weight: 700; }
QPushButton#pane:hover { background: @raised; }
QPushButton#pane[on="true"] { background: @pill; color: @pillText; border-color: @pill; }
QPushButton#pane:focus { border-color: @accent; }
QPushButton#pane[on="true"]:focus { border-color: @accent; }
QPushButton#option { background: @menuRaised; text-align: left; padding: 12px 18px; border-radius: 22px; border: 3px solid @menuRaised; }
QPushButton#option:hover { background: @raisedHi; border-color: @raisedHi; }
QPushButton#option:focus { background: @accentSoft; border-color: @accent; }
QPushButton#mode { background: @menuRaised; text-align: left; padding: 13px 18px; border-radius: 20px; border: 3px solid @menuRaised; }
QPushButton#mode:hover { background: @raisedHi; border-color: @raisedHi; }
QPushButton#mode[on="true"] { border-color: @accent; background: @accentSoft; }
QPushButton#choice { background: @menuRaised; text-align: left; padding: 11px 16px; border-radius: 18px; border: 3px solid @menuRaised; }
QPushButton#choice:hover { background: @raisedHi; border-color: @raisedHi; }
QPushButton#choice[on="true"] { border-color: @accent; background: @accentSoft; }
QPushButton#choice:focus { background: @accentSoft; border-color: @accent; }
QPushButton#pick { padding: 7px 14px; font-size: 15px; border-radius: 18px; }
QPushButton#remove { background: @pill; border: 2px solid @pill; border-radius: 16px; padding: 0; color: @pillText; }
QPushButton#remove:hover { background: @warn; border-color: @warn; color: @accentInk; }
QToolButton#coverchoice { background: @menuRaised; color: @text; border: 3px solid @menuRaised; border-radius: 18px; padding: 8px 4px; font-weight: 700; font-size: 14px; }
QToolButton#coverchoice:hover { background: @raisedHi; border-color: @raisedHi; }
QToolButton#coverchoice:focus { background: @accentSoft; border-color: @accent; }
QPushButton#pcmenuitem { background: transparent; text-align: left; padding: 9px 12px; border: 2px solid transparent; border-radius: 16px; font-weight: 600; }
QPushButton#pcmenuitem:hover { background: @raised; }
QPushButton#pcmenuitem:focus { background: @accentSoft; border-color: @accent; }
QLineEdit, QComboBox, QSpinBox, QTextEdit, QPlainTextEdit, QListWidget { background: @surface; color: @text; border: 2px solid @line; border-radius: 20px; padding: 9px 15px; selection-background-color: @accent; selection-color: @accentInk; font-weight: 600; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QTextEdit:focus, QPlainTextEdit:focus, QListWidget:focus { border-color: @accent; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox QAbstractItemView { background: @surface; color: @text; border: 1px solid @line; selection-background-color: @accentSoft; }
QFrame#card { background: @surface; border: 1px solid @line; border-radius: 30px; }
QFrame#welcomeCard { background: @surface; border: 1px solid @line; border-radius: 30px; }
QFrame#glassCard { background: @surface; border: 1px solid @line; border-radius: 30px; }
QFrame#sideNav { background: transparent; border: none; border-radius: 0px; }
QFrame#liveBanner { background: @surface; border: 2px solid @accent; border-radius: 24px; }
QFrame#alertCard { background: @accentSoft; border: 2px solid @warn; border-radius: 24px; }
QFrame#request { background: @surface; border: 2px solid @accent; border-radius: 26px; }
QFrame#divider { background: @line; border: none; }
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget#qt_scrollarea_viewport { background: transparent; }
QScrollBar:vertical { width: 10px; background: transparent; margin: 4px; }
QScrollBar::handle:vertical { background: @scroll; border-radius: 5px; min-height: 40px; }
QScrollBar::handle:vertical:hover { background: @muted; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { height: 10px; background: transparent; margin: 4px; }
QScrollBar::handle:horizontal { background: @scroll; border-radius: 5px; min-width: 40px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }
QMenu { background: @surface; border: 1px solid @line; border-radius: 20px; padding: 8px; }
QMenu::item { padding: 8px 12px; border-radius: 14px; }
QMenu::item:selected { background: @accentSoft; }
QToolTip { background: @surface; color: @text; border: 1px solid @line; padding: 6px 10px; border-radius: 10px; }
QProgressBar { border: none; background: @raised; border-radius: 5px; max-height: 10px; }
QProgressBar::chunk { background: @accent; border-radius: 5px; }
)QSS";

QString gLook = QStringLiteral("cloud");

int tileCoverHeight(int width) { return (width - 14) * 3 / 2; }

int tileHeight(int width, bool hasHint) {
  return 7 + tileCoverHeight(width) + 8 + 22 + (hasHint ? 16 : 0) + 4;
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
  } else if (name == QLatin1String("gamepad")) {
    path.moveTo(7, 8);
    path.lineTo(17, 8);
    path.cubicTo(20, 8, 21, 11, 20, 15);
    path.cubicTo(19.5, 18, 17.5, 18, 16, 16);
    path.lineTo(15, 15);
    path.lineTo(9, 15);
    path.lineTo(8, 16);
    path.cubicTo(6.5, 18, 4.5, 18, 4, 15);
    path.cubicTo(3, 11, 4, 8, 7, 8);
    path.moveTo(8, 10.5);
    path.lineTo(8, 13.5);
    path.moveTo(6.5, 12);
    path.lineTo(9.5, 12);
    path.moveTo(15.5, 11.5);
    path.lineTo(15.5, 11.6);
    path.moveTo(17.5, 13);
    path.lineTo(17.5, 13.1);
  } else if (name == QLatin1String("pcs")) {
    path.moveTo(3, 5);
    path.lineTo(21, 5);
    path.lineTo(21, 16);
    path.lineTo(3, 16);
    path.closeSubpath();
    path.moveTo(12, 16);
    path.lineTo(12, 20);
    path.moveTo(8.5, 20);
    path.lineTo(15.5, 20);
  } else if (name == QLatin1String("host")) {
    path.moveTo(6.5, 4);
    path.lineTo(17.5, 4);
    path.lineTo(19, 6);
    path.lineTo(19, 18);
    path.lineTo(17.5, 20);
    path.lineTo(6.5, 20);
    path.lineTo(5, 18);
    path.lineTo(5, 6);
    path.closeSubpath();
    path.moveTo(8.5, 8.5);
    path.lineTo(15.5, 8.5);
    path.moveTo(8.5, 12);
    path.lineTo(15.5, 12);
    path.moveTo(12, 16.5);
    path.lineTo(12, 16.6);
  } else if (name == QLatin1String("settings") || name == QLatin1String("sliders")) {
    path.moveTo(4, 6.5);
    path.lineTo(20, 6.5);
    path.addEllipse(QPointF(9, 6.5), 2.1, 2.1);
    path.moveTo(4, 12);
    path.lineTo(20, 12);
    path.addEllipse(QPointF(15, 12), 2.1, 2.1);
    path.moveTo(4, 17.5);
    path.lineTo(20, 17.5);
    path.addEllipse(QPointF(8, 17.5), 2.1, 2.1);
  } else if (name == QLatin1String("link")) {
    path.moveTo(10, 8);
    path.lineTo(8, 8);
    path.cubicTo(5.5, 8, 4, 9.8, 4, 12);
    path.cubicTo(4, 14.2, 5.5, 16, 8, 16);
    path.lineTo(10, 16);
    path.moveTo(14, 8);
    path.lineTo(16, 8);
    path.cubicTo(18.5, 8, 20, 9.8, 20, 12);
    path.cubicTo(20, 14.2, 18.5, 16, 16, 16);
    path.lineTo(14, 16);
    path.moveTo(8.5, 12);
    path.lineTo(15.5, 12);
  } else if (name == QLatin1String("sun")) {
    path.addEllipse(QPointF(12, 12), 4, 4);
    path.moveTo(12, 3);
    path.lineTo(12, 5.5);
    path.moveTo(12, 18.5);
    path.lineTo(12, 21);
    path.moveTo(3, 12);
    path.lineTo(5.5, 12);
    path.moveTo(18.5, 12);
    path.lineTo(21, 12);
    path.moveTo(5.6, 5.6);
    path.lineTo(7.4, 7.4);
    path.moveTo(16.6, 16.6);
    path.lineTo(18.4, 18.4);
    path.moveTo(18.4, 5.6);
    path.lineTo(16.6, 7.4);
    path.moveTo(7.4, 16.6);
    path.lineTo(5.6, 18.4);
  } else if (name == QLatin1String("search")) {
    path.addEllipse(QPointF(10.5, 10.5), 6, 6);
    path.moveTo(15, 15);
    path.lineTo(20, 20);
  } else if (name == QLatin1String("plus")) {
    path.moveTo(12, 5);
    path.lineTo(12, 19);
    path.moveTo(5, 12);
    path.lineTo(19, 12);
  } else if (name == QLatin1String("refresh")) {
    path.arcMoveTo(QRectF(4, 4, 16, 16), 40);
    path.arcTo(QRectF(4, 4, 16, 16), 40, 290);
    path.moveTo(14.5, 3.5);
    path.lineTo(19.5, 6.5);
    path.lineTo(15, 10.5);
  } else if (name == QLatin1String("download")) {
    path.moveTo(12, 4);
    path.lineTo(12, 15.5);
    path.moveTo(7.5, 11);
    path.lineTo(12, 15.5);
    path.lineTo(16.5, 11);
    path.moveTo(5, 20);
    path.lineTo(19, 20);
  } else if (name == QLatin1String("play")) {
    path.moveTo(8, 5);
    path.lineTo(19, 12);
    path.lineTo(8, 19);
    path.closeSubpath();
  } else if (name == QLatin1String("archive")) {
    path.moveTo(4, 8);
    path.lineTo(20, 8);
    path.lineTo(20, 19);
    path.lineTo(4, 19);
    path.closeSubpath();
    path.moveTo(4, 8);
    path.lineTo(7, 4);
    path.lineTo(17, 4);
    path.lineTo(20, 8);
    path.moveTo(12, 10.5);
    path.lineTo(12, 16);
    path.moveTo(9.5, 13.5);
    path.lineTo(12, 16);
    path.lineTo(14.5, 13.5);
  } else if (name == QLatin1String("pulse")) {
    path.moveTo(3, 12);
    path.lineTo(7, 12);
    path.lineTo(10, 5);
    path.lineTo(14, 19);
    path.lineTo(17, 12);
    path.lineTo(21, 12);
  }
  return path;
}

} // namespace

namespace Theme {

void setLook(const QString &look) {
  const bool dusk = look == QLatin1String("dusk");
  gLook = dusk ? QStringLiteral("dusk") : QStringLiteral("cloud");
  if (!dusk) {
    Ground = QColor(0xf4, 0xef, 0xf8);
    Surface = QColor(0xff, 0xff, 0xff);
    Raised = QColor(0xec, 0xe4, 0xf6);
    RaisedHi = QColor(0xe2, 0xd7, 0xf0);
    MenuRaised = QColor(0xf6, 0xf0, 0xfc);
    Line = QColor(0xee, 0xe7, 0xf4);
    Text = QColor(0x3a, 0x31, 0x50);
    Muted = QColor(0x7d, 0x73, 0x94);
    Faint = QColor(0xa9, 0xa0, 0xbd);
    Accent = QColor(0xf0, 0x8f, 0xae);
    AccentHi = QColor(0xf4, 0xa8, 0xc0);
    AccentSoft = QColor(0xfb, 0xe3, 0xec);
    AccentInk = QColor(0x3a, 0x1f, 0x2e);
    AccentDeep = QColor(0xb2, 0x4e, 0x74);
    AccentSoftText = QColor(0x3a, 0x1f, 0x2e);
    Ok = QColor(0x86, 0xbf, 0x7f);
    OkInk = QColor(0x1d, 0x3a, 0x1a);
    OkDeep = QColor(0x4d, 0x8a, 0x47);
    Warn = QColor(0xd9, 0x70, 0x7f);
    WarnDeep = QColor(0xa8, 0x43, 0x55);
    Pill = QColor(0x3a, 0x31, 0x50);
    PillText = QColor(0xff, 0xff, 0xff);
    Danger = QColor(0xc0, 0x56, 0x6a);
    Scroll = QColor(0xd4, 0xce, 0xe0);
  } else {
    Ground = QColor(0x1f, 0x1d, 0x2e);
    Surface = QColor(0x2b, 0x29, 0x40);
    Raised = QColor(0x37, 0x34, 0x4f);
    RaisedHi = QColor(0x43, 0x3f, 0x5f);
    MenuRaised = QColor(0x37, 0x34, 0x4f);
    Line = QColor(0x3a, 0x37, 0x52);
    Text = QColor(0xf6, 0xf1, 0xfa);
    Muted = QColor(0xbd, 0xb6, 0xd0);
    Faint = QColor(0x8a, 0x84, 0xa3);
    Accent = QColor(0xf7, 0xb2, 0xc4);
    AccentHi = QColor(0xfa, 0xc6, 0xd3);
    AccentSoft = QColor(0x4a, 0x37, 0x52);
    AccentInk = QColor(0x3a, 0x1f, 0x2e);
    AccentDeep = QColor(0xf7, 0xb2, 0xc4);
    AccentSoftText = QColor(0xf6, 0xf1, 0xfa);
    Ok = QColor(0xa8, 0xd5, 0xa2);
    OkInk = QColor(0x1d, 0x3a, 0x1a);
    OkDeep = QColor(0xbf, 0xe3, 0xba);
    Warn = QColor(0xf2, 0xa3, 0x9a);
    WarnDeep = QColor(0xf2, 0xa3, 0x9a);
    Pill = QColor(0xf6, 0xf1, 0xfa);
    PillText = QColor(0x1f, 0x1d, 0x2e);
    Danger = QColor(0xf2, 0xa3, 0x9a);
    Scroll = QColor(0x4a, 0x46, 0x66);
  }
}

QString look() {
  return gLook;
}

bool isDusk() {
  return gLook == QLatin1String("dusk");
}

QString resolveColors(QString style) {
  struct Token {
    const char *name;
    const QColor *color;
  };
  const Token tokens[] = {
    {"@accentSoftText", &AccentSoftText},
    {"@accentSoft", &AccentSoft},
    {"@accentDeep", &AccentDeep},
    {"@accentHi", &AccentHi},
    {"@accentInk", &AccentInk},
    {"@accent", &Accent},
    {"@ground", &Ground},
    {"@surface", &Surface},
    {"@raisedHi", &RaisedHi},
    {"@raised", &Raised},
    {"@menuRaised", &MenuRaised},
    {"@line", &Line},
    {"@text", &Text},
    {"@muted", &Muted},
    {"@faint", &Faint},
    {"@okDeep", &OkDeep},
    {"@okInk", &OkInk},
    {"@ok", &Ok},
    {"@warnDeep", &WarnDeep},
    {"@warn", &Warn},
    {"@pillText", &PillText},
    {"@pill", &Pill},
    {"@danger", &Danger},
    {"@scroll", &Scroll},
  };
  for (const Token &token : tokens) {
    style.replace(QLatin1String(token.name), token.color->name());
  }
  return style;
}

void apply(QApplication *app) {
  static bool fontsLoaded = false;
  if (!fontsLoaded) {
    for (const char *file : {":/solstice/resources/fonts/Fraunces-SemiBold.ttf",
                             ":/solstice/resources/fonts/Nunito-Bold.ttf",
                             ":/solstice/resources/fonts/Nunito-ExtraBold.ttf",
                             ":/solstice/resources/fonts/Nunito-SemiBold.ttf"}) {
      QFontDatabase::addApplicationFont(QString::fromLatin1(file));
    }
    fontsLoaded = true;
  }
  QFont body(QStringLiteral("Nunito"));
  body.setPixelSize(16);
  body.setWeight(QFont::DemiBold);
  app->setFont(body);
  QPalette palette = app->palette();
  palette.setColor(QPalette::Window, Ground);
  palette.setColor(QPalette::WindowText, Text);
  palette.setColor(QPalette::Base, Surface);
  palette.setColor(QPalette::AlternateBase, Raised);
  palette.setColor(QPalette::Text, Text);
  palette.setColor(QPalette::Button, Raised);
  palette.setColor(QPalette::ButtonText, Text);
  palette.setColor(QPalette::Highlight, Accent);
  palette.setColor(QPalette::HighlightedText, AccentInk);
  palette.setColor(QPalette::PlaceholderText, Faint);
  app->setPalette(palette);
  app->setStyleSheet(resolveColors(QString::fromLatin1(kStyle)));
}

int toneFor(const QString &name) {
  quint32 sum = 0;
  for (const QChar ch : name) sum = (sum * 31u + static_cast<quint32>(ch.unicode())) % 9973u;
  return static_cast<int>(sum % 9u);
}

const Pastel &pastelAt(int index) {
  static const Pastel pastels[9] = {
    {QColor(0xf7, 0xc1, 0x9a), QColor(0x4a, 0x2a, 0x14)}, // peach
    {QColor(0xf5, 0xdd, 0x9b), QColor(0x46, 0x38, 0x12)}, // butter
    {QColor(0xbc, 0xd9, 0xb0), QColor(0x26, 0x39, 0x1f)}, // sage
    {QColor(0xad, 0xdf, 0xcf), QColor(0x16, 0x3a, 0x31)}, // mint
    {QColor(0xb3, 0xcd, 0xef), QColor(0x1b, 0x2c, 0x45)}, // sky
    {QColor(0xcd, 0xbd, 0xf0), QColor(0x2f, 0x24, 0x48)}, // lavender
    {QColor(0xf2, 0xb6, 0xcf), QColor(0x4a, 0x1f, 0x33)}, // pink
    {QColor(0xf4, 0xb0, 0xa6), QColor(0x4a, 0x22, 0x1c)}, // rose
    {QColor(0xd4, 0xce, 0xe0), QColor(0x2e, 0x2a, 0x3a)}, // cloud grey
  };
  return pastels[qBound(0, index, 8)];
}

Pastel pastelFor(const QString &name) {
  return pastelAt(toneFor(name));
}

void paintCover(QPainter &painter, const QRect &rect, const QString &name, const QString &artPath, bool showName, qreal sunScale) {
  if (rect.width() <= 0 || rect.height() <= 0) return;
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
  const qreal radius = qBound(10.0, qMin(rect.width(), rect.height()) * 0.075, 24.0);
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
    const Pastel pastel = pastelFor(name);
    painter.fillRect(rect, pastel.fill);
    // A soft glow in the tile's own pastel, like Arcadia's cards.
    QRadialGradient glow(QPointF(rect.center().x(), rect.top() + rect.height() * 0.40),
                         qMax(rect.width(), rect.height()) * 0.62);
    QColor light = QColor(255, 255, 255);
    light.setAlpha(105);
    glow.setColorAt(0.0, light);
    light.setAlpha(0);
    glow.setColorAt(1.0, light);
    painter.fillRect(rect, glow);
    if (sunScale > 0.0) {
      const qreal disc = qMin(rect.width(), rect.height()) * 0.34 * sunScale;
      QColor soft = pastel.fill.lighter(116);
      painter.setPen(Qt::NoPen);
      painter.setBrush(soft);
      painter.drawEllipse(QRectF(rect.center().x() - disc / 2.0, rect.center().y() - disc / 2.0, disc, disc));
    }
  }
  if (showName) {
    QFont font(QStringLiteral("Fraunces"));
    font.setPixelSize(qBound(16, static_cast<int>(rect.width() * 0.13), 40));
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    painter.setPen(Theme::AccentInk);
    const QRect textRect = rect.adjusted(static_cast<int>(rect.width() * 0.09),
                                         static_cast<int>(rect.height() * 0.06),
                                         -static_cast<int>(rect.width() * 0.09),
                                         -static_cast<int>(rect.height() * 0.06));
    painter.drawText(textRect, Qt::AlignHCenter | Qt::AlignVCenter | Qt::TextWordWrap, name);
  } else if (art.isNull()) {
    // Like Arcadia's named tiles: the initials stand in for missing art.
    QStringList words = name.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QString initials;
    for (const QString &word : words) {
      if (!word.isEmpty()) initials.append(word.at(0).toUpper());
      if (initials.size() == 2) break;
    }
    if (initials.isEmpty()) initials = name.left(1).toUpper();
    QFont font(QStringLiteral("Fraunces"));
    font.setPixelSize(qBound(26, static_cast<int>(rect.width() * 0.36), 88));
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    painter.setPen(pastelFor(name).ink);
    painter.drawText(rect, Qt::AlignCenter, initials);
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
  Q_UNUSED(artPath);
  QPixmap result(size);
  result.fill(Ground);
  QPainter painter(&result);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const Pastel pastel = pastelFor(name);
  QRadialGradient glow(QPointF(size.width() * 0.30, size.height() * 0.34),
                       qMax(size.width(), size.height()) * 0.85);
  QColor tint = pastel.fill;
  const bool dusk = isDusk();
  tint.setAlpha(dusk ? 115 : 175);
  glow.setColorAt(0.0, tint);
  tint.setAlpha(dusk ? 46 : 70);
  glow.setColorAt(0.55, tint);
  tint.setAlpha(0);
  glow.setColorAt(1.0, tint);
  painter.fillRect(result.rect(), glow);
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

QIcon badgeIcon(const QString &name, const Pastel &pastel, int size) {
  QPixmap pixmap(size, size);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setPen(Qt::NoPen);
  painter.setBrush(pastel.fill);
  painter.drawRoundedRect(QRectF(0.5, 0.5, size - 1.0, size - 1.0), size * 0.29, size * 0.29);
  const qreal inset = size * 0.24;
  painter.translate(inset, inset);
  painter.scale((size - inset * 2.0) / 24.0, (size - inset * 2.0) / 24.0);
  painter.setPen(QPen(pastel.ink, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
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
  line->setContentsMargins(0, 11, 0, 11);
  line->setSpacing(18);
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
    painter.setPen(QPen(Theme::OkDeep, 1.5));
    painter.setBrush(Theme::Ok);
    painter.drawEllipse(circle);
  } else if (state_ == -1) {
    painter.setPen(QPen(Theme::Accent, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(circle);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::Accent);
    painter.save();
    painter.setClipRect(QRectF(circle.center().x(), circle.top() - 1.0, circle.width(), circle.height() + 2.0));
    painter.drawEllipse(circle);
    painter.restore();
  } else {
    painter.setPen(QPen(Theme::Muted, 2.0));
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
  const Pastel pastel = state_ == QLatin1String("high") ? Theme::pastelAt(6)
    : state_ == QLatin1String("up") ? Theme::pastelAt(2)
    : state_ == QLatin1String("rising") ? Theme::pastelAt(5)
    : Theme::pastelAt(8);
  painter.fillRect(area, pastel.fill);
  QRadialGradient glow(QPointF(area.center().x(), area.top() + area.height() * 0.42), area.width() * 0.62);
  QColor light = pastel.fill.lighter(118);
  light.setAlpha(210);
  glow.setColorAt(0.0, light);
  light.setAlpha(0);
  glow.setColorAt(1.0, light);
  painter.fillRect(area, glow);
  const qreal discW = qMax<qreal>(40.0, area.height() * (sunScale_ > 0.0 ? sunScale_ : 0.34));
  QColor disc = pastel.fill.lighter(109);
  painter.setPen(Qt::NoPen);
  painter.setBrush(disc);
  painter.drawEllipse(QRectF(area.center().x() - discW / 2.0, area.top() + area.height() * horizon_ - discW, discW, discW * 2.0));
  if (scrim_ > 0.0) {
    QLinearGradient shade(area.topLeft(), area.bottomLeft());
    QColor base(255, 255, 255);
    base.setAlpha(0);
    shade.setColorAt(0.0, base);
    base.setAlpha(static_cast<int>(70 * scrim_));
    shade.setColorAt(0.65, base);
    base.setAlpha(static_cast<int>(115 * scrim_));
    shade.setColorAt(1.0, base);
    painter.fillRect(area, shade);
  }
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
  if (isChecked()) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(hover_ ? Theme::AccentHi : Theme::Accent);
    painter.drawRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
    const qreal knob = pill.height() - 8.0;
    painter.setBrush(Theme::Surface);
    painter.drawEllipse(QRectF(pill.right() - knob - 4.0, pill.top() + 4.0, knob, knob));
  } else {
    painter.setPen(QPen(hover_ ? Theme::Accent : Theme::Muted, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
    const qreal knob = pill.height() - 13.0;
    painter.setPen(Qt::NoPen);
    painter.setBrush(hover_ ? Theme::Accent : Theme::Muted);
    painter.drawEllipse(QRectF(pill.left() + 6.0, pill.center().y() - knob / 2.0, knob, knob));
  }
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
  if (!isEnabled()) painter.setOpacity(0.5);
  const int coverHeight = tileCoverHeight(width_);
  const QRect cover(7, 7, width_ - 14, coverHeight);
  if (hasFocus()) {
    painter.setPen(QPen(Theme::Accent, 4.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(cover).adjusted(-4.0, -4.0, 4.0, 4.0), 19.0, 19.0);
  } else if (hover_) {
    painter.setPen(QPen(Theme::AccentHi, 3.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(cover).adjusted(-3.0, -3.0, 3.0, 3.0), 18.0, 18.0);
  }
  Theme::paintCover(painter, cover, name_, artPath_, false);
  if (selected_) {
    const QPointF center(cover.right() - 16, cover.top() + 16);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::Accent);
    painter.drawEllipse(center, 12.0, 12.0);
    painter.save();
    painter.translate(center.x() - 8.0, center.y() - 8.0);
    painter.scale(16.0 / 24.0, 16.0 / 24.0);
    painter.setPen(QPen(Theme::AccentInk, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(iconPath(QStringLiteral("check")));
    painter.restore();
  }
  if (!tag_.isEmpty()) {
    QFont font(QStringLiteral("Nunito"));
    font.setPixelSize(12);
    font.setWeight(QFont::ExtraBold);
    painter.setFont(font);
    const QFontMetrics metrics(font);
    const int textWidth = metrics.horizontalAdvance(tag_);
    const QRectF pill(cover.left() + 9, cover.bottom() - 31, textWidth + 18, 23);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::Accent);
    painter.drawRoundedRect(pill, 11.5, 11.5);
    painter.setPen(Theme::AccentInk);
    painter.drawText(pill, Qt::AlignCenter, tag_);
  }
  const int nameTop = cover.bottom() + 9;
  int textLeft = 7;
  if (pinned_) {
    painter.save();
    painter.translate(7, nameTop + 2);
    painter.scale(16.0 / 24.0, 16.0 / 24.0);
    painter.setPen(QPen(Theme::AccentDeep, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(iconPath(QStringLiteral("pin")));
    painter.restore();
    textLeft = 28;
  }
  QFont nameFont(QStringLiteral("Nunito"));
  nameFont.setPixelSize(15);
  nameFont.setWeight(QFont::Bold);
  painter.setFont(nameFont);
  painter.setPen(Theme::Text);
  const QFontMetrics metrics(nameFont);
  const QRect nameRect(textLeft, nameTop, width_ - textLeft - 7, 22);
  painter.drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                   metrics.elidedText(name_, Qt::ElideRight, nameRect.width()));
  if (!hint_.isEmpty()) {
    QFont hintFont(QStringLiteral("Nunito"));
    hintFont.setPixelSize(12);
    hintFont.setWeight(QFont::DemiBold);
    painter.setFont(hintFont);
    painter.setPen(Theme::Muted);
    const QFontMetrics hintMetrics(hintFont);
    const QRect hintRect(textLeft, nameTop + 22, width_ - textLeft - 7, 16);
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
  layout->setContentsMargins(30, 26, 30, 28);
  layout->setSpacing(16);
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
