#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <functional>

class QNetworkAccessManager;
class QTimer;

struct HostDevice {
  QString uuid;
  QString name;
  QString address;
  // A disabled device is still listed, but the engine turns it away.
  bool enabled = true;
};

struct HostPending {
  QString id;
  QString name;
  QString address;
  QString pin;
};

struct HostApp {
  QString name;
  QString id;
  int index = -1;
  QString art;
};

struct HostStream {
  QString clientName;
  QString address;
  int width = 0;
  int height = 0;
  int fps = 0;
  int bitrate = 0;
  QString codec;
  bool hdr = false;
  QString encoder;
  QString state;
};

struct HostOptions {
  bool matchScreen = false;
  QString gamepad = QStringLiteral("auto");
  QStringList gamepads;
  QString gamepadDriver = QStringLiteral("all");
};

struct HostGame {
  QString id;
  QString name;
  QString source;
  QString cmd;
  QString detached;
  QString dir;
  QString folder;
  QString cover;
  bool maybe = false;
  bool added = false;
};

class HostManager : public QObject {
  Q_OBJECT
public:
  explicit HostManager(QObject *parent = nullptr);
  ~HostManager() override;

  bool supported() const;
  QString engineDir() const;
  QString baseDir() const;
  QString settingsPath() const;
  QString bundledRoot() const;
  QString bundledVersion() const;
  QString installedVersion() const;
  bool installed() const;
  bool updateAvailable() const;
  bool upgradeAvailable() const;
  QString serviceState() const;
  bool running();
  bool operationBusy() const { return busy_; }
  bool streaming();
  bool activeStreams(QList<HostStream> *streams);
  bool keepAwake() const { return keepAwake_; }
  void setKeepAwake(bool enabled);
  bool needsRestart();
  QString controllerDriver() const;
  QString localAddress() const;
  QString webUiUrl();
  QString webUiAddress();
  QString closeCommand(const QString &folder);
  const QStringList &errors() const { return errors_; }

  void install();
  void start();
  void stop();
  void restart();
  void openFirewall();
  bool firewallOpen();
  void stopForQuit();
  // This PC's address as a Deck adds it, with the port if it was changed.
  QString displayAddress();
  bool startAtLogin() const;
  void setStartAtLogin(bool enabled);
  HostOptions options();
  bool setOptions(bool matchScreen, const QString &gamepad, const QString &gamepadDriver, QString *message = nullptr);
  bool engineCanChangeGames(bool streamingNow);

  QList<HostDevice> pairedClients();
  QList<HostPending> pendingPairings(QString *message = nullptr);
  bool approvePairing(const QString &id, const QString &pin, const QString &name, bool trust, QString *message = nullptr);
  bool cancelPairing(const QString &id, QString *message = nullptr);
  bool unpairClient(const QString &uuid, QString *message = nullptr);
  QList<HostDevice> trustedDevices() const;
  bool isTrusted(const QString &address) const;
  void trustDevice(const QString &name, const QString &address);
  void untrustDevice(const QString &address);
  int autoApproveTrusted();
  int dropDoubles();
  QString webUiUser() const;
  QString webUiPassword() const;
  QStringList otherSunshine();
  QStringList gameFolders() const;
  bool setGameFolder(const QString &folder, bool wanted);
  QList<HostApp> offers();
  bool removeGame(const QString &id, QString *message = nullptr);
  bool addProgram(const QString &file, QString *message = nullptr);
  struct CoverChoice {
    QString key;
    QString name;
    QString year;
    QString thumb;
  };
  QList<CoverChoice> searchCovers(int index, const QString &query, QString *message = nullptr);
  bool useCover(int index, const QString &key, QString *message = nullptr);
  bool setCoverFile(int index, const QString &file, QString *message = nullptr);
  bool clearCover(int index, QString *message = nullptr);
  int findMissingCovers(QString *message = nullptr);
  void scanGames();
  bool scanBusy() const { return scanBusy_; }
  const QList<HostGame> &scannedGames() const { return scannedGames_; }
  const QStringList &scanErrors() const { return scanErrors_; }
  bool offerGame(const HostGame &game, QString *message = nullptr);

signals:
  void changed();
  void operationFinished(bool ok, const QString &message);
  void installFinished(bool ok, const QString &message);
  void gamesScanned();

private:
  struct Answer {
    bool ok = false;
    bool unauthorized = false;
    int status = 0;
    QJsonDocument data;
    QString message;
  };
  struct Credentials {
    QString username;
    QString password;
    bool valid() const { return !username.isEmpty() && !password.isEmpty(); }
  };

  QJsonObject settings() const;
  void saveSettings(const QJsonObject &object) const;
  Credentials credentials() const;
  Credentials ensureCredentials();
  Answer ask(const QString &path, const QString &method, const QJsonObject &body = {}, int timeoutMs = 5000);
  bool changeConfig(const QJsonObject &values, QString *message);
  QString configValue(const QString &key) const;
  QString setupHash() const;
  void removeOldEngine();
  void runElevated(const QString &script, std::function<void(int)> done);
  void finishOperation(bool ok, const QString &message);
  void launchServiceStart();
  QStringList engineFolders() const;
  void stopStrayEngines(std::function<void()> done);
  void pollStart(qint64 startedAt);
  void launchServiceStop(bool thenStart);
  void pollStop(qint64 startedAt, bool thenStart);
  void runSc(const QStringList &args, std::function<void(int)> done);
  void refreshKeepAwake();
  void setSystemAwake(bool awake);
  QString installScript(const QString &source, const QString &before, const QString &username, const QString &password) const;
  QString firewallScript() const;
  int configuredPort() const;
  int activePort();
  void parseGames(const QByteArray &raw);
  bool addGame(const HostGame &game, QString *message);
  bool setCoverEntry(int index, const QString &file, QString *message);
  QJsonObject appEntryAt(int index) const;
  QString coversDir() const;
  QString saveCoverData(const QString &id, const QByteArray &data, QString *error = nullptr);
  QString findCoverFor(const QString &id, const QString &name, const QString &preferred = QString());
  QString appsPath() const;
  bool offered(const HostGame &game) const;

  QNetworkAccessManager *network_;
  QHash<QString, QString> coverUrls_;
  bool busy_ = false;
  bool asking_ = false;
  bool sawUnauthorized_ = false;
  mutable QStringList otherCache_;
  mutable qint64 otherCheckedAt_ = 0;
  mutable QString cachedState_;
  mutable qint64 cachedStateAt_ = 0;
  mutable QString driverCache_;
  mutable qint64 driverCheckedAt_ = 0;
  mutable bool firewallCache_ = false;
  mutable qint64 firewallCheckedAt_ = 0;
  QTimer *awakeTimer_ = nullptr;
  bool keepAwake_ = false;
  bool systemAwake_ = false;
  QStringList errors_;
  QProcess *scanProc_ = nullptr;
  QString scanScriptPath_;
  bool scanBusy_ = false;
  QList<HostGame> scannedGames_;
  QStringList scanErrors_;
};
