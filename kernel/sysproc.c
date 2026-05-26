/**
 * @file sysproc.c
 * @brief Системные вызовы, связанные с управлением процессами.
 *
 * Реализует системные вызовы: exit, fork, wait, getpid, kill, sbrk, sleep, uptime.
 * Эти вызовы работают с процессами, памятью и временем.
 *
 * Принципы ОС: системные вызовы как интерфейс к ядру, управление процессами,
 * выделение памяти (sbrk), синхронизация (sleep).
 *
 * @see proc.c, syscall.c
 */

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "date.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"

/**
 * @brief Системный вызов exit – завершить текущий процесс.
 * @return не возвращается (всегда завершает процесс)
 */
uint32 sys_exit(void)
{
    int n;
    if (argint(0, &n) < 0)
        return -1;
    exit(n);
    return 0;  // недостижимо
}

/**
 * @brief Системный вызов getpid – получить PID текущего процесса.
 * @return PID
 */
uint32 sys_getpid(void)
{
    return myproc()->pid;
}

/**
 * @brief Системный вызов fork – создать копию текущего процесса.
 * @return в родителе – PID ребёнка, в ребёнке – 0, -1 при ошибке
 */
uint32 sys_fork(void)
{
    return fork();
}

/**
 * @brief Системный вызов wait – ожидать завершения дочернего процесса.
 * @param p пользовательский адрес для сохранения статуса выхода
 * @return PID завершившегося процесса или -1
 */
uint32 sys_wait(void)
{
    uint32 p;
    if (argaddr(0, &p) < 0)
        return -1;
    return wait(p);
}

/**
 * @brief Системный вызов sbrk – увеличить или уменьшить память процесса.
 * @param n количество байт (положительное – увеличить, отрицательное – уменьшить)
 * @return старый размер памяти (до изменения) или -1 при ошибке
 */
uint32 sys_sbrk(void)
{
    int n;
    if (argint(0, &n) < 0)
        return -1;
    int addr = myproc()->sz;
    if (growproc(n) < 0)
        return -1;
    return addr;
}

/**
 * @brief Системный вызов sleep – усыпить процесс на n тиков таймера.
 * @param n количество тиков (около 1/10 секунды каждый)
 * @return 0 при успехе, -1 если процесс был убит во время сна
 */
uint32 sys_sleep(void)
{
    int n;
    if (argint(0, &n) < 0)
        return -1;

    acquire(&tickslock);
    uint ticks0 = ticks;
    while (ticks - ticks0 < n) {
        if (myproc()->killed) {
            release(&tickslock);
            return -1;
        }
        sleep(&ticks, &tickslock);
    }
    release(&tickslock);
    return 0;
}

/**
 * @brief Системный вызов kill – послать сигнал завершения процессу.
 * @param pid идентификатор процесса
 * @return 0 при успехе, -1 если процесс не найден
 */
uint32 sys_kill(void)
{
    int pid;
    if (argint(0, &pid) < 0)
        return -1;
    return kill(pid);
}

/**
 * @brief Системный вызов uptime – количество тиков таймера с момента загрузки.
 * @return значение счётчика ticks
 */
uint32 sys_uptime(void)
{
    uint xticks;
    acquire(&tickslock);
    xticks = ticks;
    release(&tickslock);
    return xticks;
}