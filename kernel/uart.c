/**
 * @file uart.c
 * @brief Драйвер UART 16550a (последовательный порт) для консольного ввода/вывода.
 *
 * Реализует низкоуровневые операции чтения/записи через UART,
 * инициализацию (скорость 38400 бод, 8 бит, без чётности, 1 стоп-бит)
 * и обработку прерываний. Вызовы uartputc() и uartgetc() используются
 * консолью для вывода символов и приёма ввода с клавиатуры.
 *
 * Принципы ОС: драйвер устройства, обработка прерываний, отображение
 * регистров в память (memory-mapped I/O).
 *
 * @see console.c, trap.c
 */

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"

// ============================================================================
// Регистры UART (memory-mapped)
// ============================================================================

/**
 * @brief Макрос доступа к регистру UART по смещению.
 * @param reg смещение регистра
 * @return указатель на volatile unsigned char (для работы с MMIO)
 */
#define Reg(reg) ((volatile unsigned char *)(UART0 + reg))

// Регистры UART (некоторые имеют разный смысл при чтении и записи)
#define RHR 0   // Receive Holding Register (чтение – входные байты)
#define THR 0   // Transmit Holding Register (запись – выходные байты)
#define IER 1   // Interrupt Enable Register
#define FCR 2   // FIFO Control Register (запись)
#define ISR 2   // Interrupt Status Register (чтение)
#define LCR 3   // Line Control Register
#define LSR 5   // Line Status Register

#define ReadReg(reg)   (*(Reg(reg)))   // прочитать регистр
#define WriteReg(reg, v) (*(Reg(reg)) = (v)) // записать регистр

// ============================================================================
// Инициализация UART
// ============================================================================

/**
 * @brief Инициализация UART.
 *
 * Настройки:
 * - отключение прерываний на время настройки
 * - режим установки скорости (LCR.7 = 1)
 * - делитель: 0x03 (младший байт), 0x00 (старший) → 38400 бод
 * - выход из режима установки скорости, 8 бит данных, без чётности
 * - сброс и включение FIFO (FCR = 0x07)
 * - включение прерываний при приёме (IER = 0x01)
 */
void uartinit(void)
{
    // Запретить прерывания во время инициализации
    WriteReg(IER, 0x00);

    // Перейти в режим установки скорости (LCR.7 = 1)
    WriteReg(LCR, 0x80);

    // Делитель частоты: LSB = 0x03, MSB = 0x00 (38400 бод)
    WriteReg(0, 0x03);   // LSB
    WriteReg(1, 0x00);   // MSB

    // Выйти из режима установки скорости, 8 бит, без чётности
    WriteReg(LCR, 0x03);

    // Сбросить и включить FIFO (FCR = 0x07)
    WriteReg(FCR, 0x07);

    // Разрешить прерывания при приёме
    WriteReg(IER, 0x01);
}

// ============================================================================
// Операции ввода/вывода
// ============================================================================

/**
 * @brief Отправить один символ через UART (с ожиданием готовности).
 * @param c символ для отправки (преобразуется в unsigned char)
 *
 * @details Ждёт, пока не установится бит THRE (Transmit Holding Register Empty)
 *          в регистре LSR, затем записывает байт в THR.
 */
void uartputc(int c)
{
    // Ждать, пока передатчик освободится (бит 5 в LSR = 1)
    while ((ReadReg(LSR) & (1 << 5)) == 0)
        ;
    WriteReg(THR, c);
}

/**
 * @brief Прочитать один символ из UART (неблокирующий).
 * @return полученный байт (0..255) или -1, если нет данных
 *
 * @details Проверяет бит DR (Data Ready) в LSR; если установлен,
 *          читает RHR и возвращает байт.
 */
int uartgetc(void)
{
    if (ReadReg(LSR) & 0x01) {
        return ReadReg(RHR);
    } else {
        return -1;
    }
}

/**
 * @brief Обработчик прерываний UART.
 *
 * Вызывается из devintr() (trap.c). Читает все доступные символы
 * и передаёт их в консольный обработчик consoleintr().
 */
void uartintr(void)
{
    while (1) {
        int c = uartgetc();
        if (c == -1)
            break;
        consoleintr(c);
    }
}