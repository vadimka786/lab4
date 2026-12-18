#pragma once
#include <string>

// Общий интерфейс последовательного порта (Windows и Linux).
bool open_port(const std::string& name);   // 9600 8N1, без управления потоком
int  read_port(char* buf, int capacity);   // >0 байты, 0 таймаут (200 мс), -1 ошибка
bool write_all(const char* buf, int size); // true только если ушли все байты
void close_port();
