#include "config.h"

#include <algorithm>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>

namespace {
const QStringList kModes = {QStringLiteral("handheld"), QStringLiteral("docked"), QStringLiteral("custom")};
const QStringList kCodecs = {QStringLiteral("auto"), QStringLiteral("H.264"), QStringLiteral("HEVC"), QStringLiteral("AV1")};
const QStringList kSystemKeys = {QStringLiteral("never"), QStringLiteral("fullscreen"), QStringLiteral("always")};

Preset defaultPreset(const QString &mode) {
  if (mode == QLatin1String("handheld")) {
    return Preset{QStringLiteral("1280x800"), 60, 15000, QStringLiteral("HEVC"), false};
  }
  if (mode == QLatin1String("docked")) {
    return Preset{QStringLiteral("1920x1080"), 60, 30000, QStringLiteral("HEVC"), false};
  }
  return Preset{QStringLiteral("1920x1080"), 60, 20000, QStringLiteral("HEVC"), false};
}

QString cleanCodec(const QString &value, const QString &fallback) {
  const QString lower = value.trimmed().toLower();
  for (const QString &codec : kCodecs) {
    if (codec.toLower() == lower) {
      return codec;
    }
  }
  if (lower == QLatin1String("h264")) return QStringLiteral("H.264");
  if (lower == QLatin1String("avc")) return QStringLiteral("H.264");
  return fallback;
}

QHash<QString, QJsonValue> objectMap(const QJsonObject &object) {
  QHash<QString, QJsonValue> out;
  for (auto it = object.begin(); it != object.end(); ++it) {
    out.insert(it.key(), it.value());
  }
  return out;
}

QJsonObject mapToJson(const QHash<QString, QString> &map) {
  QJsonObject out;
  for (auto it = map.begin(); it != map.end(); ++it) out.insert(it.key(), it.value());
  return out;
}

QJsonObject mapToJson(const QHash<QString, int> &map) {
  QJsonObject out;
  for (auto it = map.begin(); it != map.end(); ++it) out.insert(it.key(), it.value());
  return out;
}

QJsonObject recentToJson(const QHash<QString, qint64> &map) {
  QJsonObject out;
  for (auto it = map.begin(); it != map.end(); ++it) out.insert(it.key(), static_cast<double>(it.value()));
  return out;
}
} // namespace

QJsonObject Preset::toJson() const {
  QJsonObject out;
  out.insert(QStringLiteral("resolution"), resolution);
  out.insert(QStringLiteral("fps"), fps);
  out.insert(QStringLiteral("bitrate"), bitrate);
  out.insert(QStringLiteral("videoCodec"), videoCodec);
  out.insert(QStringLiteral("hdr"), hdr);
  return out;
}

Preset Preset::fromJson(const QJsonValue &value, const Preset &fallback) {
  const QJsonObject source = value.toObject();
  Preset out = fallback;
  const QString resolution = source.value(QStringLiteral("resolution")).toString(fallback.resolution).trimmed().toLower();
  const QRegularExpression resolutionCheck(QStringLiteral("^(\\d+)x(\\d+)$"));
  const auto match = resolutionCheck.match(resolution);
  if (match.hasMatch() && match.captured(1).toInt() > 0 && match.captured(2).toInt() > 0) {
    out.resolution = resolution;
  }
  const int fps = source.value(QStringLiteral("fps")).toInt(fallback.fps);
  const int bitrate = source.value(QStringLiteral("bitrate")).toInt(fallback.bitrate);
  out.fps = fps > 0 ? fps : fallback.fps;
  out.bitrate = bitrate > 0 ? bitrate : fallback.bitrate;
  out.videoCodec = cleanCodec(source.value(QStringLiteral("videoCodec")).toString(fallback.videoCodec), fallback.videoCodec);
  out.hdr = source.contains(QStringLiteral("hdr")) && source.value(QStringLiteral("hdr")).isBool()
    ? source.value(QStringLiteral("hdr")).toBool() : fallback.hdr;
  return out;
}

QJsonObject InputChoice::toJson() const {
  QJsonObject out;
  out.insert(QStringLiteral("swapButtons"), swapButtons);
  out.insert(QStringLiteral("captureSystemKeys"), captureSystemKeys);
  out.insert(QStringLiteral("absoluteMouse"), absoluteMouse);
  return out;
}

InputChoice InputChoice::fromJson(const QJsonValue &value) {
  InputChoice out;
  const QJsonObject source = value.toObject();
  out.swapButtons = source.value(QStringLiteral("swapButtons")).toBool(false);
  const QString keys = source.value(QStringLiteral("captureSystemKeys")).toString(QStringLiteral("fullscreen"));
  out.captureSystemKeys = kSystemKeys.contains(keys) ? keys : QStringLiteral("fullscreen");
  out.absoluteMouse = source.value(QStringLiteral("absoluteMouse")).toBool(false);
  return out;
}

QJsonObject Host::toJson() const {
  QJsonObject out;
  out.insert(QStringLiteral("id"), id);
  out.insert(QStringLiteral("name"), name);
  out.insert(QStringLiteral("address"), address);
  out.insert(QStringLiteral("mac"), mac);
  out.insert(QStringLiteral("uid"), uid);
  out.insert(QStringLiteral("app"), app);
  out.insert(QStringLiteral("presetMode"), presetMode);
  out.insert(QStringLiteral("input"), input.toJson());
  return out;
}

Host Host::fromJson(const QJsonObject &object) {
  Host out;
  out.id = object.value(QStringLiteral("id")).toString();
  if (out.id.isEmpty()) out.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  out.address = object.value(QStringLiteral("address")).toString().trimmed();
  out.name = object.value(QStringLiteral("name")).toString().trimmed();
  if (out.name.isEmpty()) out.name = out.address;
  out.mac = object.value(QStringLiteral("mac")).toString().trimmed();
  out.uid = object.value(QStringLiteral("uid")).toString();
  out.app = object.value(QStringLiteral("app")).toString(QStringLiteral("Desktop"));
  const QString storedPreset = object.value(QStringLiteral("presetMode")).toString();
  out.presetMode = storedPreset == QLatin1String("auto") || kModes.contains(storedPreset) ? storedPreset : QString();
  out.input = InputChoice::fromJson(object.value(QStringLiteral("input")));
  return out;
}

Config::Config() {
  for (const QString &mode : {QStringLiteral("handheld"), QStringLiteral("docked"), QStringLiteral("custom")}) {
    presets.insert(mode, defaultPreset(mode));
  }
  load();
}

QString Config::filePath() const {
  QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
#ifdef Q_OS_WIN
  base = qEnvironmentVariable("APPDATA");
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/AppData/Roaming");
#else
  if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
#endif
  return QDir(base).filePath(QStringLiteral("Solstice/solstice.json"));
}

void Config::load() {
  QFile file(filePath());
  if (!file.open(QIODevice::ReadOnly)) return;
  QJsonParseError error;
  const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
  if (error.error == QJsonParseError::NoError && document.isObject()) {
    fromJson(document.object());
  }
  ensureHostId();
}

bool Config::save() const {
  const QString path = filePath();
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  file.write(QJsonDocument(toJson()).toJson(QJsonDocument::Indented));
  return true;
}

void Config::fromJson(const QJsonObject &object) {
  hosts.clear();
  for (const QJsonValue &value : object.value(QStringLiteral("hosts")).toArray()) {
    if (value.isObject()) hosts.push_back(Host::fromJson(value.toObject()));
  }
  hostId = object.value(QStringLiteral("hostId")).toString();
  const QString storedMode = object.value(QStringLiteral("presetMode")).toString(QStringLiteral("auto"));
  presetMode = storedMode == QLatin1String("auto") || kModes.contains(storedMode) ? storedMode : QStringLiteral("auto");
  // A PC saved before each PC kept its own choice takes the old global choice once.
  for (Host &host : hosts) {
    if (host.presetMode.isEmpty()) host.presetMode = presetMode;
  }
  const QJsonObject storedPresets = object.value(QStringLiteral("presets")).toObject();
  for (const QString &mode : kModes) {
    presets.insert(mode, Preset::fromJson(storedPresets.value(mode), defaultPreset(mode)));
  }
  games.clear();
  const QJsonObject storedGames = object.value(QStringLiteral("games")).toObject();
  for (auto it = storedGames.begin(); it != storedGames.end(); ++it) {
    if (!it.value().isArray()) continue;
    QStringList names;
    for (const QJsonValue &name : it.value().toArray()) {
      if (name.isString() && !name.toString().isEmpty()) names.push_back(name.toString());
    }
    games.insert(it.key(), names);
  }
  art.clear();
  const QJsonObject storedArt = object.value(QStringLiteral("art")).toObject();
  for (auto it = storedArt.begin(); it != storedArt.end(); ++it) {
    QHash<QString, QString> pictures;
    const QJsonObject entries = it.value().toObject();
    for (auto picture = entries.begin(); picture != entries.end(); ++picture) {
      if (picture.value().isString()) pictures.insert(picture.key(), picture.value().toString());
    }
    art.insert(it.key(), pictures);
  }
  covers.clear();
  const QJsonObject storedCovers = object.value(QStringLiteral("covers")).toObject();
  for (auto it = storedCovers.begin(); it != storedCovers.end(); ++it) {
    QHash<QString, QString> pictures;
    const QJsonObject entries = it.value().toObject();
    for (auto picture = entries.begin(); picture != entries.end(); ++picture) {
      if (picture.value().isString() && !picture.value().toString().isEmpty()) {
        pictures.insert(picture.key(), picture.value().toString());
      }
    }
    if (!pictures.isEmpty()) covers.insert(it.key(), pictures);
  }
  gameIds.clear();
  const QJsonObject storedIds = object.value(QStringLiteral("gameIds")).toObject();
  for (auto it = storedIds.begin(); it != storedIds.end(); ++it) {
    QHash<QString, int> ids;
    const QJsonObject entries = it.value().toObject();
    for (auto id = entries.begin(); id != entries.end(); ++id) {
      if (id.value().isDouble()) ids.insert(id.key(), id.value().toInt());
    }
    gameIds.insert(it.key(), ids);
  }
  recent.clear();
  const QJsonObject storedRecent = object.value(QStringLiteral("recent")).toObject();
  for (auto it = storedRecent.begin(); it != storedRecent.end(); ++it) {
    QHash<QString, qint64> entries;
    const QJsonObject values = it.value().toObject();
    for (auto entry = values.begin(); entry != values.end(); ++entry) {
      if (entry.value().isDouble()) entries.insert(entry.key(), static_cast<qint64>(entry.value().toDouble()));
    }
    if (!entries.isEmpty()) recent.insert(it.key(), entries);
  }
  gamePresets.clear();
  const QJsonObject storedGamePresets = object.value(QStringLiteral("gamePresets")).toObject();
  for (auto it = storedGamePresets.begin(); it != storedGamePresets.end(); ++it) {
    QHash<QString, QString> entries;
    const QJsonObject values = it.value().toObject();
    for (auto entry = values.begin(); entry != values.end(); ++entry) {
      if (kModes.contains(entry.value().toString())) entries.insert(entry.key(), entry.value().toString());
    }
    if (!entries.isEmpty()) gamePresets.insert(it.key(), entries);
  }
  pins.clear();
  const QJsonObject storedPins = object.value(QStringLiteral("pins")).toObject();
  for (auto it = storedPins.begin(); it != storedPins.end(); ++it) {
    QStringList names;
    for (const QJsonValue &value : it.value().toArray()) {
      if (value.isString() && !value.toString().isEmpty() && !names.contains(value.toString())) {
        names.push_back(value.toString());
      }
    }
    if (!names.isEmpty()) pins.insert(it.key(), names);
  }
  gameInputs.clear();
  const QJsonObject storedInputs = object.value(QStringLiteral("gameInputs")).toObject();
  for (auto it = storedInputs.begin(); it != storedInputs.end(); ++it) {
    QHash<QString, InputChoice> entries;
    const QJsonObject values = it.value().toObject();
    for (auto entry = values.begin(); entry != values.end(); ++entry) {
      if (entry.value().isObject()) entries.insert(entry.key(), InputChoice::fromJson(entry.value()));
    }
    if (!entries.isEmpty()) gameInputs.insert(it.key(), entries);
  }
  gameCommands.clear();
  const QJsonObject storedCommands = object.value(QStringLiteral("gameCommands")).toObject();
  for (auto it = storedCommands.begin(); it != storedCommands.end(); ++it) {
    QHash<QString, QString> entries;
    const QJsonObject values = it.value().toObject();
    for (auto entry = values.begin(); entry != values.end(); ++entry) {
      const QString command = entry.value().toString().trimmed();
      if (!command.isEmpty()) entries.insert(entry.key(), command);
    }
    if (!entries.isEmpty()) gameCommands.insert(it.key(), entries);
  }
  statsOnStart = object.value(QStringLiteral("statsOnStart")).toBool(false);
  confirmQuit = !object.contains(QStringLiteral("confirmQuit")) || object.value(QStringLiteral("confirmQuit")).toBool(true);
  yuv444 = object.value(QStringLiteral("yuv444")).toBool(false);
  framePacing = object.value(QStringLiteral("framePacing")).toBool(false);
  const QString storedAudio = object.value(QStringLiteral("audioConfig")).toString(QStringLiteral("stereo"));
  audioConfig = QStringList{QStringLiteral("stereo"), QStringLiteral("5.1-surround"), QStringLiteral("7.1-surround")}.contains(storedAudio)
    ? storedAudio : QStringLiteral("stereo");
  const QString storedDecoder = object.value(QStringLiteral("videoDecoder")).toString(QStringLiteral("auto"));
  videoDecoder = QStringList{QStringLiteral("auto"), QStringLiteral("hardware"), QStringLiteral("software")}.contains(storedDecoder)
    ? storedDecoder : QStringLiteral("auto");
  const QString storedRenderer = object.value(QStringLiteral("videoRenderer")).toString(QStringLiteral("auto"));
  videoRenderer = QStringList{QStringLiteral("auto"), QStringLiteral("vulkan"), QStringLiteral("opengl")}.contains(storedRenderer)
    ? storedRenderer : QStringLiteral("auto");
  reverseScroll = object.value(QStringLiteral("reverseScroll")).toBool(false);
  keepAwake = object.contains(QStringLiteral("keepAwake")) ? object.value(QStringLiteral("keepAwake")).toBool(true) : true;
  multiController = object.contains(QStringLiteral("multiController")) ? object.value(QStringLiteral("multiController")).toBool(true) : true;
  muteOnFocusLoss = object.value(QStringLiteral("muteOnFocusLoss")).toBool(false);
  backgroundGamepad = object.value(QStringLiteral("backgroundGamepad")).toBool(false);
  touchscreenTrackpad = object.value(QStringLiteral("touchscreenTrackpad")).toBool(false);
  packetSize = qBound(0, object.value(QStringLiteral("packetSize")).toInt(0), 65535);
  const QString storedRole = object.value(QStringLiteral("role")).toString();
  role = (storedRole == QLatin1String("host") || storedRole == QLatin1String("client")) ? storedRole : QString();
  const QString storedLook = object.value(QStringLiteral("look")).toString(QStringLiteral("cloud"));
  look = storedLook == QLatin1String("dusk") ? QStringLiteral("dusk") : QStringLiteral("cloud");
}

QJsonObject Config::toJson() const {
  QJsonObject out;
  QJsonArray hostArray;
  for (const Host &host : hosts) hostArray.append(host.toJson());
  out.insert(QStringLiteral("hosts"), hostArray);
  if (hostId.isEmpty()) out.insert(QStringLiteral("hostId"), QJsonValue::Null);
  else out.insert(QStringLiteral("hostId"), hostId);
  out.insert(QStringLiteral("presetMode"), presetMode);
  QJsonObject presetObject;
  for (const QString &mode : kModes) presetObject.insert(mode, presets.value(mode, defaultPreset(mode)).toJson());
  out.insert(QStringLiteral("presets"), presetObject);

  auto stringsMap = [](const QHash<QString, QStringList> &map) {
    QJsonObject out;
    for (auto it = map.begin(); it != map.end(); ++it) out.insert(it.key(), QJsonArray::fromStringList(it.value()));
    return out;
  };
  out.insert(QStringLiteral("games"), stringsMap(games));

  QJsonObject artObject;
  for (auto it = art.begin(); it != art.end(); ++it) artObject.insert(it.key(), mapToJson(it.value()));
  out.insert(QStringLiteral("art"), artObject);

  QJsonObject coversObject;
  for (auto it = covers.begin(); it != covers.end(); ++it) coversObject.insert(it.key(), mapToJson(it.value()));
  out.insert(QStringLiteral("covers"), coversObject);

  QJsonObject idsObject;
  for (auto it = gameIds.begin(); it != gameIds.end(); ++it) idsObject.insert(it.key(), mapToJson(it.value()));
  out.insert(QStringLiteral("gameIds"), idsObject);

  QJsonObject recentObject;
  for (auto it = recent.begin(); it != recent.end(); ++it) recentObject.insert(it.key(), recentToJson(it.value()));
  out.insert(QStringLiteral("recent"), recentObject);

  QJsonObject gamePresetObject;
  for (auto it = gamePresets.begin(); it != gamePresets.end(); ++it) gamePresetObject.insert(it.key(), mapToJson(it.value()));
  out.insert(QStringLiteral("gamePresets"), gamePresetObject);

  out.insert(QStringLiteral("pins"), stringsMap(pins));

  QJsonObject inputsObject;
  for (auto it = gameInputs.begin(); it != gameInputs.end(); ++it) {
    QJsonObject group;
    for (auto entry = it.value().begin(); entry != it.value().end(); ++entry) group.insert(entry.key(), entry.value().toJson());
    inputsObject.insert(it.key(), group);
  }
  out.insert(QStringLiteral("gameInputs"), inputsObject);

  QJsonObject commandsObject;
  for (auto it = gameCommands.begin(); it != gameCommands.end(); ++it) commandsObject.insert(it.key(), mapToJson(it.value()));
  out.insert(QStringLiteral("gameCommands"), commandsObject);

  out.insert(QStringLiteral("statsOnStart"), statsOnStart);
  out.insert(QStringLiteral("confirmQuit"), confirmQuit);
  out.insert(QStringLiteral("yuv444"), yuv444);
  out.insert(QStringLiteral("framePacing"), framePacing);
  out.insert(QStringLiteral("audioConfig"), audioConfig);
  out.insert(QStringLiteral("videoDecoder"), videoDecoder);
  out.insert(QStringLiteral("videoRenderer"), videoRenderer);
  out.insert(QStringLiteral("reverseScroll"), reverseScroll);
  out.insert(QStringLiteral("keepAwake"), keepAwake);
  out.insert(QStringLiteral("multiController"), multiController);
  out.insert(QStringLiteral("muteOnFocusLoss"), muteOnFocusLoss);
  out.insert(QStringLiteral("backgroundGamepad"), backgroundGamepad);
  out.insert(QStringLiteral("touchscreenTrackpad"), touchscreenTrackpad);
  out.insert(QStringLiteral("packetSize"), packetSize);
  if (role.isEmpty()) out.insert(QStringLiteral("role"), QJsonValue::Null);
  else out.insert(QStringLiteral("role"), role);
  out.insert(QStringLiteral("look"), look == QLatin1String("dusk") ? QStringLiteral("dusk") : QStringLiteral("cloud"));
  return out;
}

void Config::ensureHostId() {
  if (!hostId.isEmpty() && hostById(hostId)) return;
  hostId = hosts.isEmpty() ? QString() : hosts.first().id;
}

Host *Config::selectedHost() {
  ensureHostId();
  return hostId.isEmpty() ? nullptr : hostById(hostId);
}

const Host *Config::selectedHost() const {
  if (hostId.isEmpty()) return nullptr;
  for (const Host &host : hosts) if (host.id == hostId) return &host;
  return nullptr;
}

Host *Config::hostById(const QString &id) {
  for (Host &host : hosts) if (host.id == id) return &host;
  return nullptr;
}

const Host *Config::hostById(const QString &id) const {
  for (const Host &host : hosts) if (host.id == id) return &host;
  return nullptr;
}

Preset Config::preset(const QString &mode) const {
  return presets.value(mode, defaultPreset(mode));
}

InputChoice Config::hostInput(const QString &id) const {
  const Host *host = hostById(id);
  return host ? host->input : InputChoice{};
}

InputChoice Config::streamingInput(const QString &id, const QString &app) const {
  const auto group = gameInputs.value(id);
  if (group.contains(app)) return group.value(app);
  return hostInput(id);
}

QString Config::streamingPresetMode(const QString &id, const QString &app, bool docked) const {
  const auto group = gamePresets.value(id);
  QString mode;
  if (group.contains(app)) {
    mode = group.value(app);
  } else {
    const Host *host = hostById(id);
    const QString chosen = host && !host->presetMode.isEmpty() ? host->presetMode : presetMode;
    mode = (chosen == QLatin1String("handheld") || chosen == QLatin1String("docked") || chosen == QLatin1String("custom"))
      ? chosen : QStringLiteral("auto");
  }
  if (group.contains(app)) return mode;
  if (mode == QLatin1String("handheld") && docked) return QStringLiteral("docked");
  if (mode == QLatin1String("docked") && !docked) return QStringLiteral("handheld");
  return mode;
}

QString Config::launchName(const QString &id, const QString &app) const {
  return gameCommands.value(id).value(app, app).trimmed().isEmpty() ? app : gameCommands.value(id).value(app).trimmed();
}

bool Config::isPinned(const QString &id, const QString &app) const {
  return pins.value(id).contains(app);
}

void Config::setPinned(const QString &id, const QString &app, bool pinned) {
  QStringList list = pins.value(id);
  const bool has = list.contains(app);
  if (pinned && !has) list.push_back(app);
  if (!pinned && has) list.removeAll(app);
  if (list.isEmpty()) pins.remove(id);
  else pins.insert(id, list);
  save();
}

void Config::recordStreamed(const QString &id, const QString &app) {
  Host *host = hostById(id);
  if (!host || app.isEmpty()) return;
  host->app = app;
  recent[id][app] = QDateTime::currentMSecsSinceEpoch();
  save();
}

void Config::removeHost(const QString &id) {
  hosts.erase(std::remove_if(hosts.begin(), hosts.end(), [&](const Host &host) { return host.id == id; }), hosts.end());
  games.remove(id);
  art.remove(id);
  covers.remove(id);
  gameIds.remove(id);
  recent.remove(id);
  gamePresets.remove(id);
  pins.remove(id);
  gameInputs.remove(id);
  gameCommands.remove(id);
  if (hostId == id) hostId = hosts.isEmpty() ? QString() : hosts.first().id;
  save();
}

QString Config::newId() const {
  return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool Config::upsertHost(const QString &id, const QString &name, const QString &address,
                        const QString &mac, const QString &uid, QString *error) {
  const QString cleanAddress = address.trimmed();
  if (cleanAddress.isEmpty()) {
    if (error) *error = QStringLiteral("Enter your PC’s address first.");
    return false;
  }
  const QString cleanMacInput = mac.trimmed();
  QString cleanMac;
  if (!cleanMacInput.isEmpty()) {
    const QString hex = QString(cleanMacInput).remove(QRegularExpression(QStringLiteral("[^0-9A-Fa-f]"))).toUpper();
    if (hex.size() != 12 || hex == QLatin1String("000000000000")) {
      if (error) *error = QStringLiteral("That does not look like a MAC address. It should be six pairs, like 3C:7C:3F:1A:2B:9D.");
      return false;
    }
    QStringList pairs;
    for (int i = 0; i < 12; i += 2) pairs.push_back(hex.mid(i, 2));
    cleanMac = pairs.join(QLatin1Char(':'));
  }
  Host *existing = id.isEmpty() ? nullptr : hostById(id);
  if (existing) {
    existing->name = name.trimmed().isEmpty() ? cleanAddress : name.trimmed();
    existing->address = cleanAddress;
    existing->mac = cleanMac;
    if (!uid.isEmpty()) existing->uid = uid;
    hostId = existing->id;
  } else {
    Host host;
    host.id = newId();
    host.name = name.trimmed().isEmpty() ? cleanAddress : name.trimmed();
    host.address = cleanAddress;
    host.mac = cleanMac;
    host.uid = uid;
    host.app = QStringLiteral("Desktop");
    host.presetMode = QStringLiteral("auto");
    hosts.push_back(host);
    hostId = host.id;
  }
  ensureHostId();
  save();
  return true;
}

QJsonObject Config::backupData() const {
  QJsonObject out = toJson();
  out.insert(QStringLiteral("format"), QStringLiteral("solstice-backup"));
  out.insert(QStringLiteral("version"), 1);
  out.insert(QStringLiteral("exportedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
  return out;
}

bool Config::restoreBackup(const QByteArray &raw, QString *error) const {
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(raw, &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
    if (error) *error = QStringLiteral("That file is not a Solstice backup (it is not readable JSON).");
    return false;
  }
  const QJsonObject backup = document.object();
  if (backup.value(QStringLiteral("format")).toString() != QLatin1String("solstice-backup")
      || !backup.value(QStringLiteral("hosts")).isArray()) {
    if (error) *error = QStringLiteral("That file is not a Solstice backup. Choose a file saved with Save backup.");
    return false;
  }
  // apply through the same normalisation as a normal start, without dropping
  // the locally remembered games, pictures and Deck-chosen covers
  Config *self = const_cast<Config *>(this);
  const QHash<QString, QStringList> oldGames = games;
  const QHash<QString, QHash<QString, QString>> oldArt = art;
  const QHash<QString, QHash<QString, QString>> oldCovers = covers;
  const QHash<QString, QHash<QString, int>> oldIds = gameIds;
  self->fromJson(backup);
  self->games = oldGames;
  self->art = oldArt;
  self->covers = oldCovers;
  self->gameIds = oldIds;
  self->ensureHostId();
  return self->save();
}

bool Config::writeBackup(const QString &path) const {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  file.write(QJsonDocument(backupData()).toJson(QJsonDocument::Indented));
  return true;
}

bool Config::readBackup(const QString &path, QString *error) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    if (error) *error = QStringLiteral("The backup file could not be read.");
    return false;
  }
  return restoreBackup(file.readAll(), error);
}
