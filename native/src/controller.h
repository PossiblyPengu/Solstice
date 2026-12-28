#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

#ifdef Q_OS_LINUX
struct _SDL_GameController;
#endif

// A controller in front of the menu: SDL on Linux, XInput on Windows. It says
// which buttons are pressed by name — a, b, x, y, l1, r1, l2, r2, up, down,
// left, right, start or select — the way the old window's controller did: the
// directions and the triggers repeat while held, and nothing is said while
// none of Solstice's windows is in front.
class ControllerWatcher : public QObject {
  Q_OBJECT
public:
  explicit ControllerWatcher(QObject *parent = nullptr);
  void start();
signals:
  void pressed(const QString &name);
private:
  void tick();
  QSet<QString> pressedNow() const;
  QHash<QString, qint64> held_;
  QElapsedTimer clock_;
#ifdef Q_OS_LINUX
  QList<_SDL_GameController *> pads_;
#endif
};
