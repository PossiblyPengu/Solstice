#pragma once

#include <QAbstractButton>
#include <QColor>
#include <QDialog>
#include <QFont>
#include <QIcon>
#include <QLabel>
#include <QPixmap>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <QtGlobal>

class QApplication;
class QEnterEvent;
class QEvent;
class QFrame;
class QHBoxLayout;
class QKeyEvent;
class QMouseEvent;
class QPainter;
class QPushButton;
class QShowEvent;
class QVBoxLayout;

// Solstice follows Arcadia's design language (Arcadia DESIGN.md): a pale lavender
// ground, white cards, soft pastels, rounded shapes, plum text and one pink accent.
// Its two schemes are Arcadia's cloud (light pastels) and dusk (pastels in the dark).
namespace Theme {

inline QColor Ground{0xf4, 0xef, 0xf8};
inline QColor Surface{0xff, 0xff, 0xff};
inline QColor Raised{0xec, 0xe4, 0xf6};
inline QColor RaisedHi{0xe2, 0xd7, 0xf0};
inline QColor MenuRaised{0xf6, 0xf0, 0xfc};
inline QColor Line{0xee, 0xe7, 0xf4};
inline QColor Text{0x3a, 0x31, 0x50};
inline QColor Muted{0x7d, 0x73, 0x94};
inline QColor Faint{0xa9, 0xa0, 0xbd};
inline QColor Accent{0xf0, 0x8f, 0xae};
inline QColor AccentHi{0xf4, 0xa8, 0xc0};
inline QColor AccentSoft{0xfb, 0xe3, 0xec};
inline QColor AccentInk{0x3a, 0x1f, 0x2e};
inline QColor AccentDeep{0xb2, 0x4e, 0x74};
inline QColor AccentSoftText{0x3a, 0x1f, 0x2e};
inline QColor Ok{0x86, 0xbf, 0x7f};
inline QColor OkInk{0x1d, 0x3a, 0x1a};
inline QColor OkDeep{0x4d, 0x8a, 0x47};
inline QColor Warn{0xd9, 0x70, 0x7f};
inline QColor WarnDeep{0xa8, 0x43, 0x55};
inline QColor Pill{0x3a, 0x31, 0x50};
inline QColor PillText{0xff, 0xff, 0xff};
inline QColor Danger{0xc0, 0x56, 0x6a};
inline QColor Scroll{0xd4, 0xce, 0xe0};

struct Pastel {
  QColor fill;
  QColor ink;
};

void apply(QApplication *app);
// Switches every colour between Arcadia's two schemes ("cloud" or "dusk").
void setLook(const QString &look);
QString look();
bool isDusk();
// Replaces the @colour tokens a stylesheet template uses with the scheme's colours.
QString resolveColors(QString style);

// The pastel pair for a name, the same one for the same name every time.
int toneFor(const QString &name);
const Pastel &pastelAt(int index);
Pastel pastelFor(const QString &name);

// Paints a 2:3 cover into rect: the game's own picture when it has one, or a pastel
// tile with its name or initials, so a library with no art still looks finished.
void paintCover(QPainter &painter, const QRect &rect, const QString &name, const QString &artPath, bool showName = true, qreal sunScale = 1.0);
QPixmap coverPixmap(const QString &name, const QString &artPath, const QSize &size, bool showName = true);
// A soft pastel wash behind a game's page.
QPixmap backdropPixmap(const QString &name, const QString &artPath, const QSize &size);

QLabel *label(const QString &text, const QString &role = QString(), QWidget *parent = nullptr);
QPushButton *button(const QString &text, const QString &kind = QString(), QWidget *parent = nullptr);
// The small line marks the window draws: a pin, a tick, a cross, a chevron.
QIcon icon(const QString &name, const QColor &color = Text, int size = 18);
// The same mark in the dark ink of a pastel chip, as the settings rail and tabs use it.
QIcon badgeIcon(const QString &name, const Pastel &pastel, int size = 34);
// One line of a settings or host list: what it is, a quiet word about it and
// the control on the right.
QWidget *row(const QString &title, const QString &hint, QWidget *control, QWidget *parent = nullptr);
QFrame *divider(QWidget *parent = nullptr);
// A choice that says what it is and, quietly, what it does. With an icon it
// carries a pastel badge beside the words, for choices picked by sight.
QPushButton *optionButton(const QString &title, const QString &hint, QWidget *parent = nullptr,
                          const QString &iconName = QString(), int pastelIndex = -1);
// A button that is nothing but text and a small mark, for quiet actions.
QLabel *kbd(const QString &text, QWidget *parent = nullptr);

// A controller button drawn as a pastel badge: the face buttons as coloured
// rounds, the shoulders and menu buttons as quiet pills.
class PadGlyph : public QWidget {
public:
  explicit PadGlyph(const QString &name, QWidget *parent = nullptr);
  QSize sizeHint() const override;
protected:
  void paintEvent(QPaintEvent *event) override;
private:
  QString name_;
};
QWidget *padGlyph(const QString &name, QWidget *parent = nullptr);
// Several controller buttons with quiet plus signs between them.
QWidget *padCombo(const QStringList &names, QWidget *parent = nullptr);

// The status mark: up (green), on its way (accent) or down (muted ring).
class SunMark : public QWidget {
public:
  explicit SunMark(QWidget *parent = nullptr);
  // -1 while checking, 0 down, 1 up.
  void setState(int state);
  int state() const { return state_; }
  QSize sizeHint() const override { return {16, 16}; }
protected:
  void paintEvent(QPaintEvent *event) override;
private:
  int state_ = -1;
};

// The pastel banner at the top of the host's overview: its state sets the pastel.
class Sky : public QWidget {
public:
  explicit Sky(QWidget *parent = nullptr);
  void setState(const QString &state);
  void setRadius(int radius);
  void setHorizon(qreal fraction);
  void setSunScale(qreal fraction);
  // Darkens the lower part for text over the card, clipped to the rounded shape.
  void setScrim(qreal fraction) { scrim_ = fraction; }
protected:
  void paintEvent(QPaintEvent *event) override;
private:
  QString state_ = QStringLiteral("down");
  int radius_ = 0;
  qreal horizon_ = 0.78;
  qreal sunScale_ = 0.18;
  qreal scrim_ = 0.0;
};

class Switch : public QAbstractButton {
public:
  explicit Switch(QWidget *parent = nullptr);
  QSize sizeHint() const override { return {54, 31}; }
  bool event(QEvent *event) override;
protected:
  void paintEvent(QPaintEvent *event) override;
private:
  bool hover_ = false;
};

// One game in a shelf: its cover, its name and a small word about it.
class CoverTile : public QAbstractButton {
  Q_OBJECT
public:
  CoverTile(const QString &name, const QString &artPath, const QString &tag, bool pinned,
            int width = 154, QWidget *parent = nullptr);
  QString name() const { return name_; }
  void setTag(const QString &tag);
  void setHint(const QString &hint);
  void setSelected(bool selected);
  bool selected() const { return selected_; }
protected:
  void paintEvent(QPaintEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void enterEvent(QEnterEvent *event) override;
  void leaveEvent(QEvent *event) override;
private:
  QString name_;
  QString artPath_;
  QString tag_;
  QString hint_;
  bool pinned_ = false;
  int width_ = 154;
  bool hover_ = false;
  bool selected_ = false;
};

// A panel that opens over the app, dimming the app behind it, as the sheets of
// the old window did.
class Sheet : public QDialog {
public:
  explicit Sheet(QWidget *parent = nullptr, bool wide = false);
  void setSheetTitle(const QString &title);
  void setPadHints(bool on, const QString &extra = QString());
  QVBoxLayout *content() const { return content_; }
  QHBoxLayout *actions() const { return actions_; }
protected:
  void showEvent(QShowEvent *event) override;
  void paintEvent(QPaintEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
private:
  void adjustGeometry();
  QLabel *title_ = nullptr;
  QVBoxLayout *content_ = nullptr;
  QHBoxLayout *actions_ = nullptr;
  QWidget *card_ = nullptr;
  QWidget *padHints_ = nullptr;
  QHBoxLayout *padHintsLayout_ = nullptr;
  QPointer<QWidget> ownerWindow_;
  bool wide_ = false;
  bool padHintsOn_ = false;
  QString padHintsExtra_;
};

} // namespace Theme
