#include <chrono>
#include <csignal>
#include <iostream>

#include "decoder.hpp"
#include "serial.hpp"
#include "storage.hpp"

static volatile std::sig_atomic_t g_stop = 0;
static void on_sigint(int) { g_stop = 1; } // только флаг, никакого ввода-вывода

static long long unix_now() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: logger <port> [data_dir]\n"
                  << "  Linux:   ./logger /dev/pts/3 data\n"
                  << "  Windows: logger.exe COM5 data\n";
        return 1;
    }
    std::string dir = argc >= 3 ? argv[2] : ".";
    std::signal(SIGINT, on_sigint);

    Storage st(dir);
    long long now = unix_now();
    if (!st.recover(now)) return 1;
    st.service(now);
    st.cleanup(now);

    if (!open_port(argv[1])) return 1;
    std::cerr << "Logger started, port " << argv[1] << ", data in '" << dir << "'. Ctrl+C to stop.\n";

    Decoder dec;
    char buf[256];
    long long lastT = now;
    int rc = 0;
    auto lastCleanup = std::chrono::steady_clock::now();
    while (!g_stop) {
        int n = read_port(buf, sizeof(buf));
        if (n < 0) { std::cerr << "Port read error\n"; rc = 1; break; }
        now = unix_now();
        if (now < lastT) {
            std::cerr << "System clock went backwards, stopping\n";
            rc = 1;
            break;
        }
        lastT = now;
        if (n > 0) {
            bool failed = false;
            dec.feed(buf, n, [&](double v) {
                if (failed) return;
                if (!st.on_measurement(now, v)) { failed = true; return; }
                std::cout << now << " " << v << std::endl;
            });
            if (failed) { rc = 1; break; }
        }
        st.service(now);
        if (std::chrono::steady_clock::now() - lastCleanup >= std::chrono::seconds(60)) {
            st.service(now);
            st.cleanup(now);
            lastCleanup = std::chrono::steady_clock::now();
        }
    }
    close_port();
    std::cerr << "Logger stopped\n";
    return rc;
}
