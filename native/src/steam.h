#pragma once

#include <QString>

bool addGameToSteam(const QString &hostId, const QString &appName, QString *message = nullptr);
bool removeHostSteamShortcuts(const QString &hostId);
