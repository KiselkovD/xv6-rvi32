/**
 * @file printf.c
 * @brief Форматированный вывод на консоль и паника.
 *
 * Реализует printf() и panic() для ядра. Поддерживает форматы %d, %x, %p, %s.
 * Включает программную реализацию операций деления для 32-битных чисел,
 * так как в ядре может отсутствовать аппаратный делитель.
 *
 * Принципы ОС: вывод отладочной информации, обработка критических ошибок,
 * блокировки для предотвращения перемешивания вывода.
 *
 * @see console.c
 */

#include <stdarg.h>

#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"
#include "proc.h"

volatile int panicked = 0;   // флаг: 1 – система в состоянии паники (заморожена)

// Блокировка для предотвращения перемешивания вывода от разных CPU
static struct {
    struct spinlock lock;    // спин-блокировка для printf
    int locking;             // 1 – блокировка включена
} pr;

static char digits[] = "0123456789abcdef";   // символы для систем счисления

// ============================================================================
// Программные реализации деления (т.к. в ядре может не быть инструкции div)
// ============================================================================

/**
 * @brief Беззнаковое деление 32-битных чисел (U32 / U32).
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
 * @brief Беззнаковый остаток от деления (U32 % U32).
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
 * @brief Знаковое деление (S32 / S32).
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
 * @brief Знаковый остаток от деления (S32 % S32).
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
// Вспомогательные функции печати
// ============================================================================

/**
 * @brief Вывести целое число в заданной системе счисления.
 * @param xx число
 * @param base основание (10 или 16)
 * @param sign 1 – учитывать знак, 0 – беззнаковое
 */
static void printint(int xx, int base, int sign)
{
    char buf[16];
    int i;
    uint x;

    if (sign && (sign = xx < 0))
        x = -xx;
    else
        x = xx;

    i = 0;
    do {
        buf[i++] = digits[x % base];
    } while ((x /= base) != 0);

    if (sign)
        buf[i++] = '-';

    while (--i >= 0)
        consputc(buf[i]);
}

/**
 * @brief Вывести 32-битный указатель в шестнадцатеричном виде (с префиксом "0x").
 * @param x значение указателя
 */
static void printptr(uint32 x)
{
    consputc('0');
    consputc('x');
    for (int i = 0; i < (sizeof(uint32) * 2); i++, x <<= 4)
        consputc(digits[x >> (sizeof(uint32) * 8 - 4)]);
}

// ============================================================================
// Основные функции printf и panic
// ============================================================================

/**
 * @brief Форматированный вывод на консоль.
 * @param fmt форматная строка (поддерживает %d, %x, %p, %s, %%).
 *
 * @details Блокирует вывод, если pr.locking == 1, чтобы сообщения от разных CPU
 * не перемешивались. При панике вывод всё равно разрешён.
 */
void printf(char *fmt, ...)
{
    va_list ap;
    int i, c, locking;
    char *s;

    locking = pr.locking;
    if (locking)
        acquire(&pr.lock);

    if (fmt == 0)
        panic("null fmt");

    va_start(ap, fmt);
    for (i = 0; (c = fmt[i] & 0xff) != 0; i++) {
        if (c != '%') {
            consputc(c);
            continue;
        }
        c = fmt[++i] & 0xff;
        if (c == 0)
            break;
        switch (c) {
        case 'd':
            printint(va_arg(ap, int), 10, 1);
            break;
        case 'x':
            printint(va_arg(ap, int), 16, 1);
            break;
        case 'p':
            printptr(va_arg(ap, uint32));
            break;
        case 's':
            if ((s = va_arg(ap, char*)) == 0)
                s = "(null)";
            for (; *s; s++)
                consputc(*s);
            break;
        case '%':
            consputc('%');
            break;
        default:
            // Неизвестная последовательность – выводим как есть
            consputc('%');
            consputc(c);
            break;
        }
    }
    va_end(ap);

    if (locking)
        release(&pr.lock);
}

/**
 * @brief Аварийное завершение ядра (паника).
 * @param s сообщение об ошибке
 *
 * @details Выводит сообщение, устанавливает флаг panicked (замораживает вывод
 * на других CPU) и бесконечно зацикливается.
 */
void panic(char *s)
{
    pr.locking = 0;          // отключить блокировку при панике
    printf("panic: ");
    printf(s);
    printf("\n");
    panicked = 1;            // заморозить остальные CPU
    for (;;)                 // бесконечный цикл
        ;
}

/**
 * @brief Инициализация блокировки для printf.
 */
void printfinit(void)
{
    initlock(&pr.lock, "pr");
    pr.locking = 1;
}