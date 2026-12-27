#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <functional>

class QNetworkAccessManager;

struct HostDevice {
  QString uuid;
  QString name;
  QString address;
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

struct HostOptions {
  bool matchScreen = false;
  QString gamepad = QStringLiteral("auto");
  QStringList gamepads;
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
  bool needsRestart();
  QString controllerDriver() const;
  QString localAddress() const;
  QString webUiUrl() const;
  QString webUiAddress() const;
  QString closeCommand(const QString &folder);
  const QStringList &errors() const { return errors_; }

  void install();
  void start();
  void stop();
  void restart();
  void openFirewall();
  bool firewallOpen();
  bool startAtLogin() const;
  void setStartAtLogin(bool enabled);
  HostOptions options();
  bool setOptions(bool matchScreen, const QString &gamepad, QString *message = nullptr);
  bool engineCanChangeGames(bool streamingNow);

  QList<HostDevice> pairedClients();
  QList<HostPending> pendingPairings(QString *message = nullptr);
  bool approvePairing(const QString &id, const QString &pin, const QString &name, bool trust, QString *message = nullptr);
  bool cancelPairing(const QString &id, QString *message = nullptr);
  bool unpairClient(const QString &uuid, QString *message = nullptr);
  QList<HostDevice> trustedDevices() const;
  void trustDevice(const QString &name, const QString &address);
  void untrustDevice(const QString &address);
  QList<HostApp> offers();
  bool removeGame(const QString &id, QString *message = nullptr);
  bool addProgram(const QString &file, QString *message = nullptr);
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
  void pollStart(qint64 startedAt);
  void launchServiceStop(bool thenStart);
  void pollStop(qint64 startedAt, bool thenStart);
  void runSc(const QStringList &args, std::function<void(int)> done);
  QString installScript(const QString &source, const QString &before, const QString &username, const QString &password) const;
  QString firewallScript() const;
  void parseGames(const QByteArray &raw);
  bool addGame(const HostGame &game, QString *message);
  QString appsPath() const;
  bool offered(const HostGame &game) const;

  QNetworkAccessManager *network_;
  bool busy_ = false;
  mutable QString cachedState_;
  mutable qint64 cachedStateAt_ = 0;
  QStringList errors_;
  QProcess *scanProc_ = nullptr;
  QString scanScriptPath_;
  bool scanBusy_ = false;
  QList<HostGame> scannedGames_;
  QStringList scanErrors_;
};
