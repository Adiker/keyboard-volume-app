#pragma once

// Keep the capture handoff testable without grabbing the user's keyboard.
template <typename Device> bool tryGrabForCapture(Device& device)
{
    return device.grab();
}
