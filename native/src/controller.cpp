#include "controller.h"

#include <QApplication>
#include <QList>
#include <QTimer>
#include <QtGlobal>
#include <initializer_list>

#ifdef Q_OS_LINUX
#include <SDL.h>
#endif

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>
#endif

namespace {

// The same feel as the old window: a direction or a trigger repeats after a
// short hold and then keeps going while it stays pressed.
const int kRepeatAfter = 380;
const int kRepeatEvery = 110;
// About 0.55 and 0.4 of the full range.
const int kStickThreshold = 18000;
const int kTriggerThreshold = 13000;
#ifdef Q_OS_WIN
const int kXInputTrigger = 100; // of 255
using XInputGetStateFn = DWORD (WINAPI *)(DWORD, XINPUT_STATE *);
XInputGetStateFn gXInputGetState = nullptr;
#endif

bool repeats(const QString &name) {
  return name == QLatin1String("up") || name == QLatin1String("down")
      || name == QLatin1String("left") || name == QLatin1String("right")
      || name == QLatin1String("l2") || name == QLatin1String("r2");
}

QString stickDirection(int x, int y) {
  if (qAbs(x) < kStickThreshold && qAbs(y) < kStickThreshold) return QString();
  if (qAbs(x) > qAbs(y)) return x < 0 ? QStringLiteral("left") : QStringLiteral("right");
  return y < 0 ? QStringLiteral("up") : QStringLiteral("down");
}

} // namespace

ControllerWatcher::ControllerWatcher(QObject *parent) : QObject(parent) {}

void ControllerWatcher::start() {
#ifdef Q_OS_LINUX
  if (SDL_Init(SDL_INIT_GAMECONTROLLER) != 0) return;
  for (int index = 0; index < SDL_NumJoysticks(); ++index) {
    if (!SDL_IsGameController(index)) continue;
    if (SDL_GameController *pad = SDL_GameControllerOpen(index)) pads_.append(pad);
  }
#endif
#ifdef Q_OS_WIN
  for (const wchar_t *library : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
    HMODULE module = LoadLibraryW(library);
    if (!module) continue;
    gXInputGetState = reinterpret_cast<XInputGetStateFn>(GetProcAddress(module, "XInputGetState"));
    if (gXInputGetState) break;
    FreeLibrary(module);
  }
  if (!gXInputGetState) return;
#endif
  clock_.start();
  auto *timer = new QTimer(this);
  timer->setInterval(16);
  connect(timer, &QTimer::timeout, this, &ControllerWatcher::tick);
  timer->start();
}

void ControllerWatcher::tick() {
#ifdef Q_OS_LINUX
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    if (event.type == SDL_CONTROLLERDEVICEADDED) {
      if (SDL_GameController *pad = SDL_GameControllerOpen(event.cdevice.which)) pads_.append(pad);
    } else if (event.type == SDL_CONTROLLERDEVICEREMOVED) {
      for (int index = pads_.size() - 1; index >= 0; --index) {
        SDL_GameController *pad = pads_.at(index);
        SDL_Joystick *stick = pad ? SDL_GameControllerGetJoystick(pad) : nullptr;
        if (stick && SDL_JoystickInstanceID(stick) == event.cdevice.which) {
          pads_.removeAt(index);
          SDL_GameControllerClose(pad);
        }
      }
    }
  }
#endif
  const bool active = QApplication::activeWindow() != nullptr;
  const QSet<QString> pressed = pressedNow();
  const qint64 now = clock_.elapsed();
  for (auto it = held_.begin(); it != held_.end();) {
    if (pressed.contains(it.key())) ++it;
    else it = held_.erase(it);
  }
  for (const QString &name : pressed) {
    auto it = held_.find(name);
    if (it == held_.end()) {
      // Buttons already down when Solstice comes forward were meant for
      // whatever was in front of it, so they count only once let go.
      held_.insert(name, active ? now + kRepeatAfter : -1);
      if (active) emit pressed(name);
    } else if (active && it.value() >= 0 && now >= it.value() && repeats(name)) {
      it.value() = now + kRepeatEvery;
      emit pressed(name);
    }
  }
}

QSet<QString> ControllerWatcher::pressedNow() const {
  QSet<QString> pressed;
#ifdef Q_OS_LINUX
  struct ButtonName { SDL_GameControllerButton button; const char *name; };
  static const ButtonName kButtons[] = {
    {SDL_CONTROLLER_BUTTON_A, "a"}, {SDL_CONTROLLER_BUTTON_B, "b"},
    {SDL_CONTROLLER_BUTTON_X, "x"}, {SDL_CONTROLLER_BUTTON_Y, "y"},
    {SDL_CONTROLLER_BUTTON_DPAD_UP, "up"}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, "down"},
    {SDL_CONTROLLER_BUTTON_DPAD_LEFT, "left"}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, "right"},
    {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, "l1"}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, "r1"},
    {SDL_CONTROLLER_BUTTON_START, "start"}, {SDL_CONTROLLER_BUTTON_BACK, "select"},
  };
  for (SDL_GameController *pad : pads_) {
    if (!pad) continue;
    for (const ButtonName &entry : kButtons) {
      if (SDL_GameControllerGetButton(pad, entry.button)) pressed.insert(QString::fromLatin1(entry.name));
    }
    if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > kTriggerThreshold) pressed.insert(QStringLiteral("l2"));
    if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > kTriggerThreshold) pressed.insert(QStringLiteral("r2"));
    const QString direction = stickDirection(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX),
                                             SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY));
    if (!direction.isEmpty()) pressed.insert(direction);
  }
#endif
#ifdef Q_OS_WIN
  if (gXInputGetState) {
    struct ButtonName { WORD mask; const char *name; };
    static const ButtonName kButtons[] = {
      {XINPUT_GAMEPAD_DPAD_UP, "up"}, {XINPUT_GAMEPAD_DPAD_DOWN, "down"},
      {XINPUT_GAMEPAD_DPAD_LEFT, "left"}, {XINPUT_GAMEPAD_DPAD_RIGHT, "right"},
      {XINPUT_GAMEPAD_A, "a"}, {XINPUT_GAMEPAD_B, "b"},
      {XINPUT_GAMEPAD_X, "x"}, {XINPUT_GAMEPAD_Y, "y"},
      {XINPUT_GAMEPAD_LEFT_SHOULDER, "l1"}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, "r1"},
      {XINPUT_GAMEPAD_START, "start"}, {XINPUT_GAMEPAD_BACK, "select"},
    };
    for (DWORD index = 0; index < XUSER_MAX_COUNT; ++index) {
      XINPUT_STATE state{};
      if (gXInputGetState(index, &state) != ERROR_SUCCESS) continue;
      const XINPUT_GAMEPAD &pad = state.Gamepad;
      for (const ButtonName &entry : kButtons) {
        if (pad.wButtons & entry.mask) pressed.insert(QString::fromLatin1(entry.name));
      }
      if (pad.bLeftTrigger > kXInputTrigger) pressed.insert(QStringLiteral("l2"));
      if (pad.bRightTrigger > kXInputTrigger) pressed.insert(QStringLiteral("r2"));
      const QString direction = stickDirection(pad.sThumbLX, pad.sThumbLY);
      if (!direction.isEmpty()) pressed.insert(direction);
    }
  }
#endif
  return pressed;
}
