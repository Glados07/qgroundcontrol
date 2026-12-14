#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QMap>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVariantMap>

class Vehicle;

class ProximityRadarFreshness final : public QObject
{
    Q_OBJECT
    // Indexed by distance Fact name. Missing = never received, false = expired.
    Q_PROPERTY(QVariantMap directions READ directions NOTIFY directionsChanged)

public:
    ProximityRadarFreshness(Vehicle *vehicle, QObject *parent);

    QVariantMap directions() const;

signals:
    void directionsChanged();

private:
    void _expire(bool all);

    QElapsedTimer _clock;
    QTimer _timer;
    QMap<QString, qint64> _deadlines;
};
