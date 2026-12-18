#pragma once
#include <cmath>
#include <locale>
#include <sstream>
#include <string>

// Разбор одной строки: ровно одно конечное число, пробелы вокруг допустимы.
inline bool parse_number(const std::string& line, double& value) {
    std::istringstream in(line);
    in.imbue(std::locale::classic());
    if (!(in >> value) || !std::isfinite(value)) return false;
    in >> std::ws;
    return in.eof();
}

// Сборка строк из потока байтов. Состояние живёт между вызовами feed().
class Decoder {
public:
    // on_value(double) вызывается для каждой полной корректной строки.
    template <class F>
    void feed(const char* buf, int n, F on_value) {
        for (int i = 0; i < n; ++i) {
            char c = buf[i];
            if (c == '\n') {
                if (!dropping_) {
                    if (!tail_.empty() && tail_.back() == '\r') tail_.pop_back();
                    double value;
                    if (parse_number(tail_, value)) on_value(value);
                }
                tail_.clear();
                dropping_ = false;
            } else if (!dropping_) {
                if (tail_.size() < 64) tail_ += c;
                else { tail_.clear(); dropping_ = true; } // слишком длинная строка
            }
        }
    }
    const std::string& tail() const { return tail_; }

private:
    std::string tail_;
    bool dropping_ = false;
};
