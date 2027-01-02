#pragma once

#include <QStringList>

// Moonlight's streaming core is compiled into Solstice itself. Solstice runs
// its own executable with --solstice-moonlight-engine and the same arguments
// it used to pass to the Moonlight build, so streams, pairing, game listing
// and quitting all run from Solstice's code rather than a separate app.
bool isMoonlightEngineArgs(const QStringList &arguments);
int runMoonlightEngine(const QStringList &arguments);
