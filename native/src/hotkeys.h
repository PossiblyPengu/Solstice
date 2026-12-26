#pragma once

#include <QObject>
#include <functional>

class QSocketNotifier;

class GlobalHotkeys : public QObject {
public:
  explicit GlobalHotkeys(QObject *parent = nullptr);
  ~GlobalHotkeys() override;
  bool bind(const QString &name, std::function<void()> callback);
  bool available() const;

private:
  void poll();
  struct Private;
  Private *d = nullptr;
};
