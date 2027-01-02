#pragma once

#include "config.h"

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <atomic>
#include <memory>
#include <mutex>

class QNetworkAccessManager;
class QTcpSocket;
class QUdpSocket;

struct StatsInfo {
  double fps = 0;
  double mbps = 0;
  double ms = 0;
  double loss = 0;
  QString codec;
  bool hasFps = false;
  bool hasMbps = false;
  bool hasMs = false;
  bool hasRtt = false;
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
  bool statusEvents = false;
  bool yuv444 = false;
  bool framePacing = false;
  QString audioConfig = QStringLiteral("stereo");
  QString videoDecoder = QStringLiteral("auto");
  QString videoRenderer = QStringLiteral("auto");
  bool reverseScroll = false;
  bool keepAwake = true;
  bool multiController = true;
  bool muteOnFocusLoss = false;
  bool backgroundGamepad = false;
  bool touchscreenTrackpad = false;
  int packetSize = 0;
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
  bool supportsStatusEvents() const;
  QString label() const;
  QString path() const;
  QString version();

  void listApps(const QString &address);
  void listArt(const QString &address, const QString &hostId);
  void pair(const QString &address);
  void cancelPairing();
  void startStream(const StreamOptions &options);
  void switchStreamPreset(const StreamOptions &options);
  bool pasteClipboard();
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
  void pasteFinished(const QString &result, bool truncated, int limit);
  void streamEnded(bool failed, const QString &message);
  void reconnecting(int attempt);
  void wakeFinished(bool ok, const QString &message);
  void discovered(const QString &address, const QString &name, const QString &uid, const QString &mac);
  void discoveryFinished();
  void downloadFinished(bool ok, const QString &message);
  void errorReported(const QString &source, const QString &message);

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
  QString engineConfigFile() const;
  QString artDir() const;
  QString configuredServerInfo(const QString &address) const;
  void launchStream();
  void runPairInEngineWindow(const QString &address, const QString &pin);
  void feedStats(const QByteArray &chunk);
  void parseStatsLine(const QString &line);
  void handleStatusEvent(const QString &json);
  void stopProcess(QProcess *process, bool force = false);
  void failStream(const QString &message);
  void checkWake();
  void discoverMulticast(const QStringList &ownAddresses);
  void discoverSweep(const QStringList &ownAddresses);

  struct WorkerState {
    std::mutex mutex;
    bool alive = true;
  };

  mutable bool resolved_ = false;
  mutable Command command_;
  mutable bool haveCommand_ = false;
  mutable bool versionLooked_ = false;
  mutable QString version_;
  std::shared_ptr<WorkerState> workers_ = std::make_shared<WorkerState>();

  QProcess *streamProc_ = nullptr;
  QProcess *pairProc_ = nullptr;
  QProcess *listProc_ = nullptr;
  QTimer *reconnectTimer_ = nullptr;
  QTimer *wakeTimer_ = nullptr;
  QTimer *killTimer_ = nullptr;
  QTimer *endingTimer_ = nullptr;
  QElapsedTimer wakeClock_;
  QNetworkAccessManager *network_ = nullptr;
  std::shared_ptr<std::atomic_bool> pairCancel_;
  int pairGeneration_ = 0;

  StreamOptions activeOptions_;
  StreamOptions lastOptions_;
  bool stopping_ = false;
  bool quitting_ = false;
  bool userStop_ = false;
  bool onScreen_ = false;
  bool pendingStop_ = false;
  bool switching_ = false;
  bool ownWindow_ = false;
  bool cleanupSeen_ = false;
  QString cleanupError_;
  StreamOptions switchOptions_;
  int reconnectAttempts_ = 0;
  QString lastStreamError_;
  QString qmlError_;
  QString currentAddressForWake_;
  QString outputBuffer_;
  QString sdlStep_;
  QString sdlFailure_;
  qint64 startedAt_ = 0;
  StatsInfo stats_;
  bool discoveryActive_ = false;
};
