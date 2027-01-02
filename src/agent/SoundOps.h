#pragma once

#include "agent/Output.h"
#include "agent/Wpl.h"

#include <memory>

namespace wp::agent {

// Sound and storyboard shots for connected clients.
//   snd+ NAME.wav [at=F] [gain=100] [track=NAME]   a file of the MCP folder
//   snd N [at=F] [len=F] [from=F] [gain=80] [fade=4,12] [split=F] [del]
//   trk N|NAME [gain=80] [mute|unmute] [solo|unsolo] [name=NEW] [del]
//   mouths TRACK on=LAYER to=A,B,C,D,E,F
//   shot split F | join [N] | len [N] F | does|says|note [N] TEXT
bool isSoundOperation(const QString &verb); // snd, trk, shot: also inside scripts
Reply soundOperation(const AppContext &ctx, const QString &line);
// These read a file or listen to all of a track: alone, and on another thread.
bool isSoundJob(const QString &verb); // snd+, mouths
std::unique_ptr<Job> soundJob(const AppContext &ctx, const QString &line, const QString &file, QString *error);

Reply listSound(Document &doc); // `wp_get sound`
Reply listShots(Document &doc, int offset); // `wp_get shots`

} // namespace wp::agent
