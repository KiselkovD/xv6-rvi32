/**
 * @file bio.c
 * @brief Буферный кэш дисковых блоков (Buffer Cache).
 *
 * Реализует кэширование блоков диска в оперативной памяти.
 * Кэш представляет собой двусвязный список структур buf.
 * Алгоритм вытеснения – LRU (Least Recently Used): головной элемент
 * (head.next) – самый свежий, хвост (head.prev) – самый старый.
 *
 * Интерфейс:
 * - bread()  – получить буфер с данными блока (блокирует)
 * - bwrite() – записать изменённый буфер на диск
 * - brelse() – освободить буфер (перемещает в голову списка)
 *
 * Принципы ОС: кэширование, синхронизация (sleeplock на буфер,
 * спин-блокировка на весь кэш), повторное использование буферов.
 *
 * @see buf.h, ramdisk.c, fs.c
 */

#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "buf.h"

// Глобальная структура буферного кэша
struct {
    struct spinlock lock;          // защищает весь кэш (список, refcnt)
    struct buf buf[NBUF];          // массив буферов (статический)

    // Двусвязный список всех буферов (через prev/next).
    // head.next – самый недавно использованный (MRU)
    // head.prev – самый старый (LRU)
    struct buf head;
} bcache;

/**
 * @brief Инициализация буферного кэша.
 *
 * Создаёт двусвязный кольцевой список из всех буферов.
 * Инициализирует спин-блокировку кэша и sleep-блокировки каждого буфера.
 */
void binit(void)
{
    struct buf *b;

    initlock(&bcache.lock, "bcache");

    // Делаем список пустым: голова ссылается сама на себя
    bcache.head.prev = &bcache.head;
    bcache.head.next = &bcache.head;

    for (b = bcache.buf; b < bcache.buf + NBUF; b++) {
        // Вставляем новый буфер в начало списка (после головы)
        b->next = bcache.head.next;
        b->prev = &bcache.head;

        initsleeplock(&b->lock, "buffer");  // sleep-блокировка для буфера

        // Переподвязываем соседей
        bcache.head.next->prev = b;
        bcache.head.next = b;
    }
}

/**
 * @brief Найти или выделить буфер для указанного блока.
 *
 * Сначала ищет блок в кэше. Если найден, увеличивает refcnt и возвращает его.
 * Если не найден, выбирает самый старый неиспользуемый буфер (refcnt == 0)
 * и переиспользует его для нового блока.
 *
 * @param dev   номер устройства
 * @param blockno номер блока на устройстве
 * @return указатель на заблокированный (sleep-блокировка) буфер
 * @note Возвращает буфер уже захваченным через acquiresleep().
 *       Вызывающий должен потом вызвать brelse().
 */
static struct buf *
bget(uint dev, uint blockno)
{
    struct buf *b;

    acquire(&bcache.lock);   // захватываем кэш

    // 1. Поиск уже закэшированного блока
    for (b = bcache.head.next; b != &bcache.head; b = b->next) {
        if (b->dev == dev && b->blockno == blockno) {
            b->refcnt++;
            release(&bcache.lock);
            acquiresleep(&b->lock);   // ждём, пока буфер не освободится
            return b;
        }
    }

    // 2. Не найден – идём с конца (самые старые) в поисках свободного
    for (b = bcache.head.prev; b != &bcache.head; b = b->prev) {
        if (b->refcnt == 0) {
            b->dev = dev;
            b->blockno = blockno;
            b->valid = 0;          // данные ещё не прочитаны с диска
            b->refcnt = 1;
            release(&bcache.lock);
            acquiresleep(&b->lock);
            return b;
        }
    }
    panic("bget: no buffers");    // нет свободных буферов (невозможно)
}

/**
 * @brief Прочитать блок с диска в буфер.
 *
 * Вызывает bget() для получения буфера. Если данные ещё не валидны
 * (b->valid == 0), читает блок с диска через ramdisk_rw().
 *
 * @param dev      номер устройства
 * @param blockno  номер блока
 * @return указатель на заблокированный буфер с валидными данными
 */
struct buf *
bread(uint dev, uint blockno)
{
    struct buf *b;

    b = bget(dev, blockno);
    if (!b->valid) {
        ramdisk_rw(b, 0);    // 0 – чтение с диска
        b->valid = 1;
    }
    return b;
}

/**
 * @brief Записать буфер на диск.
 *
 * Буфер должен быть захвачен (holdingsleep). Вызывает ramdisk_rw()
 * с флагом записи (write=1).
 *
 * @param b буфер, подлежащий записи
 */
void bwrite(struct buf *b)
{
    if (!holdingsleep(&b->lock))
        panic("bwrite");
    ramdisk_rw(b, 1);   // 1 – запись на диск
}

/**
 * @brief Освободить буфер и переместить его в начало MRU-списка.
 *
 * Уменьшает счётчик ссылок. Если счётчик стал 0, буфер вынимается
 * из текущей позиции и вставляется в голову списка (как самый свежий).
 * Перед этим освобождается sleep-блокировка буфера.
 *
 * @param b буфер для освобождения
 */
void brelse(struct buf *b)
{
    if (!holdingsleep(&b->lock))
        panic("brelse");

    releasesleep(&b->lock);    // отпускаем блокировку буфера

    acquire(&bcache.lock);
    b->refcnt--;
    if (b->refcnt == 0) {
        // вынимаем из текущего места
        b->next->prev = b->prev;
        b->prev->next = b->next;

        // вставляем в начало (после головы)
        b->next = bcache.head.next;
        b->prev = &bcache.head;
        bcache.head.next->prev = b;
        bcache.head.next = b;
    }
    release(&bcache.lock);
}

/**
 * @brief Заблокировать буфер в кэше (увеличить refcnt).
 *
 * Используется журналом (log.c), чтобы буфер не вытеснялся
 * во время транзакции.
 *
 * @param b буфер
 */
void bpin(struct buf *b)
{
    acquire(&bcache.lock);
    b->refcnt++;
    release(&bcache.lock);
}

/**
 * @brief Разблокировать буфер в кэше (уменьшить refcnt).
 *
 * @param b буфер
 */
void bunpin(struct buf *b)
{
    acquire(&bcache.lock);
    b->refcnt--;
    release(&bcache.lock);
}