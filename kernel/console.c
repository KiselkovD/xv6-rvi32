/**
 * @file console.c
 * @brief Консольный ввод/вывод через UART.
 *
 * Реализует линейный ввод с клавиатуры (uart) и вывод на экран.
 * Поддерживает спецсимволы: backspace, kill line, конец файла (^D),
 * а также ^P для вывода списка процессов.
 *
 * Принципы ОС: унификация ввода-вывода (консоль как устройство),
 * обработка прерываний, буферизация ввода.
 *
 * @see uart.c, trap.c, proc.c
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

#define BACKSPACE 0x100
#define C(x) ((x)-'@')  // Control-x: преобразует 'A' -> 1, 'B' -> 2 и т.д.

/**
 * @brief Отправить один символ на консоль (через UART).
 *
 * В случае паники (panicked==1) бесконечно зацикливается.
 * Для BACKSPACE выводит три символа: \b, пробел, \b (затирание).
 *
 * @param c символ для вывода (0..255 или BACKSPACE)
 */
void consputc(int c)
{
    extern volatile int panicked; // из printf.c

    if (panicked) {
        for (;;)
            ; // заморозка при панике
    }

    if (c == BACKSPACE) {
        // если пользователь нажал backspace, затираем символ пробелом
        uartputc('\b'); uartputc(' '); uartputc('\b');
    } else {
        uartputc(c);
    }
}

// Буфер ввода консоли (кольцевой)
struct {
    struct spinlock lock;      // защита буфера
#define INPUT_BUF 128
    char buf[INPUT_BUF];       // кольцевой буфер символов
    uint r;                    // индекс чтения (куда читает consoleread)
    uint w;                    // индекс записи (куда пишет consoleintr)
    uint e;                    // индекс редактирования (для backspace)
} cons;

/**
 * @brief Системный вызов write() для консоли.
 *
 * Копирует n байт из пользовательского адреса src в консоль.
 *
 * @param user_src 1, если src - пользовательский адрес, иначе 0 (ядро)
 * @param src начальный адрес данных
 * @param n количество байт
 * @return количество записанных байт (или -1 при ошибке)
 */
int consolewrite(int user_src, uint32 src, int n)
{
    int i;

    acquire(&cons.lock);
    for (i = 0; i < n; i++) {
        char c;
        // копируем один байт из пользовательского пространства
        if (either_copyin(&c, user_src, src + i, 1) == -1)
            break;
        consputc(c);
    }
    release(&cons.lock);

    return n;
}

/**
 * @brief Системный вызов read() для консоли.
 *
 * Читает строку из консольного буфера (блокируется, пока нет полной строки).
 * Завершается при '\\n' или ^D (конец файла).
 *
 * @param user_dst 1, если dst - пользовательский адрес, иначе 0
 * @param dst куда скопировать данные
 * @param n максимальное количество байт для чтения
 * @return количество реально прочитанных байт (или -1 при ошибке)
 */
int consoleread(int user_dst, uint32 dst, int n)
{
    uint target;
    int c;
    char cbuf;

    target = n;
    acquire(&cons.lock);
    while (n > 0) {
        // ждём, пока в буфере появится хоть один символ
        while (cons.r == cons.w) {
            if (myproc()->killed) {
                release(&cons.lock);
                return -1;
            }
            sleep(&cons.r, &cons.lock); // уснуть до появления данных
        }

        c = cons.buf[cons.r++ % INPUT_BUF];

        if (c == C('D')) {  // ^D — конец файла
            if (n < target) {
                // сохраняем ^D для следующего вызова, чтобы вернуть 0 байт
                cons.r--;
            }
            break;
        }

        // копируем байт пользователю
        cbuf = c;
        if (either_copyout(user_dst, dst, &cbuf, 1) == -1)
            break;

        dst++;
        --n;

        if (c == '\n') {
            // достигли конца строки — возвращаем
            break;
        }
    }
    release(&cons.lock);

    return target - n;
}

/**
 * @brief Обработчик прерывания от UART.
 *
 * Вызывается из uartintr(). Принимает символ, обрабатывает
 * backspace, kill line, ^P (список процессов), и складывает
 * в буфер. Пробуждает consoleread(), если набрана целая строка.
 *
 * @param c полученный символ (0..255)
 */
void consoleintr(int c)
{
    acquire(&cons.lock);

    switch (c) {
    case C('P'):  // ^P — вывести список процессов
        procdump();
        break;
    case C('U'):  // ^U — убить строку (очистить текущую строку ввода)
        while (cons.e != cons.w &&
               cons.buf[(cons.e - 1) % INPUT_BUF] != '\n') {
            cons.e--;
            consputc(BACKSPACE);
        }
        break;
    case C('H'): // Backspace (ASCII 8)
    case '\x7f': // Delete (ASCII 127)
        if (cons.e != cons.w) {
            cons.e--;
            consputc(BACKSPACE);
        }
        break;
    default:
        if (c != 0 && cons.e - cons.r < INPUT_BUF) {
            c = (c == '\r') ? '\n' : c;  // преобразуем CR в LF

            // эхо назад пользователю
            consputc(c);

            // сохраняем в буфер
            cons.buf[cons.e++ % INPUT_BUF] = c;

            if (c == '\n' || c == C('D') || cons.e == cons.r + INPUT_BUF) {
                // достигли конца строки, ^D или буфер переполнился
                cons.w = cons.e;
                wakeup(&cons.r); // пробуждаем читателя
            }
        }
        break;
    }

    release(&cons.lock);
}

/**
 * @brief Инициализация консоли.
 *
 * Настраивает блокировку, инициализирует UART,
 * и регистрирует функции read/write в таблице устройств.
 */
void consoleinit(void)
{
    initlock(&cons.lock, "cons");

    uartinit();

    // подключаем системные вызовы к функциям консоли
    devsw[CONSOLE].read = consoleread;
    devsw[CONSOLE].write = consolewrite;
}