#pragma once
#include <map>
#include <string>

struct Aggregate {
    double sum = 0;
    long long count = 0;
    void add(double x) { sum += x; ++count; }
    double mean() const { return sum / count; } // count > 0
};

// Календарные функции (UTC, без зависимости от часового пояса ОС).
long long days_from_civil(long long y, unsigned m, unsigned d);
void civil_from_days(long long z, long long& y, unsigned& m, unsigned& d);
long long month_ago_hour_start(long long now); // начало часа «месяц назад»
long long year_start(long long now);           // 1 января текущего года, 00:00 UTC

// Время всегда приходит параметром (t, now) -> легко тестировать.
class Storage {
public:
    explicit Storage(std::string dir);
    bool recover(long long now);                    // загрузка CSV + восстановление
    bool on_measurement(long long t, double v);     // raw.csv + агрегаты
    bool service(long long now);                    // закрыть прошедшие часы/сутки
    bool cleanup(long long now);                    // удалить устаревшее

private:
    bool write_table(const std::string& path, const std::map<long long, Aggregate>& m);
    bool close_periods(std::map<long long, Aggregate>& open,
                       std::map<long long, Aggregate>& done,
                       const std::string& path, long long period, long long now);
    std::string dir_, raw_, hourly_, daily_;
    std::map<long long, Aggregate> hours_, days_;           // незакрытые
    std::map<long long, Aggregate> hourlyDone_, dailyDone_; // закрытые (= файлы)
};
