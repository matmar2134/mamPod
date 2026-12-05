#pragma once

#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPixmap>
#include <QString>

#include <functional>
#include <memory>

namespace mampod {

struct CoverRequest {
    bool library = true;
    quint64 trackId = 0;
    QString path;
    qint64 modifiedMs = 0;
};

class CoverCache : public QObject {
    Q_OBJECT
public:
    explicit CoverCache(QObject* parent = nullptr);
    ~CoverCache() override;

    // Requests an aspect-preserving thumbnail in logical pixels. Returns null while
    // loading or when no artwork is available; coverReady signals completion.
    QPixmap cover(const CoverRequest& request, int size);
    bool isMissing(const CoverRequest& request) const;
    QColor tint(const CoverRequest& request, bool* lightText = nullptr) const;
    void invalidate(bool library, const QList<quint64>& trackIds);
    void clearDevice();

    // Each dispatched batch must reply, including across device changes. A null
    // image in the reply marks that track as missing artwork.
    void setDeviceLoader(std::function<void(const QList<quint64>& trackIds, int pixelSize)> loader);
    void deviceCoversLoaded(const QHash<quint64, QImage>& covers, int pixelSize);

Q_SIGNALS:
    void coverReady(bool library, quint64 trackId);

private:
    struct State;
    std::unique_ptr<State> m_state;
};

}  // namespace mampod
