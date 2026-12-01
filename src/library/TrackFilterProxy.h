#pragma once

#include <QCollator>
#include <QSortFilterProxyModel>
#include <QStringList>

namespace mampod {

// Sorts by TrackTableModel::SortRole and filters on every word of the search
// text (each word must appear in title, artist, album, genre or composer).
class TrackFilterProxy : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit TrackFilterProxy(QObject* parent = nullptr);

    void setSearchText(const QString& text);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;
    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override;

private:
    QStringList m_terms;
    QCollator m_collator;
};

}  // namespace mampod
