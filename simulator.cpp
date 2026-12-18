#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <string>
#include <thread>

#include "serial.hpp"

static volatile std::sig_atomic_t g_stop = 0;
static void on_sigint(int) { g_stop = 1; }

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: simulator <port> [count]   (count=0 -> forever, default 20)\n";
        return 1;
    }
    int count = argc >= 3 ? std::atoi(argv[2]) : 20;
    if (!open_port(argv[1])) return 1;
    std::signal(SIGINT, on_sigint);
    for (int i = 0; (count == 0 || i < count) && !g_stop; ++i) {
        double value = 20.0 + (i % 5) * 0.5;
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::fixed << std::setprecision(2) << value << "\n";
        std::string msg = out.str();
        if (!write_all(msg.data(), int(msg.size()))) break;
        std::cerr << "sent " << value << "\n";
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    close_port();
    return 0;
}
