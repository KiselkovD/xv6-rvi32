/**
 * @file string.c
 * @brief Реализация базовых функций работы с памятью и строками.
 *
 * Содержит аналоги стандартных функций libc: memset, memcmp, memmove,
 * memcpy, strncmp, strncpy, safestrcpy, strlen. Используется в ядре,
 * так как стандартная библиотека недоступна.
 *
 * Принципы ОС: минимализм, самодостаточность, отсутствие внешних зависимостей.
 *
 * @see defs.h
 */

#include "types.h"

/**
 * @brief Заполнить участок памяти заданным байтом.
 * @param dst указатель на начало участка
 * @param c байт-заполнитель (передаётся как int, но используется младший байт)
 * @param n количество байт
 * @return указатель на dst
 */
void* memset(void *dst, int c, uint n)
{
    char *cdst = (char *)dst;
    for (int i = 0; i < n; i++) {
        cdst[i] = c;
    }
    return dst;
}

/**
 * @brief Сравнить два блока памяти.
 * @param v1 первый блок
 * @param v2 второй блок
 * @param n количество байт
 * @return 0 – если блоки равны, иначе разность первых несовпадающих байт
 */
int memcmp(const void *v1, const void *v2, uint n)
{
    const uchar *s1 = v1;
    const uchar *s2 = v2;
    while (n-- > 0) {
        if (*s1 != *s2)
            return *s1 - *s2;
        s1++;
        s2++;
    }
    return 0;
}

/**
 * @brief Копирование памяти с учётом возможного перекрытия областей.
 * @param dst указатель на назначение
 * @param src указатель на источник
 * @param n количество байт
 * @return указатель на dst
 *
 * @details Если src < dst и области перекрываются, копирование идёт с конца,
 *          иначе – с начала.
 */
void* memmove(void *dst, const void *src, uint n)
{
    const char *s = src;
    char *d = dst;
    if (s < d && s + n > d) {
        // перекрытие, копируем с конца
        s += n;
        d += n;
        while (n-- > 0)
            *--d = *--s;
    } else {
        // без перекрытия или dst раньше – копируем с начала
        while (n-- > 0)
            *d++ = *s++;
    }
    return dst;
}

/**
 * @brief Копирование памяти (реализовано через memmove).
 * @param dst назначение
 * @param src источник
 * @param n количество байт
 * @return указатель на dst
 * @note Функция существует для совместимости с GCC, но использовать следует memmove.
 */
void* memcpy(void *dst, const void *src, uint n)
{
    return memmove(dst, src, n);
}

/**
 * @brief Сравнить две строки с ограничением по длине.
 * @param p первая строка
 * @param q вторая строка
 * @param n максимальное количество символов для сравнения
 * @return 0 – если равны, иначе разность первых несовпадающих байт
 */
int strncmp(const char *p, const char *q, uint n)
{
    while (n > 0 && *p && *p == *q) {
        n--;
        p++;
        q++;
    }
    if (n == 0)
        return 0;
    return (uchar)*p - (uchar)*q;
}

/**
 * @brief Копировать строку с ограничением (без гарантии нуль-терминатора).
 * @param s буфер назначения
 * @param t исходная строка
 * @param n максимальное количество символов для копирования
 * @return указатель на s
 * @warning Если исходная строка длиннее n-1, результат не будет завершаться нулём.
 *          Для безопасного копирования используйте safestrcpy().
 */
char* strncpy(char *s, const char *t, int n)
{
    char *os = s;
    while (n-- > 0 && (*s++ = *t++) != 0)
        ;
    while (n-- > 0)
        *s++ = 0;
    return os;
}

/**
 * @brief Безопасное копирование строки с гарантированным нуль-терминатором.
 * @param s буфер назначения
 * @param t исходная строка
 * @param n размер буфера назначения (максимум)
 * @return указатель на s
 * @details Копирует не более n-1 символов и всегда добавляет завершающий '\0'.
 */
char* safestrcpy(char *s, const char *t, int n)
{
    char *os = s;
    if (n <= 0)
        return os;
    while (--n > 0 && (*s++ = *t++) != 0)
        ;
    *s = 0;
    return os;
}

/**
 * @brief Вычислить длину строки (количество символов до '\0').
 * @param s строка
 * @return длина (без учёта нуль-терминатора)
 */
int strlen(const char *s)
{
    int n = 0;
    for (; s[n]; n++)
        ;
    return n;
}