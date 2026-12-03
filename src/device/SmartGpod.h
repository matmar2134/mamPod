#pragma once

#include "library/SmartRules.h"

#include <QByteArrayView>

struct _Itdb_Playlist;

namespace mampod {

std::optional<SmartRules> readSmartPlaylist(const _Itdb_Playlist& playlist);
bool writeSmartPlaylist(_Itdb_Playlist& playlist, const SmartRules& rules);

// When a rule is unsupported, unsupportedRule receives its one-based index.
std::optional<SmartRules> parseITunesSmartRules(QByteArrayView info, QByteArrayView criteria, int& unsupportedRule);

}  // namespace mampod
