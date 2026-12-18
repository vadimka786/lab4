// Автотесты без порта: время передаётся параметрами.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

#include "decoder.hpp"
#include "storage.hpp"

namespace fs = std::filesystem;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::cout << "FAIL line " << __LINE__ << ": " #c "\n"; ++fails; } } while (0)

static std::string slurp(const std::string& p) {
    std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str();
}
static std::vector<double> run(Decoder& d, const std::string& s) {
    std::vector<double> r;
    d.feed(s.data(), (int)s.size(), [&](double v) { r.push_back(v); });
    return r;
}
static std::string fresh(const std::string& name) {
    fs::remove_all(name);
    return name;
}

int main() {
    // --- декодер ---
    {
        Decoder d;
        CHECK(run(d, "21.").empty() && d.tail() == "21.");
        auto r = run(d, "5\r\n22.0\n2");
        CHECK(r.size() == 2 && r[0] == 21.5 && r[1] == 22.0 && d.tail() == "2");
        r = run(d, "3.0\n");
        CHECK(r.size() == 1 && r[0] == 23.0 && d.tail().empty());
        CHECK(run(d, "bad\n12x\n").empty());
        CHECK(run(d, "NaN\ninf\n\n  \n").empty());
        r = run(d, std::string(65, '1') + "\n24.5\n");
        CHECK(r.size() == 1 && r[0] == 24.5); // длинная отброшена, следующая принята
        r = run(d, " 7.25 \n");
        CHECK(r.size() == 1 && r[0] == 7.25);
    }
    const long long D = 20000LL * 86400; // начало суток (UTC)
    // --- календарь ---
    {
        long long t = days_from_civil(2026, 3, 31) * 86400 + 12 * 3600 + 34 * 60 + 56;
        CHECK(month_ago_hour_start(t) == days_from_civil(2026, 2, 28) * 86400 + 12 * 3600);
        t = days_from_civil(2026, 1, 15) * 86400 + 5 * 3600;
        CHECK(month_ago_hour_start(t) == days_from_civil(2025, 12, 15) * 86400 + 5 * 3600);
        CHECK(year_start(days_from_civil(2026, 12, 18) * 86400) == days_from_civil(2026, 1, 1) * 86400);
        long long y; unsigned m, d; civil_from_days(0, y, m, d);
        CHECK(y == 1970 && m == 1 && d == 1);
    }
    // --- граница часа и «нет данных» ---
    {
        auto dir = fresh("t_hour");
        Storage s(dir); CHECK(s.recover(D));
        long long H = D + 10 * 3600;
        CHECK(s.on_measurement(H + 3590, 10));
        CHECK(s.on_measurement(H + 3595, 14));
        CHECK(s.on_measurement(H + 3600, 20));
        CHECK(s.service(H + 3600));          // закрылся только час H
        CHECK(slurp(dir + "/hourly.csv") ==
              "start,count,mean\n" + std::to_string(H) + ",2,12\n");
        CHECK(s.service(H + 7200));          // данных нет, но час H+3600 закрыт по таймауту
        CHECK(slurp(dir + "/hourly.csv").find(std::to_string(H + 3600) + ",1,20") != std::string::npos);
    }
    // --- сутки: 1 x 10 и 3 x 30 => n=4, mean=25 ---
    {
        auto dir = fresh("t_day");
        Storage s(dir); CHECK(s.recover(D));
        s.on_measurement(D + 100, 10);
        s.on_measurement(D + 3700, 30);
        s.on_measurement(D + 3800, 30);
        s.on_measurement(D + 7300, 30);
        s.service(D + 86400);
        CHECK(slurp(dir + "/daily.csv") == "start,count,mean\n" + std::to_string(D) + ",4,25\n");
    }
    // --- очистка: на границе сохраняется ---
    {
        auto dir = fresh("t_clean");
        Storage s(dir); CHECK(s.recover(D));
        long long now = D + 3 * 86400 + 5000;
        s.on_measurement(now - 86401, 1);
        s.on_measurement(now - 86400, 2);
        s.on_measurement(now - 10, 3);
        s.service(now);
        CHECK(s.cleanup(now));
        std::string raw = slurp(dir + "/raw.csv");
        CHECK(raw.find(std::to_string(now - 86401) + ",") == std::string::npos);
        CHECK(raw.find(std::to_string(now - 86400) + ",2") != std::string::npos);
        CHECK(raw.find(std::to_string(now - 10) + ",3") != std::string::npos);
    }
    // --- перезапуск в середине часа: без дублей ---
    {
        auto dir = fresh("t_restart");
        {
            Storage s(dir); s.recover(D);
            s.on_measurement(D + 100, 10);
            s.on_measurement(D + 200, 20);
        } // «аварийный» выход
        Storage s(dir); CHECK(s.recover(D + 300));
        s.on_measurement(D + 400, 30);
        s.service(D + 3600);
        CHECK(slurp(dir + "/hourly.csv") == "start,count,mean\n" + std::to_string(D) + ",3,20\n");
    }
    // --- перезапуск, когда час 1 уже закрыт, а сутки ещё открыты ---
    {
        auto dir = fresh("t_restart_day");
        {
            Storage s(dir); s.recover(D);
            s.on_measurement(D + 100, 10);        // час 0
            s.on_measurement(D + 3700, 30);       // час 1
            s.service(D + 3600);                  // час 0 закрыт, raw хранит оба
        }
        Storage s(dir); CHECK(s.recover(D + 3800));
        s.service(D + 86400);
        CHECK(slurp(dir + "/daily.csv") == "start,count,mean\n" + std::to_string(D) + ",2,20\n");
    }
    // --- оборванная последняя строка raw.csv ---
    {
        auto dir = fresh("t_trunc");
        fs::create_directories(dir);
        std::ofstream(dir + "/raw.csv") << "timestamp,temp\n" << D + 5 << ",10\n" << D + 6 << ",2";
        Storage s(dir); CHECK(s.recover(D + 10));
        s.on_measurement(D + 20, 30);
        s.service(D + 3600);
        CHECK(slurp(dir + "/hourly.csv") == "start,count,mean\n" + std::to_string(D) + ",2,20\n");
    }
    // --- повреждённый hourly.csv = ошибка ---
    {
        auto dir = fresh("t_corrupt");
        fs::create_directories(dir);
        std::ofstream(dir + "/hourly.csv") << "start,count,mean\nabc\n" << D << ",1,5\n";
        Storage s(dir); CHECK(!s.recover(D));
    }
    // --- ошибка ввода-вывода: каталог = файл ---
    {
        std::ofstream("t_file") << "x";
        Storage s("t_file"); CHECK(!s.recover(D));
        fs::remove("t_file");
    }
    for (auto d : {"t_hour", "t_day", "t_clean", "t_restart", "t_restart_day", "t_trunc", "t_corrupt"})
        fs::remove_all(d);
    std::cout << (fails ? "TESTS FAILED\n" : "ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
