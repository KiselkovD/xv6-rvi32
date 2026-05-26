/**
 * @file ulib.c
 * @brief Пользовательская библиотека для программ xv6.
 *
 * Содержит реализации стандартных функций работы со строками и памятью
 * (strcpy, strcmp, strlen, memset, strchr, memmove), а также вспомогательные
 * функции: gets (чтение строки из stdin), stat (обёртка для fstat), atoi.
 *
 * Принципы ОС: системные вызовы read/open/fstat/close, работа с файловыми
 * дескрипторами.
 *
 * @see user.h, sysfile.c
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"

/**
 * @brief Копировать строку (включая завершающий нуль-терминатор).
 * @param s буфер назначения
 * @param t исходная строка
 * @return указатель на s
 */
char* strcpy(char *s, const char *t)
{
    char *os = s;
    while ((*s++ = *t++) != 0)
        ;
    return os;
}

/**
 * @brief Сравнить две строки.
 * @param p первая строка
 * @param q вторая строка
 * @return 0 – если строки равны,
 *         положительное число, если p > q,
 *         отрицательное, если p < q
 */
int strcmp(const char *p, const char *q)
{
    while (*p && *p == *q)
        p++, q++;
    return (uchar)*p - (uchar)*q;
}

/**
 * @brief Вычислить длину строки (без учёта нуль-терминатора).
 * @param s строка
 * @return количество символов до '\0'
 */
uint strlen(const char *s)
{
    int n = 0;
    for (; s[n]; n++)
        ;
    return n;
}

/**
 * @brief Заполнить участок памяти заданным байтом.
 * @param dst указатель на начало участка
 * @param c байт-заполнитель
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
 * @brief Найти первое вхождение символа в строке.
 * @param s строка
 * @param c искомый символ
 * @return указатель на первое вхождение символа, или NULL, если не найден
 */
char* strchr(const char *s, char c)
{
    for (; *s; s++)
        if (*s == c)
            return (char*)s;
    return 0;
}

/**
 * @brief Прочитать строку из stdin (с поддержкой backspace не реализована).
 * @param buf буфер для строки
 * @param max максимальное количество символов (включая нуль-терминатор)
 * @return buf
 *
 * @details Читает символы до перевода строки (\\n или \\r) или до заполнения буфера.
 *          Завершает строку нулём. Не обрабатывает backspace.
 */
char* gets(char *buf, int max)
{
    int i, cc;
    char c;

    for (i = 0; i + 1 < max; ) {
        cc = read(0, &c, 1);
        if (cc < 1)
            break;
        buf[i++] = c;
        if (c == '\n' || c == '\r')
            break;
    }
    buf[i] = '\0';
    return buf;
}

/**
 * @brief Получить статус файла (обёртка для open + fstat).
 * @param n имя файла
 * @param st указатель на struct stat
 * @return 0 при успехе, -1 при ошибке
 */
int stat(const char *n, struct stat *st)
{
    int fd = open(n, O_RDONLY);
    if (fd < 0)
        return -1;
    int r = fstat(fd, st);
    close(fd);
    return r;
}

/**
 * @brief Преобразовать строку в целое число.
 * @param s строка (содержит десятичное число)
 * @return целое значение (знак не поддерживается)
 */
int atoi(const char *s)
{
    int n = 0;
    while ('0' <= *s && *s <= '9')
        n = n * 10 + *s++ - '0';
    return n;
}

/**
 * @brief Копирование памяти с учётом перекрытия (аналог memmove).
 * @param vdst указатель на назначение
 * @param vsrc указатель на источник
 * @param n количество байт
 * @return указатель на vdst
 *
 * @details Простая версия, копирующая байт за байтом с начала.
 *          Работает корректно, если области не перекрываются,
 *          но неоптимальна для перекрывающихся областей (в отличие от memmove).
 */
void* memmove(void *vdst, const void *vsrc, int n)
{
    char *dst = vdst;
    const char *src = vsrc;
    while (n-- > 0)
        *dst++ = *src++;
    return vdst;
}