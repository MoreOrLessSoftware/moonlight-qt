#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <vector>

// The audio devices a side of a split screen can play on, and the speakers of them, by the
// names the command line and the saved split have for them
namespace AudioOutput
{
    // "all" (the default, a stream's audio as usual) and the others
    QStringList names();
    bool isAll(const QString& name);

    // The names of the audio devices there are now, as SDL has them
    QStringList devices();

    // How many channels the device with this name has (or the default one, for an empty name),
    // or 0 if it isn't there
    int deviceChannels(const QString& device);

    // SDL's own spelling of a device's name, or an empty string if it isn't there. Only while
    // SDL's audio is initialized.
    QByteArray findDevice(const QString& device);

    // The channels a name stands for on a device with this many. Empty for "all", and where the
    // device has no such speakers.
    std::vector<int> channelsFor(const QString& name, int deviceChannels);
}
