#pragma once

#include <QSettings>
#include <QStringList>

// Solstice embeds Moonlight's core in its own executable, so it keeps its
// streaming settings and pairings under Solstice's own name instead of
// Moonlight's store. A normal Moonlight install on the same device is left
// completely alone. On the first run, existing Solstice pairings that used to
// live in Moonlight's store are copied over without touching that store.
class MoonlightSettings : public QSettings
{
public:
    MoonlightSettings()
        : QSettings(QStringLiteral("PossiblyPengu"), QStringLiteral("Solstice"))
    {
        QSettings legacy(QStringLiteral("Moonlight Game Streaming Project"), QStringLiteral("Moonlight"));
        const QStringList legacyKeys = legacy.allKeys();
        if (legacyKeys.isEmpty()) {
            return;
        }
        if (allKeys().isEmpty()) {
            for (const QString &key : legacyKeys) {
                setValue(key, legacy.value(key));
            }
            sync();
        }
    }
};
