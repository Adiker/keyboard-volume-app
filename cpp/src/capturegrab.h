#pragma once

// Keep the capture handoff testable without grabbing the user's keyboard.
template <typename Device> bool tryGrabForCapture(Device& device)
{
    // A desktop press must not lose its release to the capture dialog.
    if (!device.readyForGrab() || !device.grab()) return false;
    // EVIOCGKEY and EVIOCGRAB are separate ioctls. If input arrived across
    // the boundary, immediately return to passive observation.
    if (device.readyForGrab()) return true;
    device.ungrab();
    return false;
}
