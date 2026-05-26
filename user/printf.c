/**
 * @file printf.c (user)
 * @brief Реализация printf и fprintf для пользовательских программ.
 *
 * Поддерживает форматы: %d, %x, %p, %s, %c, %l (64-битное целое).
 * Включает программные реализации деления (__udivsi3, __umodsi3, __divsi3, __modsi3)
 * для архитектур без аппаратного делителя.
 *
 * Принципы ОС: системный вызов write, форматированный вывод.
 *
 * @see user.h, ulib.c
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#include <stdarg.h>

static char digits[] = "0123456789ABCDEF";

// ============================================================================
// Программные реализации деления (для архитектур без mul/div)
// ============================================================================

/**
 * @brief Беззнаковое деление 32-битных чисел.
 * @param a делимое
 * @param b делитель
 * @return частное
 */
unsigned int __udivsi3(unsigned int a, unsigned int b)
{
    if (b == 0) return 0;
    unsigned int q = 0, r = 0;
    for (int i = 31; i >= 0; i--) {
        r <<= 1;
        r |= (a >> i) & 1;
        if (r >= b) {
            r -= b;
            q |= (1U << i);
        }
    }
    return q;
}

/**
 * @brief Беззнаковый остаток от деления.
 * @param a делимое
 * @param b делитель
 * @return остаток
 */
unsigned int __umodsi3(unsigned int a, unsigned int b)
{
    if (b == 0) return 0;
    unsigned int r = 0;
    for (int i = 31; i >= 0; i--) {
        r <<= 1;
        r |= (a >> i) & 1;
        if (r >= b) r -= b;
    }
    return r;
}

/**
 * @brief Знаковое деление 32-битных чисел.
 */
int __divsi3(int a, int b)
{
    if (b == 0) return 0;
    int sign = ((a < 0) ^ (b < 0)) ? -1 : 1;
    unsigned int ua = (a < 0) ? -a : a;
    unsigned int ub = (b < 0) ? -b : b;
    unsigned int q = __udivsi3(ua, ub);
    if (sign == 1) return (int)q;
    else return -((int)q);
}

/**
 * @brief Знаковый остаток от деления.
 */
int __modsi3(int a, int b)
{
    if (b == 0) return 0;
    unsigned int ua = (a < 0) ? -a : a;
    unsigned int ub = (b < 0) ? -b : b;
    unsigned int r = __umodsi3(ua, ub);
    if (a < 0) return -((int)r);
    else return (int)r;
}

// ============================================================================
// Вспомогательные функции вывода
// ============================================================================

/**
 * @brief Вывести один символ в файловый дескриптор.
 * @param fd дескриптор
 * @param c символ
 */
static void putc(int fd, char c)
{
    write(fd, &c, 1);
}

/**
 * @brief Вывести целое число в заданном формате.
 * @param fd дескриптор
 * @param xx число
 * @param base основание (10 или 16)
 * @param sgn 1 – учитывать знак, 0 – беззнаковое
 */
static void printint(int fd, int xx, int base, int sgn)
{
    char buf[16];
    int i, neg;
    uint x;

    neg = 0;
    if (sgn && xx < 0) {
        neg = 1;
        x = -xx;
    } else {
        x = xx;
    }

    i = 0;
    do {
        buf[i++] = digits[x % base];
    } while ((x /= base) != 0);
    if (neg)
        buf[i++] = '-';

    while (--i >= 0)
        putc(fd, buf[i]);
}

/**
 * @brief Вывести 64-битный указатель в шестнадцатеричном виде.
 * @param fd дескриптор
 * @param x значение (64 бита)
 */
static void printptr(int fd, uint64 x)
{
    putc(fd, '0');
    putc(fd, 'x');
    for (int i = 0; i < (sizeof(uint64) * 2); i++, x <<= 4)
        putc(fd, digits[x >> (sizeof(uint64) * 8 - 4)]);
}

// ============================================================================
// Основные функции форматирования
// ============================================================================

/**
 * @brief Форматированный вывод в файловый дескриптор (внутренняя версия).
 * @param fd дескриптор
 * @param fmt форматная строка
 * @param ap список аргументов
 *
 * @details Поддерживаемые форматы:
 *          - %d – знаковое int
 *          - %l – беззнаковое long long (uint64)
 *          - %x – шестнадцатеричное int
 *          - %p – указатель (64 бита с префиксом 0x)
 *          - %s – строка
 *          - %c – символ
 *          - %% – символ процента
 */
void vprintf(int fd, const char *fmt, va_list ap)
{
    char *s;
    int c, i, state;

    state = 0;
    for (i = 0; fmt[i]; i++) {
        c = fmt[i] & 0xff;
        if (state == 0) {
            if (c == '%') {
                state = '%';
            } else {
                putc(fd, c);
            }
        } else if (state == '%') {
            if (c == 'd') {
                printint(fd, va_arg(ap, int), 10, 1);
            } else if (c == 'l') {
                printint(fd, va_arg(ap, uint64), 10, 0);
            } else if (c == 'x') {
                printint(fd, va_arg(ap, int), 16, 0);
            } else if (c == 'p') {
                printptr(fd, va_arg(ap, uint64));
            } else if (c == 's') {
                s = va_arg(ap, char*);
                if (s == 0)
                    s = "(null)";
                while (*s != 0) {
                    putc(fd, *s);
                    s++;
                }
            } else if (c == 'c') {
                putc(fd, va_arg(ap, uint));
            } else if (c == '%') {
                putc(fd, c);
            } else {
                // Неизвестная последовательность – вывести как есть
                putc(fd, '%');
                putc(fd, c);
            }
            state = 0;
        }
    }
}

/**
 * @brief Форматированный вывод в файловый дескриптор.
 * @param fd дескриптор
 * @param fmt форматная строка
 * @param ... аргументы
 */
void fprintf(int fd, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fd, fmt, ap);
}

/**
 * @brief Форматированный вывод в stdout (дескриптор 1).
 * @param fmt форматная строка
 * @param ... аргументы
 */
void printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(1, fmt, ap);
}