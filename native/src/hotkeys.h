#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <functional>

class QSocketNotifier;

class GlobalHotkeys : public QObject {
public:
  explicit GlobalHotkeys(QObject *parent = nullptr);
  ~GlobalHotkeys() override;
  bool bind(const QString &name, std::function<void()> callback);
  bool bound(const QString &name) const { return bound_.value(name, false); }
  QString shortcut(const QString &name) const;
  bool available() const;

private:
  void poll();
  struct Private;
  Private *d = nullptr;
  QHash<QString, bool> bound_;
};
