#pragma once

#include <QFile>
#include <QString>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

// Check the opened descriptor so a path replacement cannot substitute a FIFO.
inline bool openRegularFile(QFile& file, const QString& path, QIODevice::OpenMode mode)
{
    const bool append = mode.testFlag(QIODevice::Append);
    const auto flag = [](int value) { return static_cast<unsigned int>(value); };
    const auto access = append ? flag(O_WRONLY) | flag(O_APPEND) | flag(O_CREAT) : flag(O_RDONLY);
    const int fd = ::open(QFile::encodeName(path).constData(),
                          static_cast<int>(access | flag(O_NONBLOCK) | flag(O_CLOEXEC)), 0600);
    if (fd < 0) return false;

    struct stat status
    {
    };
    if (::fstat(fd, &status) == 0 && S_ISREG(status.st_mode) &&
        file.open(fd, mode, QFileDevice::AutoCloseHandle))
        return true;

    ::close(fd);
    return false;
}
