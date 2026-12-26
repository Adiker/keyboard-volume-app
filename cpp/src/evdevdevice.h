#pragma once

#include <QString>
#include <cstdint>

struct libevdev;
struct libevdev_uinput;

class EvdevDevice
{
  public:
    enum class OpenMode : std::uint8_t
    {
        ReadOnly,
        ReadWrite,
    };

    EvdevDevice() = default;
    explicit EvdevDevice(const QString& path, OpenMode mode = OpenMode::ReadOnly);
    ~EvdevDevice();

    EvdevDevice(const EvdevDevice&) = delete;
    EvdevDevice& operator=(const EvdevDevice&) = delete;
    EvdevDevice(EvdevDevice&& other) noexcept;
    EvdevDevice& operator=(EvdevDevice&& other) noexcept;

    bool open(const QString& path, OpenMode mode = OpenMode::ReadOnly);
    bool isOpen() const;
    bool isWritable() const;
    void close();

    int fd() const;
    libevdev* dev() const;

    bool readyForGrab() const;
    bool grab();
    void ungrab();
    bool isGrabbed() const;

    bool createUinput();
    void destroyUinput();
    libevdev_uinput* uinput() const;
    int uinputFd() const;
    // Persistent read-only evdev fd for LED state; avoids repeated close/RCU waits.
    int uinputLedStateFd();

    const char* name() const;
    const char* phys() const;
    bool hasEventType(unsigned int type) const;
    bool hasEventCode(unsigned int type, unsigned int code) const;
    bool setLedValue(unsigned int code, bool enabled);
    void preserveLedStateFromUinput();
    void restorePreservedLedState();

  private:
    int m_fd = -1;
    libevdev* m_dev = nullptr;
    libevdev_uinput* m_ui = nullptr;
    int m_uinputLedStateFd = -1;
    bool m_writable = false;
    bool m_grabbed = false;
    bool m_hasPreservedLedState = false;
    unsigned int m_preservedLedMask = 0;
};
