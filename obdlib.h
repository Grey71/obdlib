#ifndef OBDLIB_H
#define OBDLIB_H

/* Минимальный заголовок для OBD библиотеки.
   Совместим с реализацией в dllmain.cpp — объявляет макрос OBD_API
   и экспортируемые C-совместимые функции.
*/

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Если OBD_API уже определён извне — используем как есть */
#ifndef OBD_API
  /* На Windows: экспорт при сборке DLL, импорт при использовании */
  #ifdef _WIN32
    #ifdef BUILDING_OBD_DLL
      #define OBD_API __declspec(dllexport)
    #else
      #define OBD_API __declspec(dllimport)
    #endif
  #else
    /* На POSIX просто пустой макрос */
    #define OBD_API
  #endif
#endif /* OBD_API */

/* Экспортируемые функции.
   Возвращаемые C-строки выделены в куче и должны быть освобождены
   вызовом `obd_free`.
*/

OBD_API int   obd_open(const char* port, int baud);
OBD_API void  obd_close(void);

/* Возвращают указатель на heap-строку (NULL или pointer).
   Пользователь обязан вызвать `obd_free` для освобождения. */
OBD_API const char* obd_query_all_json(void);
OBD_API const char* obd_query_live_json(void);

/* Освобождение строк, возвращённых выше */
OBD_API void obd_free(const char* p);

/* Возвращает копию последней ошибки (heap-строка), освобождается через `obd_free`.
   Если ошибки нет — возвращает NULL. */
OBD_API char* obd_last_error(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* OBDLIB_H */