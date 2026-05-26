/**
 * @file pipe.c
 * @brief Каналы (pipe) для межпроцессного взаимодействия.
 *
 * Реализует однонаправленный канал передачи данных между процессами.
 * Данные записываются в кольцевой буфер (PIPESIZE = 512) и читаются из него.
 * Использует блокировки sleep/wakeup для синхронизации.
 *
 * Принципы ОС: IPC (межпроцессное взаимодействие), кольцевой буфер,
 * синхронизация через sleep/wakeup, файловые дескрипторы.
 *
 * @see file.c, sysfile.c, proc.c
 */

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"

#define PIPESIZE 512   // размер кольцевого буфера канала (в байтах)

/**
 * @brief Структура канала (pipe).
 */
struct pipe {
    struct spinlock lock;   // блокировка для доступа к каналу
    char data[PIPESIZE];    // кольцевой буфер данных
    uint nread;             // количество прочитанных байт (индекс чтения)
    uint nwrite;            // количество записанных байт (индекс записи)
    int readopen;           // 1, если читающий конец ещё открыт
    int writeopen;          // 1, если пишущий конец ещё открыт
};

/**
 * @brief Создать новый канал и вернуть два файловых дескриптора.
 * @param f0 выходной указатель на файл для чтения
 * @param f1 выходной указатель на файл для записи
 * @return 0 при успехе, -1 при ошибке
 */
int pipealloc(struct file **f0, struct file **f1)
{
    struct pipe *pi;

    pi = 0;
    *f0 = *f1 = 0;
    if ((*f0 = filealloc()) == 0 || (*f1 = filealloc()) == 0)
        goto bad;
    if ((pi = (struct pipe*)kalloc()) == 0)
        goto bad;
    pi->readopen = 1;
    pi->writeopen = 1;
    pi->nwrite = 0;
    pi->nread = 0;
    initlock(&pi->lock, "pipe");
    (*f0)->type = FD_PIPE;
    (*f0)->readable = 1;
    (*f0)->writable = 0;
    (*f0)->pipe = pi;
    (*f1)->type = FD_PIPE;
    (*f1)->readable = 0;
    (*f1)->writable = 1;
    (*f1)->pipe = pi;
    return 0;

bad:
    if (pi)
        kfree((char*)pi);
    if (*f0)
        fileclose(*f0);
    if (*f1)
        fileclose(*f1);
    return -1;
}

/**
 * @brief Закрыть один конец канала.
 * @param pi структура канала
 * @param writable 1 – закрывается пишущий конец, 0 – читающий
 */
void pipeclose(struct pipe *pi, int writable)
{
    acquire(&pi->lock);
    if (writable) {
        pi->writeopen = 0;
        wakeup(&pi->nread);     // разбудить читателей, ожидающих данные
    } else {
        pi->readopen = 0;
        wakeup(&pi->nwrite);    // разбудить писателей, ожидающих места
    }
    if (pi->readopen == 0 && pi->writeopen == 0) {
        release(&pi->lock);
        kfree((char*)pi);       // оба конца закрыты – удаляем канал
    } else {
        release(&pi->lock);
    }
}

/**
 * @brief Записать данные в канал.
 * @param pi канал
 * @param addr пользовательский адрес источника данных
 * @param n количество байт
 * @return количество записанных байт или -1 при ошибке
 */
int pipewrite(struct pipe *pi, uint32 addr, int n)
{
    int i;
    char ch;
    struct proc *pr = myproc();

    acquire(&pi->lock);
    for (i = 0; i < n; i++) {
        // Если буфер заполнен, ждём освобождения места
        while (pi->nwrite == pi->nread + PIPESIZE) {
            if (pi->readopen == 0 || myproc()->killed) {
                release(&pi->lock);
                return -1;
            }
            wakeup(&pi->nread);          // разбудить читателей
            sleep(&pi->nwrite, &pi->lock); // уснуть до освобождения места
        }
        if (copyin(pr->pagetable, &ch, addr + i, 1) == -1)
            break;
        pi->data[pi->nwrite++ % PIPESIZE] = ch;
    }
    wakeup(&pi->nread);   // разбудить читателей (появились данные)
    release(&pi->lock);
    return n;
}

/**
 * @brief Прочитать данные из канала.
 * @param pi канал
 * @param addr пользовательский адрес назначения
 * @param n максимальное количество байт для чтения
 * @return количество реально прочитанных байт
 */
int piperead(struct pipe *pi, uint32 addr, int n)
{
    int i;
    struct proc *pr = myproc();
    char ch;

    acquire(&pi->lock);
    // Если нет данных и писатель ещё открыт – ждём
    while (pi->nread == pi->nwrite && pi->writeopen) {
        if (myproc()->killed) {
            release(&pi->lock);
            return -1;
        }
        sleep(&pi->nread, &pi->lock);   // уснуть до появления данных
    }
    for (i = 0; i < n; i++) {
        if (pi->nread == pi->nwrite)
            break;
        ch = pi->data[pi->nread++ % PIPESIZE];
        if (copyout(pr->pagetable, addr + i, &ch, 1) == -1)
            break;
    }
    wakeup(&pi->nwrite);   // разбудить писателей (освободилось место)
    release(&pi->lock);
    return i;
}