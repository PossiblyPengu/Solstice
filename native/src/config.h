#pragma once

#include <QJsonObject>
#include <QMap>
#include <QHash>
#include <QStringList>
#include <QVector>

struct Preset {
  QString resolution = QStringLiteral("1280x800");
  int fps = 60;
  int bitrate = 15000;
  QString videoCodec = QStringLiteral("HEVC");
  bool hdr = false;
  QJsonObject toJson() const;
  static Preset fromJson(const QJsonValue &value, const Preset &fallback);
};

struct InputChoice {
  bool swapButtons = false;
  QString captureSystemKeys = QStringLiteral("fullscreen");
  bool absoluteMouse = false;
  QJsonObject toJson() const;
  static InputChoice fromJson(const QJsonValue &value);
};

struct Host {
  QString id;
  QString name;
  QString address;
  QString mac;
  QString uid;
  QString app = QStringLiteral("Desktop");
  QString presetMode = QStringLiteral("auto");
  InputChoice input;
  QJsonObject toJson() const;
  static Host fromJson(const QJsonObject &object);
};

class Config {
public:
  Config();

  QString filePath() const;
  void load();
  bool save() const;

  QVector<Host> hosts;
  QString hostId;
  QString presetMode = QStringLiteral("auto");
  QMap<QString, Preset> presets;
  QHash<QString, QStringList> games;
  QHash<QString, QHash<QString, QString>> art;
  QHash<QString, QHash<QString, QString>> covers;
  QHash<QString, QHash<QString, int>> gameIds;
  QHash<QString, QHash<QString, qint64>> recent;
  QHash<QString, QHash<QString, QString>> gamePresets;
  QHash<QString, QStringList> pins;
  QHash<QString, QHash<QString, InputChoice>> gameInputs;
  QHash<QString, QHash<QString, QString>> gameCommands;
  bool statsOnStart = false;
  bool confirmQuit = true;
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
  QString role;
  QString look = QStringLiteral("cloud");

  Host *selectedHost();
  const Host *selectedHost() const;
  Host *hostById(const QString &id);
  const Host *hostById(const QString &id) const;
  Preset preset(const QString &mode) const;
  InputChoice hostInput(const QString &id) const;
  InputChoice streamingInput(const QString &id, const QString &app) const;
  QString streamingPresetMode(const QString &id, const QString &app, bool docked) const;
  QString launchName(const QString &id, const QString &app) const;
  bool isPinned(const QString &id, const QString &app) const;
  void setPinned(const QString &id, const QString &app, bool pinned);
  void recordStreamed(const QString &id, const QString &app);
  void removeHost(const QString &id);
  bool upsertHost(const QString &id, const QString &name, const QString &address,
                  const QString &mac, const QString &uid, QString *error = nullptr);
  void ensureHostId();
  QString newId() const;

  QJsonObject backupData() const;
  bool restoreBackup(const QByteArray &raw, QString *error) const;
  bool writeBackup(const QString &path) const;
  bool readBackup(const QString &path, QString *error);

private:
  QJsonObject toJson() const;
  void fromJson(const QJsonObject &object);
};
