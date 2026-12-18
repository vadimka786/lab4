#include "serial.hpp"
#include <cstdio>

#ifdef _WIN32
// ============================ Windows ============================
#include <windows.h>

static HANDLE port = INVALID_HANDLE_VALUE;

void close_port() {
    if (port != INVALID_HANDLE_VALUE) {
        CloseHandle(port);
        port = INVALID_HANDLE_VALUE;
    }
}

bool open_port(const std::string& name) {
    std::string path = "\\\\.\\" + name; // COM5 -> \\.\COM5 (нужно для COM10 и выше)
    port = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                       OPEN_EXISTING, 0, nullptr);
    if (port == INVALID_HANDLE_VALUE) {
        std::fprintf(stderr, "CreateFile(%s) failed, error %lu\n", path.c_str(), GetLastError());
        return false;
    }
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(port, &dcb)) {
        std::fprintf(stderr, "GetCommState failed, error %lu\n", GetLastError());
        close_port();
        return false;
    }
    dcb.BaudRate = CBR_9600;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    dcb.fDtrControl = DTR_CONTROL_DISABLE;
    dcb.fNull = FALSE;
    dcb.fAbortOnError = FALSE;
    if (!SetCommState(port, &dcb)) {
        std::fprintf(stderr, "SetCommState failed, error %lu\n", GetLastError());
        close_port();
        return false;
    }
    COMMTIMEOUTS tm{};
    tm.ReadIntervalTimeout = MAXDWORD;       // вместе с Constant: ждать до 200 мс
    tm.ReadTotalTimeoutConstant = 200;       // и вернуться, если данных нет
    tm.WriteTotalTimeoutConstant = 1000;
    if (!SetCommTimeouts(port, &tm)) {
        std::fprintf(stderr, "SetCommTimeouts failed, error %lu\n", GetLastError());
        close_port();
        return false;
    }
    return true;
}

int read_port(char* buf, int capacity) {
    DWORD n = 0;
    if (!ReadFile(port, buf, static_cast<DWORD>(capacity), &n, nullptr)) {
        std::fprintf(stderr, "ReadFile failed, error %lu\n", GetLastError());
        return -1;
    }
    return static_cast<int>(n);
}

bool write_all(const char* buf, int size) {
    int offset = 0;
    while (offset < size) {
        DWORD written = 0;
        if (!WriteFile(port, buf + offset, static_cast<DWORD>(size - offset), &written, nullptr)) {
            std::fprintf(stderr, "WriteFile failed, error %lu\n", GetLastError());
            return false;
        }
        if (written == 0) return false; // таймаут записи: не зацикливаемся
        offset += static_cast<int>(written);
    }
    return true;
}

#else
// ============================= Linux =============================
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

static int fd = -1;

void close_port() {
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

bool open_port(const std::string& name) {
    fd = open(name.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        std::fprintf(stderr, "open(%s) failed: %s\n", name.c_str(), std::strerror(errno));
        return false;
    }
    termios tty{};
    if (tcgetattr(fd, &tty) != 0) {
        std::fprintf(stderr, "tcgetattr failed: %s\n", std::strerror(errno));
        close_port();
        return false;
    }
    cfmakeraw(&tty);
    cfsetispeed(&tty, B9600);
    cfsetospeed(&tty, B9600);
    tty.c_cflag &= ~(CSIZE | PARENB | CSTOPB);
    tty.c_cflag |= CS8 | CLOCAL | CREAD;
#ifdef CRTSCTS
    tty.c_cflag &= ~CRTSCTS;
#endif
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 0;
    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        std::fprintf(stderr, "tcsetattr failed: %s\n", std::strerror(errno));
        close_port();
        return false;
    }
    return true;
}

int read_port(char* buf, int capacity) {
    pollfd item{fd, POLLIN, 0};
    int r = poll(&item, 1, 200);
    if (r < 0) return errno == EINTR ? 0 : -1;
    if (r == 0) return 0;
    if (item.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
    if (!(item.revents & POLLIN)) return 0;
    ssize_t n = read(fd, buf, static_cast<size_t>(capacity));
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
    return static_cast<int>(n);
}

bool write_all(const char* buf, int size) {
    int offset = 0;
    while (offset < size) {
        ssize_t n = write(fd, buf + offset, static_cast<size_t>(size - offset));
        if (n > 0) {
            offset += static_cast<int>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && errno == EAGAIN) {
            pollfd item{fd, POLLOUT, 0};
            if (poll(&item, 1, 1000) <= 0) return false; // ограниченное ожидание
        } else {
            return false; // ошибка или нулевая запись
        }
    }
    return true;
}
#endif
