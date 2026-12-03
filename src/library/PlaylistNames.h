#pragma once

#include <QSet>
#include <QString>
#include <QStringList>

namespace mampod {

// Playlist names are kept unique, ignoring case: a name that's taken gets the
// first free " (2)", " (3)" ... suffix, as Windows does for new folders.
inline QString uniquePlaylistName(const QString& name, const QStringList& taken) {
    QSet<QString> used;
    for (const QString& t : taken) used.insert(t.toCaseFolded());
    if (!used.contains(name.toCaseFolded())) return name;
    for (int n = 2;; ++n) {
        const QString candidate = QStringLiteral("%1 (%2)").arg(name).arg(n);
        if (!used.contains(candidate.toCaseFolded())) return candidate;
    }
}

}  // namespace mampod
