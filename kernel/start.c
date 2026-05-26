/**
 * @file start.c
 * @brief Начальная инициализация процессора в машинном режиме (machine mode).
 *
 * Вызывается из entry.S после установки минимального стека. Настраивает
 * переход в режим супервизора, отключает страничную адресацию, делегирует
 * прерывания и исключения в супервизор, инициализирует таймер и переходит
 * к функции main().
 *
 * Принципы ОС: инициализация аппаратуры, переключение привилегированных режимов,
 * настройка таймера, многопроцессорность.
 *
 * @see entry.S, main.c, kernelvec.S, trap.c
 */

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"

void main(void);          // основная функция ядра (в main.c)
void timerinit(void);     // инициализация таймера (локальная)

// Стек для каждого процессорного ядра (hart), выровнен на 16 байт.
// Определён в entry.S как extern.
__attribute__((aligned(16))) char stack0[4096 * NCPU];

// Область scratch для обработчика таймерных прерываний (по одной на CPU).
uint32 mscratch0[NCPU * 32];

// Обработчик таймерных прерываний в машинном режиме (из kernelvec.S).
extern void timervec(void);

/**
 * @brief Точка входа в ядро из машинного режима (machine mode).
 *
 * Вызывается из _entry (entry.S) после настройки стека.
 * Настраивает mstatus для перехода в режим супервизора,
 * устанавливает mepc = main, отключает страничную адресацию,
 * делегирует все прерывания/исключения в супервизор,
 * инициализирует таймер, сохраняет hartid в tp и выполняет mret.
 *
 * @details mret переключит процессор в режим супервизора и начнёт выполнение main().
 */
void start(void)
{
    // Установить MPP (Previous Privilege Mode) в Supervisor
    unsigned long x = r_mstatus();
    x &= ~MSTATUS_MPP_MASK;   // очистить биты MPP
    x |= MSTATUS_MPP_S;       // установить режим супервизора
    w_mstatus(x);

    // Установить mepc (Machine Exception PC) на main – адрес возврата после mret
    w_mepc((uint32)main);

    // Пока отключить страничную адресацию
    w_satp(0);

    // Делегировать все прерывания и исключения в режим супервизора
    w_medeleg(0xffff);   // все исключения
    w_mideleg(0xffff);   // все прерывания

    // Настроить таймер для генерации прерываний
    timerinit();

    // Сохранить номер текущего ядра (hartid) в регистр tp,
    // чтобы функция cpuid() могла его прочитать
    int id = r_mhartid();
    w_tp(id);

    // Переключиться в режим супервизора и перейти к main()
    asm volatile("mret");
}

/**
 * @brief Инициализация таймера CLINT для генерации периодических прерываний.
 *
 * Для каждого ядра (hart) настраивается отдельный таймер: записывается
 * текущее значение mtime + interval в mtimecmp, подготавливается scratch-область
 * для обработчика timervec, устанавливается mtvec на timervec и разрешаются
 * машинные прерывания (MIE) и таймерные прерывания (MTIE).
 *
 * @details Интервал выбран 1 000 000 циклов, что примерно соответствует
 *          1/10 секунды в QEMU. Прерывания обрабатываются в timervec (kernelvec.S),
 *          который затем генерирует программное прерывание супервизора.
 */
void timerinit(void)
{
    int id = r_mhartid();                // номер текущего процессорного ядра

    // Запросить первое таймерное прерывание через interval циклов
    uint32 interval = 1000000;           // около 1/10 секунды в QEMU
    *(uint64*)CLINT_MTIMECMP(id) = *(uint64*)CLINT_MTIME + interval;

    // Подготовить область scratch для timervec:
    // scratch[4] = адрес MTIMECMP
    // scratch[5] = интервал
    uint32 *scratch = &mscratch0[32 * id];
    scratch[4] = CLINT_MTIMECMP(id);
    scratch[5] = interval;
    w_mscratch((uint32)scratch);

    // Установить вектор машинных прерываний на timervec
    w_mtvec((uint32)timervec);

    // Включить глобальные машинные прерывания
    w_mstatus(r_mstatus() | MSTATUS_MIE);

    // Включить таймерные прерывания в машинном режиме
    w_mie(r_mie() | MIE_MTIE);
}