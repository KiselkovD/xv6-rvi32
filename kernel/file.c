/**
 * @file file.c
 * @brief Поддержка системных вызовов, работающих с файловыми дескрипторами.
 *
 * Реализует таблицу открытых файлов (ftable), функции выделения,
 * дублирования, закрытия файлов, а также чтение и запись через
 * файловые дескрипторы с поддержкой пайпов, устройств и обычных inode.
 *
 * Принципы ОС: унификация ввода-вывода (всё через файловые дескрипторы),
 * счётчик ссылок на файлы, атомарность операций с inode (журнал).
 *
 * @see file.h, pipe.c, fs.c, sysfile.c
 */

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "fs.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "file.h"
#include "stat.h"
#include "proc.h"

// Таблица драйверов устройств (консоль и т.д.)
struct devsw devsw[NDEV];

// Таблица открытых файлов
struct {
    struct spinlock lock;   // защищает таблицу
    struct file file[NFILE];// массив файловых структур
} ftable;

/**
 * @brief Инициализация таблицы файлов.
 */
void fileinit(void)
{
    initlock(&ftable.lock, "ftable");
}

/**
 * @brief Выделить новый файловый дескриптор (структуру file).
 * @return указатель на file или 0, если нет свободных
 */
struct file* filealloc(void)
{
    struct file *f;

    acquire(&ftable.lock);
    for (f = ftable.file; f < ftable.file + NFILE; f++) {
        if (f->ref == 0) {
            f->ref = 1;
            release(&ftable.lock);
            return f;
        }
    }
    release(&ftable.lock);
    return 0;
}

/**
 * @brief Увеличить счётчик ссылок на файл (при dup или fork).
 * @param f файл
 * @return тот же файл (для удобства)
 */
struct file* filedup(struct file *f)
{
    acquire(&ftable.lock);
    if (f->ref < 1)
        panic("filedup");
    f->ref++;
    release(&ftable.lock);
    return f;
}

/**
 * @brief Закрыть файл (уменьшить счётчик, при 0 – освободить ресурсы).
 * @param f файл
 */
void fileclose(struct file *f)
{
    struct file ff;

    acquire(&ftable.lock);
    if (f->ref < 1)
        panic("fileclose");
    if (--f->ref > 0) {
        release(&ftable.lock);
        return;
    }
    ff = *f;            // скопируем, чтобы работать вне блокировки
    f->ref = 0;
    f->type = FD_NONE;
    release(&ftable.lock);

    if (ff.type == FD_PIPE) {
        pipeclose(ff.pipe, ff.writable);
    } else if (ff.type == FD_INODE || ff.type == FD_DEVICE) {
        begin_op();
        iput(ff.ip);    // уменьшаем счётчик inode
        end_op();
    }
}

/**
 * @brief Получить метаданные файла (stat) и скопировать пользователю.
 * @param f файл
 * @param addr пользовательский адрес, куда записать struct stat
 * @return 0 при успехе, -1 при ошибке
 */
int filestat(struct file *f, uint32 addr)
{
    struct proc *p = myproc();
    struct stat st;

    if (f->type == FD_INODE || f->type == FD_DEVICE) {
        ilock(f->ip);
        stati(f->ip, &st);
        iunlock(f->ip);
        if (copyout(p->pagetable, addr, (char *) &st, sizeof(st)) < 0)
            return -1;
        return 0;
    }
    return -1;
}

/**
 * @brief Прочитать из файла в пользовательский буфер.
 * @param f файл
 * @param addr пользовательский виртуальный адрес назначения
 * @param n количество байт
 * @return число прочитанных байт или -1
 */
int fileread(struct file *f, uint32 addr, int n)
{
    int r = 0;

    if (f->readable == 0)
        return -1;

    if (f->type == FD_PIPE) {
        r = piperead(f->pipe, addr, n);
    } else if (f->type == FD_DEVICE) {
        if (f->major < 0 || f->major >= NDEV || !devsw[f->major].read)
            return -1;
        r = devsw[f->major].read(1, addr, n);
    } else if (f->type == FD_INODE) {
        ilock(f->ip);
        if ((r = readi(f->ip, 1, addr, f->off, n)) > 0)
            f->off += r;
        iunlock(f->ip);
    } else {
        panic("fileread");
    }
    return r;
}

/**
 * @brief Записать в файл из пользовательского буфера.
 * @param f файл
 * @param addr пользовательский виртуальный адрес источника
 * @param n количество байт
 * @return число записанных байт или -1
 *
 * Для inode запись разбивается на части, чтобы не превысить
 * максимальный размер транзакции журнала (MAXOPBLOCKS).
 */
int filewrite(struct file *f, uint32 addr, int n)
{
    int r, ret = 0;

    if (f->writable == 0)
        return -1;

    if (f->type == FD_PIPE) {
        ret = pipewrite(f->pipe, addr, n);
    } else if (f->type == FD_DEVICE) {
        if (f->major < 0 || f->major >= NDEV || !devsw[f->major].write)
            return -1;
        ret = devsw[f->major].write(1, addr, n);
    } else if (f->type == FD_INODE) {
        // Максимальное количество байт за одну транзакцию,
        // с учётом inode, косвенного блока, битовой карты и выравнивания.
        int max = ((MAXOPBLOCKS - 1 - 1 - 2) / 2) * BSIZE;
        int i = 0;
        while (i < n) {
            int n1 = n - i;
            if (n1 > max)
                n1 = max;

            begin_op();
            ilock(f->ip);
            if ((r = writei(f->ip, 1, addr + i, f->off, n1)) > 0)
                f->off += r;
            iunlock(f->ip);
            end_op();

            if (r < 0)
                break;
            if (r != n1)
                panic("short filewrite");
            i += r;
        }
        ret = (i == n ? n : -1);
    } else {
        panic("filewrite");
    }
    return ret;
}