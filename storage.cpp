#include "storage.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

// ------------------------- календарь (UTC) -------------------------
// Алгоритмы Говарда Хиннанта: дни от 1970-01-01 <-> дата.
long long days_from_civil(long long y, unsigned m, unsigned d) {
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const int mp = m > 2 ? static_cast<int>(m) - 3 : static_cast<int>(m) + 9;
    const unsigned doy = (153 * mp + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<long long>(doe) - 719468;
}

void civil_from_days(long long z, long long& y, unsigned& m, unsigned& d) {
    z += 719468;
    const long long era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = static_cast<long long>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
}

static unsigned days_in_month(long long y, unsigned m) {
    static const unsigned dm[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return (m == 2 && leap) ? 29 : dm[m - 1];
}

long long month_ago_hour_start(long long now) {
    long long days = now / 86400, secs = now % 86400;
    long long y; unsigned m, d;
    civil_from_days(days, y, m, d);
    if (m == 1) { m = 12; --y; } else { --m; }
    d = std::min(d, days_in_month(y, m)); // нет такого числа -> последний день
    long long t = days_from_civil(y, m, d) * 86400 + secs;
    return t / 3600 * 3600;
}

long long year_start(long long now) {
    long long y; unsigned m, d;
    civil_from_days(now / 86400, y, m, d);
    return days_from_civil(y, 1, 1) * 86400;
}

// ------------------------- вспомогательное -------------------------
static std::string num(double v) {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o << std::setprecision(12) << v;
    return o.str();
}

static std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> r;
    std::string cur;
    for (char c : s) {
        if (c == ',') { r.push_back(cur); cur.clear(); } else cur += c;
    }
    r.push_back(cur);
    return r;
}

static bool to_ll(const std::string& s, long long& v) {
    std::istringstream in(s);
    in.imbue(std::locale::classic());
    return (in >> v) && (in >> std::ws).eof();
}

static bool to_d(const std::string& s, double& v) {
    std::istringstream in(s);
    in.imbue(std::locale::classic());
    return (in >> v) && std::isfinite(v) && (in >> std::ws).eof();
}

static bool read_lines(const std::string& path, std::vector<std::string>& lines) {
    lines.clear();
    if (!fs::exists(path)) return true; // нет файла = пусто
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return true;
}

// Запись во временный файл + замена оригинала. Исходник не трогаем до успеха.
static bool write_atomic(const std::string& path, const std::string& content) {
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << content;
        f.flush();
        if (!f) return false;
    }
#ifdef _WIN32
    if (!MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
#else
    if (std::rename(tmp.c_str(), path.c_str()) != 0) return false;
#endif
    return true;
}

static const char* RAW_HEAD = "timestamp,temp";
static const char* AGG_HEAD = "start,count,mean";

// Читает hourly.csv / daily.csv. Битая последняя строка (обрыв) игнорируется
// с предупреждением, битая строка в середине = ошибка.
static bool load_table(const std::string& path, std::map<long long, Aggregate>& out) {
    std::vector<std::string> lines;
    if (!read_lines(path, lines)) { std::cerr << "Cannot read " << path << "\n"; return false; }
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i == 0) {
            if (lines[0] != AGG_HEAD) { std::cerr << path << ": bad header\n"; return false; }
            continue;
        }
        auto p = split(lines[i]);
        long long k, c; double mean;
        bool ok = p.size() == 3 && to_ll(p[0], k) && to_ll(p[1], c) && c > 0 && to_d(p[2], mean);
        if (!ok) {
            if (i + 1 == lines.size()) {
                std::cerr << path << ": truncated last line ignored\n";
                break;
            }
            std::cerr << path << ": corrupted line " << (i + 1) << "\n";
            return false;
        }
        Aggregate a;
        a.count = c;
        a.sum = mean * static_cast<double>(c);
        out[k] = a;
    }
    return true;
}

// ----------------------------- Storage -----------------------------
Storage::Storage(std::string dir) : dir_(std::move(dir)) {
    raw_ = dir_ + "/raw.csv";
    hourly_ = dir_ + "/hourly.csv";
    daily_ = dir_ + "/daily.csv";
}

bool Storage::write_table(const std::string& path, const std::map<long long, Aggregate>& m) {
    std::string s = std::string(AGG_HEAD) + "\n";
    for (const auto& kv : m)
        s += std::to_string(kv.first) + "," + std::to_string(kv.second.count) + "," +
             num(kv.second.mean()) + "\n";
    return write_atomic(path, s);
}

bool Storage::recover(long long now) {
    (void)now;
    std::error_code ec;
    fs::create_directories(dir_, ec);
    if (ec || !fs::is_directory(dir_)) {
        std::cerr << "Data directory unavailable: " << dir_ << "\n";
        return false;
    }
    hours_.clear(); days_.clear(); hourlyDone_.clear(); dailyDone_.clear();
    if (!load_table(hourly_, hourlyDone_) || !load_table(daily_, dailyDone_)) return false;

    std::vector<std::string> lines;
    if (!read_lines(raw_, lines)) { std::cerr << "Cannot read raw.csv\n"; return false; }
    {   // Последняя строка без '\n' = оборвана при сбое: считаем неполной и отбрасываем.
        std::ifstream f(raw_, std::ios::binary | std::ios::ate);
        if (f && f.tellg() > 0) {
            f.seekg(-1, std::ios::end);
            if (f.get() != '\n' && !lines.empty()) {
                std::cerr << "raw.csv: incomplete last line dropped\n";
                lines.pop_back();
            }
        }
    }
    std::string clean = std::string(RAW_HEAD) + "\n";
    std::map<long long, Aggregate> rawHours;
    int bad = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i == 0 && lines[0] == RAW_HEAD) continue;
        auto p = split(lines[i]);
        long long t; double v;
        if (p.size() == 2 && to_ll(p[0], t) && t >= 0 && to_d(p[1], v)) {
            clean += lines[i] + "\n";
            rawHours[t / 3600 * 3600].add(v);
        } else {
            ++bad;
        }
    }
    if (bad) std::cerr << "raw.csv: " << bad << " damaged line(s) dropped\n";
    // Перезапись нормализует файл (убирает оборванную строку, гарантирует '\n').
    if (!write_atomic(raw_, clean)) { std::cerr << "Cannot rewrite raw.csv\n"; return false; }

    // Часы: только те, которых ещё нет в hourly.csv.
    for (const auto& kv : rawHours)
        if (!hourlyDone_.count(kv.first)) hours_[kv.first] = kv.second;

    // Сутки: сохранённые часовые итоги + сырые часы, которых нет в hourly.csv.
    auto merge = [&](long long hour, const Aggregate& a) {
        long long day = hour / 86400 * 86400;
        if (dailyDone_.count(day)) return;
        days_[day].sum += a.sum;
        days_[day].count += a.count;
    };
    for (const auto& kv : hourlyDone_) merge(kv.first, kv.second);
    for (const auto& kv : hours_) merge(kv.first, kv.second);
    return true;
}

bool Storage::on_measurement(long long t, double v) {
    bool header = !fs::exists(raw_) || fs::file_size(raw_) == 0;
    std::ofstream f(raw_, std::ios::app | std::ios::binary);
    if (!f) { std::cerr << "Cannot open raw.csv\n"; return false; }
    if (header) f << RAW_HEAD << "\n";
    f << t << "," << num(v) << "\n";
    f.flush();
    if (!f) { std::cerr << "Write to raw.csv failed\n"; return false; }
    hours_[t / 3600 * 3600].add(v);
    days_[t / 86400 * 86400].add(v);
    return true;
}

bool Storage::close_periods(std::map<long long, Aggregate>& open,
                            std::map<long long, Aggregate>& done,
                            const std::string& path, long long period, long long now) {
    std::vector<long long> keys;
    for (const auto& kv : open) {
        if (kv.first + period <= now) keys.push_back(kv.first);
        else break; // map упорядочена
    }
    if (keys.empty()) return true;
    auto backup = done;
    for (long long k : keys) done[k] = open[k];
    if (!write_table(path, done)) {
        done = backup; // откат: данные остаются в памяти, повторим позже
        std::cerr << "Cannot save " << path << "\n";
        return false;
    }
    for (long long k : keys) open.erase(k);
    return true;
}

bool Storage::service(long long now) {
    bool a = close_periods(hours_, hourlyDone_, hourly_, 3600, now);
    bool b = close_periods(days_, dailyDone_, daily_, 86400, now);
    return a && b;
}

bool Storage::cleanup(long long now) {
    bool ok = true;
    // raw: хранить t >= now - 86400, но только если старые часы уже закрыты.
    long long cutoff = now - 86400;
    if (!hours_.empty() && hours_.begin()->first < cutoff) {
        std::cerr << "cleanup: unsaved old hours, raw.csv kept\n";
        ok = false;
    } else {
        std::vector<std::string> lines;
        if (read_lines(raw_, lines)) {
            std::string out = std::string(RAW_HEAD) + "\n";
            bool dropped = false;
            for (size_t i = 0; i < lines.size(); ++i) {
                if (i == 0 && lines[0] == RAW_HEAD) continue;
                auto p = split(lines[i]);
                long long t;
                if (p.size() == 2 && to_ll(p[0], t)) {
                    if (t >= cutoff) out += lines[i] + "\n"; else dropped = true;
                } else dropped = true;
            }
            if (dropped && !write_atomic(raw_, out)) { std::cerr << "cleanup raw failed\n"; ok = false; }
        } else ok = false;
    }
    // hourly: с начала часа «месяц назад»
    long long hc = month_ago_hour_start(now);
    auto hb = hourlyDone_;
    bool ch = false;
    for (auto it = hourlyDone_.begin(); it != hourlyDone_.end();) {
        if (it->first < hc) { it = hourlyDone_.erase(it); ch = true; } else ++it;
    }
    if (ch && !write_table(hourly_, hourlyDone_)) { hourlyDone_ = hb; ok = false; }
    // daily: с 1 января текущего года
    long long dc = year_start(now);
    auto db = dailyDone_;
    bool cd = false;
    for (auto it = dailyDone_.begin(); it != dailyDone_.end();) {
        if (it->first < dc) { it = dailyDone_.erase(it); cd = true; } else ++it;
    }
    if (cd && !write_table(daily_, dailyDone_)) { dailyDone_ = db; ok = false; }
    return ok;
}
