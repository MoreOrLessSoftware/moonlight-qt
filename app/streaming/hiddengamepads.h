#pragma once

#include <QStringList>

// Hides gamepads from other programs with the HidHide driver, if it's installed: a local game
// in a split screen reads every gamepad it can see, the other side's too. This program is put
// on HidHide's list of the ones that still see them. Only what we changed in HidHide's
// configuration is undone, and it's noted in the settings so that a later run can undo it
// after a crash. Windows only.
namespace HiddenGamepads
{
    bool isAvailable();

    // Hides every connected gamepad except these (by SplitScreen ID), showing any we hid
    // before that are among them now. Returns whether it worked.
    bool hideAllExcept(const QStringList& visibleIds);

    // Undoes everything hideAllExcept() did
    void restore();

    // Undoes what a run that has ended without restore() left behind
    void restoreAfterCrash();
}
