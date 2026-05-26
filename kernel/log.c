/**
 * @file log.c
 * @brief Журналирование (logging) для атомарности операций файловой системы.
 *
 * Реализует простой журнал повторного выполнения (redo log), который позволяет
 * группировать обновления нескольких системных вызовов ФС в одну транзакцию.
 * Журнал фиксируется (commits) только когда нет активных операций ФС.
 *
 * Формат журнала на диске:
 *   заголовочный блок (содержит номера блоков A, B, C...)
 *   блок A
 *   блок B
 *   блок C
 *   ...
 *
 * Системный вызов должен вызывать begin_op() перед началом работы и end_op() после.
 *
 * Принципы ОС: атомарность, устойчивость к сбоям, журналирование.
 *
 * @see bio.c, fs.c
 */

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"

/**
 * @brief Заголовок журнала (на диске и в памяти).
 *
 * Содержит количество блоков в текущей транзакции и их номера.
 */
struct logheader {
    int n;                     // количество блоков в журнале
    int block[LOGSIZE];        // номера дисковых блоков (не блоков журнала)
};

/**
 * @brief Состояние журнала в памяти.
 */
struct log {
    struct spinlock lock;      // спин-блокировка для доступа к журналу
    int start;                 // номер первого блока журнала на диске
    int size;                  // общий размер журнала (в блоках)
    int outstanding;           // количество активных ФС-системных вызовов
    int committing;            // 1 – идёт фиксация (commit), остальные должны ждать
    int dev;                   // устройство, на котором находится журнал
    struct logheader lh;       // копия заголовка журнала в памяти
};

static struct log log;         // глобальное состояние журнала

static void recover_from_log(void);
static void commit(void);

/**
 * @brief Инициализация журнала при монтировании ФС.
 * @param dev номер устройства
 * @param sb суперблок (содержит logstart, nlog)
 */
void initlog(int dev, struct superblock *sb)
{
    if (sizeof(struct logheader) >= BSIZE)
        panic("initlog: too big logheader");

    initlock(&log.lock, "log");
    log.start = sb->logstart;
    log.size = sb->nlog;
    log.dev = dev;
    recover_from_log();   // восстановление после сбоя (если есть незавершённая транзакция)
}

/**
 * @brief Скопировать зафиксированные блоки из журнала на их постоянное место.
 *
 * Вызывается при восстановлении и при фиксации транзакции.
 */
static void install_trans(void)
{
    int tail;
    for (tail = 0; tail < log.lh.n; tail++) {
        struct buf *lbuf = bread(log.dev, log.start + tail + 1); // блок в журнале
        struct buf *dbuf = bread(log.dev, log.lh.block[tail]);   // целевой блок
        memmove(dbuf->data, lbuf->data, BSIZE);
        bwrite(dbuf);               // запись на диск
        bunpin(dbuf);               // уменьшить счётчик закрепления (был увеличен в log_write)
        brelse(lbuf);
        brelse(dbuf);
    }
}

/**
 * @brief Прочитать заголовок журнала с диска в память (log.lh).
 */
static void read_head(void)
{
    struct buf *buf = bread(log.dev, log.start);
    struct logheader *lh = (struct logheader *)(buf->data);
    log.lh.n = lh->n;
    for (int i = 0; i < log.lh.n; i++)
        log.lh.block[i] = lh->block[i];
    brelse(buf);
}

/**
 * @brief Записать заголовок журнала из памяти на диск.
 *
 * Этот момент является точкой фиксации (commit) транзакции.
 */
static void write_head(void)
{
    struct buf *buf = bread(log.dev, log.start);
    struct logheader *hb = (struct logheader *)(buf->data);
    hb->n = log.lh.n;
    for (int i = 0; i < log.lh.n; i++)
        hb->block[i] = log.lh.block[i];
    bwrite(buf);
    brelse(buf);
}

/**
 * @brief Восстановление после сбоя: применить зафиксированную транзакцию и очистить журнал.
 */
static void recover_from_log(void)
{
    read_head();
    install_trans();      // если была зафиксированная транзакция, применить её
    log.lh.n = 0;
    write_head();         // очистить журнал
}

/**
 * @brief Начать операцию файловой системы (вызывается в начале системного вызова).
 *
 * Увеличивает счётчик outstanding. Если журнал почти заполнен, усыпляет процесс.
 */
void begin_op(void)
{
    acquire(&log.lock);
    while (1) {
        if (log.committing) {
            sleep(&log, &log.lock);
        } else if (log.lh.n + (log.outstanding + 1) * MAXOPBLOCKS > LOGSIZE) {
            // недостаточно места в журнале для этой операции
            sleep(&log, &log.lock);
        } else {
            log.outstanding += 1;
            release(&log.lock);
            break;
        }
    }
}

/**
 * @brief Завершить операцию ФС (вызывается в конце системного вызова).
 *
 * Уменьшает счётчик outstanding. Если это была последняя операция,
 * запускает фиксацию (commit) транзакции.
 */
void end_op(void)
{
    int do_commit = 0;

    acquire(&log.lock);
    log.outstanding -= 1;
    if (log.committing)
        panic("log.committing");
    if (log.outstanding == 0) {
        do_commit = 1;
        log.committing = 1;
    } else {
        // Уменьшение outstanding могло освободить место в журнале
        wakeup(&log);
    }
    release(&log.lock);

    if (do_commit) {
        commit();                // фиксация (без удержания блокировки)
        acquire(&log.lock);
        log.committing = 0;
        wakeup(&log);
        release(&log.lock);
    }
}

/**
 * @brief Скопировать изменённые блоки из буферного кэша в журнал.
 */
static void write_log(void)
{
    for (int tail = 0; tail < log.lh.n; tail++) {
        struct buf *to = bread(log.dev, log.start + tail + 1);   // блок в журнале
        struct buf *from = bread(log.dev, log.lh.block[tail]);   // блок из кэша
        memmove(to->data, from->data, BSIZE);
        bwrite(to);
        brelse(from);
        brelse(to);
    }
}

/**
 * @brief Зафиксировать текущую транзакцию.
 *
 * Шаги:
 * 1. write_log() – копирование блоков в журнал
 * 2. write_head() – запись заголовка (точка фиксации)
 * 3. install_trans() – применение изменений на постоянные места
 * 4. write_head() – очистка журнала
 */
static void commit(void)
{
    if (log.lh.n > 0) {
        write_log();
        write_head();       // реальная фиксация
        install_trans();
        log.lh.n = 0;
        write_head();       // очистка журнала
    }
}

/**
 * @brief Заменить обычный вызов bwrite() на логируемую запись.
 *
 * Записывает номер блока в журнал (если его там ещё нет) и увеличивает
 * счётчик закрепления (pin) буфера, чтобы его не вытеснили до коммита.
 *
 * @param b буфер, который был изменён
 */
void log_write(struct buf *b)
{
    if (log.lh.n >= LOGSIZE || log.lh.n >= log.size - 1)
        panic("too big a transaction");
    if (log.outstanding < 1)
        panic("log_write outside of trans");

    acquire(&log.lock);
    int i;
    for (i = 0; i < log.lh.n; i++) {
        if (log.lh.block[i] == b->blockno)   // поглощение дубликата
            break;
    }
    log.lh.block[i] = b->blockno;
    if (i == log.lh.n) {                     // новый блок
        bpin(b);
        log.lh.n++;
    }
    release(&log.lock);
}