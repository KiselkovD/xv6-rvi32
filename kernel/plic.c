/**
 * @file plic.c
 * @brief Драйвер контроллера прерываний PLIC (Platform Level Interrupt Controller).
 *
 * PLIC собирает внешние прерывания от устройств (UART и др.) и направляет их
 * выбранному процессорному ядру (hart) в режиме супервизора.
 *
 * Принципы ОС: обработка прерываний, перенаправление прерываний, инициализация устройств.
 *
 * @see memlayout.h, trap.c, uart.c
 */

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"

/**
 * @brief Инициализация PLIC (глобальная, выполняется на первом ядре).
 *
 * Устанавливает ненулевые приоритеты для нужных прерываний (иначе они отключены).
 */
void plicinit(void)
{
    // Установить приоритет прерывания UART в 1 (ненулевое значение включает прерывание)
    *(uint32*)(PLIC + UART0_IRQ * 4) = 1;
}

/**
 * @brief Инициализация PLIC для текущего процессорного ядра (hart).
 *
 * Разрешает прерывания от UART для данного ядра в режиме супервизора
 * и устанавливает порог приоритета в 0 (принимать все прерывания).
 */
void plicinithart(void)
{
    int hart = cpuid();

    // Установить бит разрешения прерывания UART для этого hart (S-mode enable)
    *(uint32*)PLIC_SENABLE(hart) = (1 << UART0_IRQ);

    // Установить порог приоритета для S-mode в 0 (принимать любые приоритеты)
    *(uint32*)PLIC_SPRIORITY(hart) = 0;
}

/**
 * @brief Получить битовую маску ожидающих прерываний.
 * @return битовая маска (бит N соответствует прерыванию N)
 */
uint32 plic_pending(void)
{
    // В 32-битной версии достаточно одного слова (адрес PLIC_PENDING)
    uint32 mask = *(uint32*)PLIC_PENDING;
    return mask;
}

/**
 * @brief Запросить у PLIC номер прерывания, которое нужно обслужить.
 * @return номер прерывания (например, UART0_IRQ = 10) или -1, если нет ожидающих
 */
int plic_claim(void)
{
    int hart = cpuid();
    // Чтение регистра SCLAIM возвращает номер прерывания и автоматически его маскирует
    int irq = *(uint32*)PLIC_SCLAIM(hart);
    return irq;
}

/**
 * @brief Сообщить PLIC, что прерывание обработано.
 * @param irq номер завершённого прерывания
 */
void plic_complete(int irq)
{
    int hart = cpuid();
    // Запись в тот же регистр SCLAIM подтверждает завершение
    *(uint32*)PLIC_SCLAIM(hart) = irq;
}