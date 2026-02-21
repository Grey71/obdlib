// pch.h: это предварительно скомпилированный заголовочный файл.
// Перечисленные ниже файлы компилируются только один раз, что ускоряет последующие сборки.
// Это также влияет на работу IntelliSense, включая многие функции просмотра и завершения кода.
// Однако изменение любого из приведенных здесь файлов между операциями сборки приведет к повторной компиляции всех(!) этих файлов.
// Не добавляйте сюда файлы, которые планируете часто изменять, так как в этом случае выигрыша в производительности не будет.
// Добавьте сюда заголовочные файлы для предварительной компиляции
// obdlib.h
#ifndef OBDLIB_H
#define OBDLIB_H

#ifdef _WIN32
#ifdef OBDLIB_EXPORTS
#define OBD_API __declspec(dllexport)
#else
#define OBD_API __declspec(dllimport)
#endif
#else
#define OBD_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

    OBD_API int obd_open(const char* port, int baud);
    OBD_API void obd_close(void);
    OBD_API const char* obd_query_all_json(void);
    OBD_API const char* obd_query_live_json(void);
    OBD_API void obd_free(const char* p);
    OBD_API const char* obd_last_error(void);

#ifdef __cplusplus
}
#endif

#endif // OBDLIB_H
