# Лабораторная работа 4. Регистратор температуры

Одна программа-регистратор (Windows + Linux): читает температуру из последовательного порта
(9600 8N1), сохраняет измерения и считает средние за календарный час и сутки.
Без датчика используется имитатор через пару виртуальных портов.

## Сборка

Linux (g++):

    g++ -std=c++17 -Wall -Wextra main.cpp serial.cpp storage.cpp -o logger
    g++ -std=c++17 -Wall -Wextra simulator.cpp serial.cpp -o simulator
    g++ -std=c++17 -Wall -Wextra tests.cpp storage.cpp -o tests

Windows, MinGW-w64: те же команды (имена выходных файлов: logger.exe и т.д.).
Если g++ старше 9 версии, для std::filesystem добавьте `-lstdc++fs`.

Windows, MSVC (Developer Command Prompt):

    cl /EHsc /std:c++17 main.cpp serial.cpp storage.cpp /Fe:logger.exe
    cl /EHsc /std:c++17 simulator.cpp serial.cpp /Fe:simulator.exe
    cl /EHsc /std:c++17 tests.cpp storage.cpp /Fe:tests.exe

## Запуск

Linux:

    socat -d -d pty,raw,echo=0 pty,raw,echo=0      # терминал A, напечатает 2 пути /dev/pts/N
    ./logger /dev/pts/3 data                        # терминал B (первый путь)
    ./simulator /dev/pts/4 60                       # терминал C (второй путь), 60 сообщений

Windows (пара COM5 <-> COM6, 9600 8N1):

    logger.exe COM5 data
    simulator.exe COM6 60

Параметры: `logger <порт> [каталог_данных]`, `simulator <порт> [число_сообщений]` (0 = бесконечно).
Остановка — Ctrl+C. Без аргументов программы печатают инструкцию.

## Протокол
Одно конечное вещественное число (десятичная точка) и LF; CRLF допустим. Пробелы вокруг числа допустимы.
Пустые строки, NaN, inf, `12x`, строки длиннее 64 байтов отбрасываются, следующая строка не портится.

## Файлы (UTC, Unix time в секундах, CSV, десятичная точка)
| Файл | Поля | Хранение |
|---|---|---|
| raw.csv | timestamp,temp | 24 часа (t >= now-86400) |
| hourly.csv | start,count,mean | скользящий календарный месяц |
| daily.csv | start,count,mean | с 1 января текущего года |

Пустые периоды пропускаются. Незавершённые периоды в hourly/daily не пишутся.

## Структура
- `serial.cpp` — единственный модуль с `#ifdef _WIN32` (CreateFile/ReadFile/WriteFile и open/poll/read/write).
- `decoder.hpp` — сборка строк из потока байтов и проверка числа.
- `storage.cpp` — raw.csv, агрегаты, закрытие периодов (`service`), восстановление (`recover`), очистка (`cleanup`), безопасная перезапись через .tmp + rename / MoveFileEx.
- `main.cpp` — цикл регистратора; `simulator.cpp` — имитатор; `tests.cpp` — тесты без порта (время передаётся параметрами).

## Восстановление после перезапуска
Читаются hourly.csv и daily.csv; из raw.csv восстанавливаются только те часы, которых ещё нет в hourly.csv.
Суточный агрегат = сохранённые часовые итоги (mean*count) + сырые часы, которых нет в hourly.csv, поэтому дублей нет.

## Известные ограничения
- Один регистратор, один порт; системное время не должно уменьшаться (иначе программа останавливается).
- flush не гарантирует запись на физический носитель; полная защита от потери питания не реализована.
- Последняя строка raw.csv без перевода строки считается оборванной и отбрасывается.
- Часовой пояс — всегда UTC.
