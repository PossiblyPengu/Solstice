#pragma once

#include "config.h"

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>

class QNetworkAccessManager;
class QTcpSocket;

struct StatsInfo {
  double fps = 0;
  double mbps = 0;
  double ms = 0;
  double loss = 0;
  QString codec;
  bool hasFps = false;
  bool hasMbps = false;
  bool hasMs = false;
  bool hasLoss = false;
  qint64 reportedAt = 0;
};

struct StreamOptions {
  QString address;
  QString appName;
  Preset preset;
  bool hasPreset = false;
  QString presetMode = QStringLiteral("auto");
  InputChoice input;
  QString launchName;
  bool performanceOverlay = false;
};

class Engine : public QObject {
  Q_OBJECT
public:
  explicit Engine(QObject *parent = nullptr);
  ~Engine() override;

  static QStringList streamArgs(const StreamOptions &options);
  static QStringList pairArgs(const QString &address, const QString &pin);
  static QStringList quitArgs(const QString &address);
  static QStringList listingArgs(const QString &address, bool csv = false);

  void refresh();
  bool available() const;
  QString label() const;
  QString path() const;
  QString version();

  void listApps(const QString &address);
  void listArt(const QString &address, const QString &hostId);
  void pair(const QString &address);
  void cancelPairing();
  void startStream(const StreamOptions &options);
  void switchStreamPreset(const StreamOptions &options);
  void stopStream();
  void quitGame(const QString &address);
  bool streaming() const { return streamProc_ != nullptr || reconnectTimer_->isActive(); }
  bool onScreen() const { return onScreen_; }
  QString currentAddress() const { return activeOptions_.address; }
  QString currentApp() const { return activeOptions_.appName; }
  QString currentPresetMode() const { return activeOptions_.presetMode; }
  qint64 startedAt() const { return startedAt_; }
  StatsInfo stats() const { return stats_; }
  void resetStats();

  void probeAsync(const QString &address, int timeoutMs, std::function<void(bool)> done);
  void testConnection(const QString &address, std::function<void(bool, int, const QString &)> done);
  void wake(const QString &address, const QString &mac);
  void discover();
  void downloadEngine();

signals:
  void engineChanged();
  void appsListed(const QString &address, bool ok, const QStringList &apps, const QString &message);
  void artListed(const QString &address, const QString &hostId,
                 const QHash<QString, QString> &art, const QHash<QString, int> &ids);
  void pairingStarted(const QString &address, const QString &pin);
  void pairingFinished(bool ok, const QString &message);
  void sessionChanged();
  void statsChanged(const StatsInfo &info);
  void streamEnded(bool failed, const QString &message);
  void reconnecting(int attempt);
  void wakeFinished(bool ok, const QString &message);
  void discovered(const QString &address, const QString &name, const QString &uid);
  void discoveryFinished();
  void downloadFinished(bool ok, const QString &message);

private:
  struct Command {
    QString program;
    QStringList args;
    bool flatpak = false;
  };
  struct Asset {
    QString name;
    QString url;
  };

  Command resolve() const;
  Command commandFor(const QStringList &args, const QHash<QString, QString> &env = {}) const;
  QString engineDir() const;
  QString downloadedPath() const;
  QString bundledPath() const;
  QString configuredServerInfo(const QString &address) const;
  void launchStream();
  void feedStats(const QByteArray &chunk);
  void parseStatsLine(const QString &line);
  void stopProcess(QProcess *process, bool force = false);
  void failStream(const QString &message);
  void checkWake();

  mutable bool resolved_ = false;
  mutable Command command_;
  mutable bool haveCommand_ = false;
  mutable bool versionLooked_ = false;
  mutable QString version_;

  QProcess *streamProc_ = nullptr;
  QProcess *pairProc_ = nullptr;
  QProcess *listProc_ = nullptr;
  QTimer *reconnectTimer_ = nullptr;
  QTimer *wakeTimer_ = nullptr;
  QTimer *killTimer_ = nullptr;
  QElapsedTimer wakeClock_;
  QNetworkAccessManager *network_ = nullptr;

  StreamOptions activeOptions_;
  StreamOptions lastOptions_;
  bool stopping_ = false;
  bool quitting_ = false;
  bool onScreen_ = false;
  bool pendingStop_ = false;
  bool switching_ = false;
  StreamOptions switchOptions_;
  int reconnectAttempts_ = 0;
  QString lastStreamError_;
  QString currentAddressForWake_;
  QString outputBuffer_;
  qint64 startedAt_ = 0;
  StatsInfo stats_;
};
