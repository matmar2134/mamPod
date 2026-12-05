#include "library/TrackFilterProxy.h"

#include "library/TrackTableModel.h"

namespace mampod {

TrackFilterProxy::TrackFilterProxy(QObject* parent) : QSortFilterProxyModel(parent) {
    setSortRole(TrackTableModel::SortRole);
    // Qt compares plainly in the "C" locale (common on Linux with LANG=C),
    // ignoring numeric mode. Use English rules there instead.
    if (m_collator.locale().language() == QLocale::C) m_collator.setLocale(QLocale(QLocale::English));
    // Natural, case-insensitive ordering: "Album 2" sorts before "Album 10".
    m_collator.setNumericMode(true);
    m_collator.setCaseSensitivity(Qt::CaseInsensitive);
}

bool TrackFilterProxy::lessThan(const QModelIndex& left, const QModelIndex& right) const {
    const QVariant l = left.data(TrackTableModel::SortRole);
    const QVariant r = right.data(TrackTableModel::SortRole);
    if (l.typeId() != QMetaType::QString || r.typeId() != QMetaType::QString) {
        return QVariant::compare(l, r) == QPartialOrdering::Less;
    }

    // String keys may be composite ("artist \x1f album \x1f track"): compare
    // field by field so the collator never sees the separator.
    const QStringList lf = l.toString().split(u'\x1f');
    const QStringList rf = r.toString().split(u'\x1f');
    for (qsizetype i = 0; i < std::min(lf.size(), rf.size()); ++i) {
        const int c = m_collator.compare(lf[i], rf[i]);
        if (c != 0) return c < 0;
    }
    return lf.size() < rf.size();
}

void TrackFilterProxy::setSearchText(const QString& text) {
    beginFilterChange();
    m_terms = text.simplified().split(u' ', Qt::SkipEmptyParts);
    endFilterChange();
}

bool TrackFilterProxy::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
    if (m_terms.isEmpty()) return true;
    const QString haystack =
        sourceModel()->index(sourceRow, 0, sourceParent).data(TrackTableModel::SearchRole).toString();
    for (const QString& term : m_terms) {
        if (!haystack.contains(term, Qt::CaseInsensitive)) return false;
    }
    return true;
}

}  // namespace mampod
