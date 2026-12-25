#pragma once

#include <QObject>
#include <QSize>
#include <QVariantList>
#include <QVariantMap>

// For the split screen setup page (SplitSetupView.qml): the last split it started, and the
// stream heights each side can have
class SplitSetup : public QObject
{
    Q_OBJECT

public:
    explicit SplitSetup(QObject* parent = nullptr);

    // The values the page started the last split with, or an empty map
    Q_INVOKABLE QVariantMap loadLastSplit() const;
    Q_INVOKABLE void saveLastSplit(const QVariantMap& split) const;

    // The size of each side's half (at an even split) of the display with this top left
    // corner, in pixels, as the split screen lays it out
    Q_INVOKABLE QSize getHalfSize(int x, int y, bool horizontal) const;

    // The heights a side can stream at, from lowest to highest: the ones in the resolution
    // list in the settings (the usual ones, the displays' and any custom ones) and the half's own
    Q_INVOKABLE QVariantList getHeights(int x, int y, bool horizontal) const;

    // This executable, which takes the split command, as a native path
    Q_INVOKABLE QString getProgramPath() const;
};
