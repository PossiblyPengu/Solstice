#pragma once

#include <QAbstractButton>
#include <QColor>
#include <QDialog>
#include <QFont>
#include <QIcon>
#include <QLabel>
#include <QPixmap>
#include <QString>
#include <QWidget>
#include <QtGlobal>

class QApplication;
class QEnterEvent;
class QFrame;
class QHBoxLayout;
class QKeyEvent;
class QMouseEvent;
class QPainter;
class QPushButton;
class QShowEvent;
class QVBoxLayout;

// What every Solstice window shares: the night sky it is set in, its one warm
// colour, its type and its buttons.
namespace Theme {

inline const QColor Night{0x0e, 0x12, 0x20};
inline const QColor Dusk{0x17, 0x1d, 0x30};
inline const QColor Raise{0x22, 0x2a, 0x43};
inline const QColor Line{0x30, 0x3a, 0x5a};
inline const QColor Text{0xf1, 0xf2, 0xf7};
inline const QColor Quiet{0xa7, 0xaf, 0xc8};
inline const QColor Sun{0xff, 0xb9, 0x38};
inline const QColor SunInk{0x25, 0x1a, 0x04};
inline const QColor Ember{0xff, 0x85, 0x66};

void apply(QApplication *app);

// The sky and the sun of a drawn cover, the same one for the same name every time.
int toneFor(const QString &name);

// Paints a 2:3 cover into rect: the game's own picture when it has one, or the
// sky with the sun on the horizon and the name over it.
void paintCover(QPainter &painter, const QRect &rect, const QString &name, const QString &artPath, bool showName = true, qreal sunScale = 1.0);
QPixmap coverPixmap(const QString &name, const QString &artPath, const QSize &size, bool showName = true);
// The same cover, softened and darkened, for the back of a game's page.
QPixmap backdropPixmap(const QString &name, const QString &artPath, const QSize &size);

QLabel *label(const QString &text, const QString &role = QString(), QWidget *parent = nullptr);
QPushButton *button(const QString &text, const QString &kind = QString(), QWidget *parent = nullptr);
// The small line marks the window draws: a pin, a tick, a cross, a chevron.
QIcon icon(const QString &name, const QColor &color = Text, int size = 18);
// One line of a settings or host list: what it is, a quiet word about it and
// the control on the right.
QWidget *row(const QString &title, const QString &hint, QWidget *control, QWidget *parent = nullptr);
QFrame *divider(QWidget *parent = nullptr);
// A choice that says what it is and, quietly, what it does.
QPushButton *optionButton(const QString &title, const QString &hint, QWidget *parent = nullptr);
// A button that is nothing but text and a small mark, for quiet actions.
QLabel *kbd(const QString &text, QWidget *parent = nullptr);

// The sun as a sign of life: up, on its way, or set.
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

// The sky of the host's overview: the sun's place is the state of things.
class Sky : public QWidget {
public:
  explicit Sky(QWidget *parent = nullptr);
  void setState(const QString &state);
  void setRadius(int radius);
  void setHorizon(qreal fraction);
  void setSunScale(qreal fraction);
  // Darkens the lower part for text over the sky, clipped to the rounded shape.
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

// A panel that opens over the app, as the sheets of the old window did.
class Sheet : public QDialog {
public:
  explicit Sheet(QWidget *parent = nullptr, bool wide = false);
  void setSheetTitle(const QString &title);
  QVBoxLayout *content() const { return content_; }
  QHBoxLayout *actions() const { return actions_; }
protected:
  void showEvent(QShowEvent *event) override;
private:
  QLabel *title_ = nullptr;
  QVBoxLayout *content_ = nullptr;
  QHBoxLayout *actions_ = nullptr;
};

} // namespace Theme
