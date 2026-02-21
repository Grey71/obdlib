/* План (псевдокод):
   - Этот исходник реализует DLL; при определении функций нельзя использовать __declspec(dllimport).
   - Убедиться, что при компиляции этого файла символ BUILDING_OBD_DLL определён,
     чтобы макрос OBD_API стал __declspec(dllexport).
   - Внести минимальное изменение: определить BUILDING_OBD_DLL в начале этого файла на Windows.
   - Не менять остальной код — только добавить директиву определения перед объявлением OBD_API.
*/

#ifdef _WIN32
// При сборке реализации DLL в этом файле гарантируем экспорт символов.
// Если вы собираете DLL через проект, лучше объявлять BUILDING_OBD_DLL в настройках проекта.
// Это защитная мера: если BUILDING_OBD_DLL уже задано извне, новое определение не повредит.
#ifndef BUILDING_OBD_DLL
#define BUILDING_OBD_DLL
#endif
#endif

#ifndef OBD_API
#ifdef _WIN32
  // Для сборки DLL: можно определить BUILDING_OBD_DLL в настройках проекта,
  // чтобы экспортировать символы при сборке DLL. При использовании - будут импортироваться.
  #ifdef BUILDING_OBD_DLL
    #define OBD_API __declspec(dllexport)
  #else
    #define OBD_API __declspec(dllimport)
  #endif
#else
  // На POSIX просто пустой макрос
  #define OBD_API
#endif
#endif

// --- Ниже оригинальный код файла с минимальными исправлениями для корректного выделения/освобождения строк ---

// dllmain.cpp : Определяет точку входа для приложения DLL.
// obdlib.cpp - ИСПРАВЛЕННАЯ ВЕРСИЯ
#include "obdlib.h"
#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <sstream>
#include <iomanip>
#include <chrono>
#include <thread>
#include <cstdint>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <sys/select.h>
#include <errno.h>
#include "pch.h"
#endif

static std::mutex g_mutex;
static std::string g_last_error;

#ifdef _WIN32
static HANDLE g_hCom = INVALID_HANDLE_VALUE;
#else
static int g_fd = -1;
#endif

// Вспомогательные функции
static void set_error(const std::string& err) {
    g_last_error = err;
}

static std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) start++;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) end--;
    return s.substr(start, end - start);
}

static std::string remove_spaces(const std::string& s) {
    std::string result;
    for (char c : s) {
        if (!std::isspace(static_cast<unsigned char>(c))) result += c;
    }
    return result;
}

static int hex_to_int(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return -1;
}

static std::vector<unsigned char> hex_string_to_bytes(const std::string& hex) {
    std::vector<unsigned char> bytes;
    std::string clean = remove_spaces(hex);

    if (clean.length() % 2 != 0) return bytes;

    for (size_t i = 0; i < clean.length(); i += 2) {
        int high = hex_to_int(clean[i]);
        int low = hex_to_int(clean[i + 1]);
        if (high < 0 || low < 0) return std::vector<unsigned char>();
        bytes.push_back(static_cast<unsigned char>((high << 4) | low));
    }
    return bytes;
}

// Вспомогательная функция: создать heap-строку (char*) из std::string, освобождаема я delete[]
static char* make_cstr(const std::string& s) {
    char* out = new char[s.size() + 1];
    std::memcpy(out, s.c_str(), s.size() + 1);
    return out;
}

// Функции для работы с COM-портом
#ifdef _WIN32
static bool serial_open_windows(const std::string& port, int baud) {
    std::string full_path = "\\\\.\\" + port;
    g_hCom = CreateFileA(
        full_path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        NULL,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );

    if (g_hCom == INVALID_HANDLE_VALUE) {
        set_error("Cannot open port " + port + " (error: " + std::to_string(GetLastError()) + ")");
        return false;
    }

    DCB dcb = { 0 };
    dcb.DCBlength = sizeof(DCB);

    if (!GetCommState(g_hCom, &dcb)) {
        set_error("GetCommState failed");
        CloseHandle(g_hCom);
        g_hCom = INVALID_HANDLE_VALUE;
        return false;
    }

    dcb.BaudRate = baud;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;

    if (!SetCommState(g_hCom, &dcb)) {
        set_error("SetCommState failed");
        CloseHandle(g_hCom);
        g_hCom = INVALID_HANDLE_VALUE;
        return false;
    }

    COMMTIMEOUTS timeouts = { 0 };
    timeouts.ReadIntervalTimeout = 50;
    timeouts.ReadTotalTimeoutConstant = 1000;
    timeouts.ReadTotalTimeoutMultiplier = 10;
    timeouts.WriteTotalTimeoutConstant = 1000;
    timeouts.WriteTotalTimeoutMultiplier = 10;

    if (!SetCommTimeouts(g_hCom, &timeouts)) {
        set_error("SetCommTimeouts failed");
        CloseHandle(g_hCom);
        g_hCom = INVALID_HANDLE_VALUE;
        return false;
    }

    PurgeComm(g_hCom, PURGE_RXCLEAR | PURGE_TXCLEAR);
    return true;
}

static bool serial_write_windows(const std::string& data) {
    DWORD written = 0;
    if (!WriteFile(g_hCom, data.c_str(), static_cast<DWORD>(data.size()), &written, NULL)) {
        set_error("WriteFile failed");
        return false;
    }
    return written == data.size();
}

static bool serial_read_until_windows(std::string& response, char until, int timeout_ms) {
    response.clear();
    char buf[256];
    auto start = std::chrono::steady_clock::now();

    while (true) {
        DWORD read = 0;
        if (ReadFile(g_hCom, buf, sizeof(buf) - 1, &read, NULL) && read > 0) {
            buf[read] = '\0';
            response += buf;
            if (response.find(until) != std::string::npos) {
                return true;
            }
        }

        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
        if (elapsed > timeout_ms) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

#else // POSIX (Linux)
static speed_t baud_to_termios(int baud) {
    switch (baud) {
    case 9600: return B9600;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
    default: return B38400;
    }
}

static bool serial_open_posix(const std::string& port, int baud) {
    g_fd = open(port.c_str(), O_RDWR | O_NOCTTY | O_SYNC);
    if (g_fd < 0) {
        set_error("Cannot open port " + port + ": " + strerror(errno));
        return false;
    }

    struct termios tty;
    memset(&tty, 0, sizeof(tty));

    if (tcgetattr(g_fd, &tty) != 0) {
        set_error("tcgetattr failed: " + std::string(strerror(errno)));
        close(g_fd);
        g_fd = -1;
        return false;
    }

    speed_t speed = baud_to_termios(baud);
    cfsetospeed(&tty, speed);
    cfsetispeed(&tty, speed);

    tty.c_cflag = (tty.c_cflag & ~CSIZE) | CS8;
    tty.c_iflag &= ~IGNBRK;
    tty.c_lflag = 0;
    tty.c_oflag = 0;
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 5;

    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cflag &= ~(PARENB | PARODD);
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CRTSCTS;

    if (tcsetattr(g_fd, TCSANOW, &tty) != 0) {
        set_error("tcsetattr failed: " + std::string(strerror(errno)));
        close(g_fd);
        g_fd = -1;
        return false;
    }

    tcflush(g_fd, TCIOFLUSH);
    return true;
}

static bool serial_write_posix(const std::string& data) {
    ssize_t written = write(g_fd, data.c_str(), data.size());
    if (written < 0) {
        set_error("write failed: " + std::string(strerror(errno)));
        return false;
    }
    return static_cast<size_t>(written) == data.size();
}

static bool serial_read_until_posix(std::string& response, char until, int timeout_ms) {
    response.clear();
    char buf[256];
    auto start = std::chrono::steady_clock::now();

    while (true) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(g_fd, &set);

        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 100000; // 100ms

        if (select(g_fd + 1, &set, NULL, NULL, &tv) > 0) {
            ssize_t n = read(g_fd, buf, sizeof(buf) - 1);
            if (n > 0) {
                buf[n] = '\0';
                response += buf;
                if (response.find(until) != std::string::npos) {
                    return true;
                }
            }
        }

        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
        if (elapsed > timeout_ms) {
            return false;
        }
    }
}
#endif

// Обертки для платформонезависимой работы
static bool serial_open(const std::string& port, int baud) {
#ifdef _WIN32
    return serial_open_windows(port, baud);
#else
    return serial_open_posix(port, baud);
#endif
}

static void serial_close() {
#ifdef _WIN32
    if (g_hCom != INVALID_HANDLE_VALUE) {
        CloseHandle(g_hCom);
        g_hCom = INVALID_HANDLE_VALUE;
    }
#else
    if (g_fd >= 0) {
        close(g_fd);
        g_fd = -1;
    }
#endif
}

static bool serial_write(const std::string& data) {
#ifdef _WIN32
    return serial_write_windows(data);
#else
    return serial_write_posix(data);
#endif
}

static bool serial_read_until(std::string& response, char until, int timeout_ms = 2000) {
#ifdef _WIN32
    return serial_read_until_windows(response, until, timeout_ms);
#else
    return serial_read_until_posix(response, until, timeout_ms);
#endif
}

// Функции для работы с ELM327
static bool send_command(const std::string& cmd, std::string& response, int timeout_ms = 2000) {
    std::lock_guard<std::mutex> lock(g_mutex);

    if (!serial_write(cmd + "\r")) {
        return false;
    }

    if (!serial_read_until(response, '>', timeout_ms)) {
        set_error("Timeout waiting for response to: " + cmd);
        return false;
    }

    // Удаляем команду из ответа и символ '>'
    size_t pos = response.find(cmd);
    if (pos != std::string::npos) {
        response = response.substr(pos + cmd.length());
    }

    pos = response.find('>');
    if (pos != std::string::npos) {
        response = response.substr(0, pos);
    }

    // Удаляем служебные сообщения ELM327
    response = trim(response);

    return true;
}

static bool init_elm327() {
    std::string response;

    // Сброс
    if (!send_command("ATZ", response, 3000)) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // Настройка
    if (!send_command("ATE0", response)) return false; // Echo off
    if (!send_command("ATL0", response)) return false; // Linefeeds off
    if (!send_command("ATS0", response)) return false; // Spaces off
    if (!send_command("ATH0", response)) return false; // Headers off

    // Для Volvo S60 2008 - CAN протокол
    if (!send_command("ATSP 6", response)) { // ISO 15765-4 CAN (11/500)
        // Пробуем автоматический выбор
        send_command("ATSP0", response);
    }

    // Проверка связи
    if (!send_command("ATI", response)) return false;

    return true;
}

// OBD-II запросы
static std::string request_vin() {
    std::string response;
    if (!send_command("09 02", response, 5000)) {
        return "";
    }

    std::vector<unsigned char> bytes = hex_string_to_bytes(response);
    if (bytes.size() < 7) return "";

    // VIN начинается с 4 байта (первые 3 байта: 49 02 01)
    std::string vin;
    for (size_t i = 3; i < bytes.size(); i++) {
        if (bytes[i] >= 0x20 && bytes[i] <= 0x7E) { // Печатные ASCII
            vin += static_cast<char>(bytes[i]);
        }
    }

    return vin;
}

static std::string request_calibration_id() {
    std::string response;
    if (!send_command("09 04", response, 4000)) {
        return "";
    }

    std::vector<unsigned char> bytes = hex_string_to_bytes(response);
    if (bytes.size() < 4) return "";

    std::string calid;
    for (size_t i = 3; i < bytes.size(); i++) {
        if (bytes[i] >= 0x20 && bytes[i] <= 0x7E) {
            calid += static_cast<char>(bytes[i]);
        }
    }

    return calid;
}

static std::string request_cvn() {
    std::string response;
    if (!send_command("09 06", response, 4000)) {
        return "";
    }

    std::vector<unsigned char> bytes = hex_string_to_bytes(response);
    if (bytes.size() < 6) return "";

    // CVN обычно 2 или 4 байта
    std::string cvn;
    for (size_t i = 3; i < bytes.size(); i++) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02X", bytes[i]);
        cvn += buf;
    }

    return cvn;
}

static std::string request_ecu_name() {
    std::string response;
    if (!send_command("09 0A", response, 4000)) {
        return "";
    }

    std::vector<unsigned char> bytes = hex_string_to_bytes(response);
    if (bytes.size() < 4) return "";

    std::string name;
    for (size_t i = 3; i < bytes.size(); i++) {
        if (bytes[i] >= 0x20 && bytes[i] <= 0x7E) {
            name += static_cast<char>(bytes[i]);
        }
    }

    return name;
}

static std::vector<std::string> request_dtc() {
    std::vector<std::string> dtcs;
    std::string response;

    if (!send_command("03", response, 4000)) {
        return dtcs;
    }

    std::vector<unsigned char> bytes = hex_string_to_bytes(response);
    if (bytes.size() < 3) return dtcs;

    // Парсинг DTC (Mode 03 response)
    for (size_t i = 1; i + 1 < bytes.size(); i += 2) {
        if (bytes[i] == 0 && bytes[i + 1] == 0) continue;

        char dtc[6];
        int type = (bytes[i] >> 6) & 0x03;
        char prefix = 'P';
        if (type == 1) prefix = 'C';
        else if (type == 2) prefix = 'B';
        else if (type == 3) prefix = 'U';

        snprintf(dtc, sizeof(dtc), "%c%02X%02X", prefix, bytes[i] & 0x3F, bytes[i + 1]);
        dtcs.push_back(dtc);
    }

    return dtcs;
}

static std::map<std::string, double> request_live_data() {
    std::map<std::string, double> data;
    std::string response;

    // Для Volvo S60 поддерживаются стандартные PID

    // RPM (PID 0C)
    if (send_command("01 0C", response, 1000)) {
        std::vector<unsigned char> bytes = hex_string_to_bytes(response);
        if (bytes.size() >= 4) {
            int rpm = ((bytes[2] << 8) | bytes[3]) / 4;
            data["rpm"] = static_cast<double>(rpm);
        }
    }

    // Speed (PID 0D)
    if (send_command("01 0D", response, 1000)) {
        std::vector<unsigned char> bytes = hex_string_to_bytes(response);
        if (bytes.size() >= 3) {
            data["speed"] = static_cast<double>(bytes[2]);
        }
    }

    // Coolant temp (PID 05)
    if (send_command("01 05", response, 1000)) {
        std::vector<unsigned char> bytes = hex_string_to_bytes(response);
        if (bytes.size() >= 3) {
            data["coolant_temp"] = static_cast<double>(bytes[2] - 40);
        }
    }

    // Engine load (PID 04)
    if (send_command("01 04", response, 1000)) {
        std::vector<unsigned char> bytes = hex_string_to_bytes(response);
        if (bytes.size() >= 3) {
            data["engine_load"] = static_cast<double>(bytes[2]) * 100.0 / 255.0;
        }
    }

    // MAF (PID 10)
    if (send_command("01 10", response, 1000)) {
        std::vector<unsigned char> bytes = hex_string_to_bytes(response);
        if (bytes.size() >= 4) {
            int maf = (bytes[2] << 8) | bytes[3];
            data["maf"] = static_cast<double>(maf) / 100.0;
        }
    }

    // Throttle position (PID 11)
    if (send_command("01 11", response, 1000)) {
        std::vector<unsigned char> bytes = hex_string_to_bytes(response);
        if (bytes.size() >= 3) {
            data["throttle"] = static_cast<double>(bytes[2]) * 100.0 / 255.0;
        }
    }

    // Timing advance (PID 0E)
    if (send_command("01 0E", response, 1000)) {
        std::vector<unsigned char> bytes = hex_string_to_bytes(response);
        if (bytes.size() >= 3) {
            data["timing_advance"] = (static_cast<double>(bytes[2]) / 2.0) - 64.0;
        }
    }

    // Fuel pressure (PID 0A)
    if (send_command("01 0A", response, 1000)) {
        std::vector<unsigned char> bytes = hex_string_to_bytes(response);
        if (bytes.size() >= 3) {
            data["fuel_pressure"] = static_cast<double>(bytes[2]) * 3.0;
        }
    }

    return data;
}

static int get_year_from_vin(const std::string& vin) {
    if (vin.length() < 10) return 0;

    char year_char = vin[9]; // 10-й символ (индекс 9)

    // Таблица соответствия для Volvo (2000-2039)
    if (year_char >= 'A' && year_char <= 'Y') {
        if (year_char <= 'H') return 2000 + (year_char - 'A'); // A=2000, B=2001, ..., H=2007
        if (year_char == 'J') return 2008; // J=2008
        if (year_char == 'K') return 2009; // K=2009
        if (year_char == 'L') return 2010; // L=2010
        if (year_char >= 'M') return 2011 + (year_char - 'M'); // M=2011, ..., Y=2022
    }
    else if (year_char >= '1' && year_char <= '9') {
        return 2001 + (year_char - '1'); // 1=2001, ..., 9=2009
    }

    return 0;
}

// Основные экспортируемые функции
extern "C" {

    OBD_API int obd_open(const char* port, int baud) {
        std::lock_guard<std::mutex> lock(g_mutex);

        if (!port) {
            set_error("Port name is null");
            return 0;
        }

        if (!serial_open(port, baud)) {
            return 0;
        }

        if (!init_elm327()) {
            serial_close();
            return 0;
        }

        return 1;
    }

    OBD_API void obd_close() {
        std::lock_guard<std::mutex> lock(g_mutex);
        serial_close();
    }

    OBD_API const char* obd_query_all_json() {
        std::lock_guard<std::mutex> lock(g_mutex);

        std::ostringstream json;
        json << "{";

        // VIN
        {
            std::string vin = request_vin();
            json << "\"vin\":\"" << vin << "\"";
        }

        // Calibration ID
        {
            std::string calid = request_calibration_id();
            json << ",\"calibration_id\":\"" << calid << "\"";
        }

        // CVN
        {
            std::string cvn = request_cvn();
            json << ",\"cvn\":\"" << cvn << "\"";
        }

        // ECU name
        {
            std::string ecu_name = request_ecu_name();
            json << ",\"ecu_name\":\"" << ecu_name << "\"";
        }

        // DTCs
        {
            std::vector<std::string> dtcs = request_dtc();
            json << ",\"dtcs\":[";
            bool first = true;
            for (const auto& dtc : dtcs) {
                if (!first) json << ",";
                json << "\"" << dtc << "\"";
                first = false;
            }
            json << "]";
        }

        // Живые данные
        {
            std::map<std::string, double> live = request_live_data();

            json << ",\"live_data\":{";
            bool first = true;
            for (const auto& item : live) {
                if (!first) json << ",";
                json << "\"" << item.first << "\":" << item.second;
                first = false;
            }
            json << "}";
        }

        json << "}";

        // Выделяем C-строку в куче, которую вызывающий код должен освободить через `obd_free`.
        char* result = make_cstr(json.str());
        return result;
    }
    
    extern "C" OBD_API const char* obd_query_live_json(void) {
        std::lock_guard<std::mutex> lock(g_mutex);

        std::map<std::string, double> live = request_live_data();

        std::ostringstream json;
        json << "{";

        bool first = true;
        for (const auto& item : live) {
            if (!first) json << ",";
            json << "\"" << item.first << "\":" << item.second;
            first = false;
        }

        json << "}";

        char* result = make_cstr(json.str());
        return result;
    }
    OBD_API void obd_free(const char* p)
    {
        if (!p) return;
        // Память была выделена через `new char[]` в `make_cstr`, поэтому освобождаем через delete[].
        delete[] const_cast<char*>(p);
    }
    OBD_API char* obd_last_error(void)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_last_error.empty()) return nullptr;
        // Возвращаем копию строки ошибки, освобождаему вызывающим через `obd_free`.
        return make_cstr(g_last_error);
    }
}