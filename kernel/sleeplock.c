/**
 * @file sleeplock.c
 * @brief Блокировки с засыпанием (sleep locks) для долгих операций.
 *
 * В отличие от спин-блокировок, если ресурс занят, процесс не крутится в цикле,
 * а переходит в состояние SLEEPING, отдавая процессор. Используется, например,
 * для доступа к inode или буферам, где ожидание может быть длительным.
 *
 * Принципы ОС: синхронизация, блокировки с засыпанием, предотвращение busy-wait.
 *
 * @see spinlock.c, proc.c
 */

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "sleeplock.h"

/**
 * @brief Инициализировать sleep-блокировку.
 * @param lk указатель на блокировку
 * @param name имя блокировки (для отладки)
 */
void initsleeplock(struct sleeplock *lk, char *name)
{
    initlock(&lk->lk, "sleep lock");   // инициализация внутренней спин-блокировки
    lk->name = name;
    lk->locked = 0;                    // начальное состояние – свободна
    lk->pid = 0;                       // никем не удерживается
}

/**
 * @brief Захватить sleep-блокировку (усыпить процесс, если уже занята).
 * @param lk блокировка
 *
 * @details Сначала захватывает внутреннюю спин-блокировку, затем, если
 *          lk->locked != 0, вызывает sleep() на этой же блокировке (процесс
 *          засыпает и отпускает спин-блокировку). После пробуждения повторяет
 *          проверку. Когда удаётся захватить, устанавливает locked=1 и pid.
 */
void acquiresleep(struct sleeplock *lk)
{
    acquire(&lk->lk);                     // захват внутренней спин-блокировки
    while (lk->locked) {                  // пока блокировка занята другим
        sleep(lk, &lk->lk);               // уснуть на адресе lk (освобождая lk->lk)
    }
    lk->locked = 1;                       // захватываем
    lk->pid = myproc()->pid;              // запоминаем PID владельца
    release(&lk->lk);                     // отпускаем внутреннюю спин-блокировку
}

/**
 * @brief Освободить sleep-блокировку и разбудить ожидающие процессы.
 * @param lk блокировка
 */
void releasesleep(struct sleeplock *lk)
{
    acquire(&lk->lk);                     // захватить спин-блокировку
    lk->locked = 0;                       // освободить
    lk->pid = 0;
    wakeup(lk);                           // разбудить всех, кто спит на этом lk
    release(&lk->lk);                     // отпустить спин-блокировку
}

/**
 * @brief Проверить, удерживает ли текущий процесс данную sleep-блокировку.
 * @param lk блокировка
 * @return 1 – если текущий процесс является владельцем, иначе 0
 */
int holdingsleep(struct sleeplock *lk)
{
    int r;
    acquire(&lk->lk);                     // захватить для безопасного чтения
    r = lk->locked && (lk->pid == myproc()->pid);
    release(&lk->lk);
    return r;
}