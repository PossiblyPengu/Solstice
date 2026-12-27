#include "hotkeys.h"

#include <QSocketNotifier>
#include <QString>
#include <functional>

#ifdef Q_OS_LINUX
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <map>
#endif

struct GlobalHotkeys::Private {
#ifdef Q_OS_LINUX
  Display *display = nullptr;
  Window root = 0;
  QSocketNotifier *notifier = nullptr;
  std::map<unsigned int, std::function<void()>> callbacks;
#endif
};

GlobalHotkeys::GlobalHotkeys(QObject *parent) : QObject(parent), d(new Private) {
#ifdef Q_OS_LINUX
  d->display = XOpenDisplay(nullptr);
  if (d->display) {
    d->root = DefaultRootWindow(d->display);
    d->notifier = new QSocketNotifier(ConnectionNumber(d->display), QSocketNotifier::Read, this);
    connect(d->notifier, &QSocketNotifier::activated, this, [this]() { poll(); });
  }
#endif
}

GlobalHotkeys::~GlobalHotkeys() {
#ifdef Q_OS_LINUX
  if (d->display) {
    XUngrabKey(d->display, AnyKey, AnyModifier, d->root);
    XCloseDisplay(d->display);
  }
#endif
  delete d;
}

bool GlobalHotkeys::available() const {
#ifdef Q_OS_LINUX
  return d->display != nullptr;
#else
  return false;
#endif
}

bool GlobalHotkeys::bind(const QString &name, std::function<void()> callback) {
#ifdef Q_OS_LINUX
  if (!d->display) return false;
  KeySym key = NoSymbol;
  if (name == QLatin1String("overlay")) key = XK_s;
  else if (name == QLatin1String("stats")) key = XK_p;
  if (key == NoSymbol) return false;
  const KeyCode code = XKeysymToKeycode(d->display, key);
  if (code == 0) return false;
  const unsigned int modifiers = ControlMask | ShiftMask;
  const unsigned int extra[] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};
  for (unsigned int add : extra) {
    XGrabKey(d->display, code, modifiers | add, d->root, True, GrabModeAsync, GrabModeAsync);
  }
  XFlush(d->display);
  d->callbacks[static_cast<unsigned int>(code)] = std::move(callback);
  bound_.insert(name, true);
  return true;
#else
  Q_UNUSED(name);
  Q_UNUSED(callback);
  return false;
#endif
}

QString GlobalHotkeys::shortcut(const QString &name) const {
  if (name == QLatin1String("overlay")) return QStringLiteral("Ctrl+Shift+S");
  if (name == QLatin1String("stats")) return QStringLiteral("Ctrl+Shift+P");
  return QString();
}

void GlobalHotkeys::poll() {
#ifdef Q_OS_LINUX
  if (!d->display) return;
  while (XPending(d->display) > 0) {
    XEvent event;
    XNextEvent(d->display, &event);
    if (event.type == KeyPress) {
      const unsigned int state = static_cast<unsigned int>(event.xkey.state) & ~(LockMask | Mod2Mask);
      if ((state & (ControlMask | ShiftMask)) == (ControlMask | ShiftMask)) {
        auto it = d->callbacks.find(static_cast<unsigned int>(event.xkey.keycode));
        if (it != d->callbacks.end() && it->second) it->second();
      }
    }
  }
#endif
}
