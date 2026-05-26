/**
 * @file ramdisk.c
 * @brief Эмуляция дискового устройства через встроенный в ядро образ fs.img.
 *
 * Диск представляет собой статический массив байт (_binary_fs_img_start),
 * который линкуется прямо в ядро. Операции чтения/записи блоков сводятся
 * к копированию данных внутри этого массива. Прерывания не используются.
 *
 * Принципы ОС: абстракция блочного устройства, унификация ввода-вывода.
 *
 * @see bio.c, fs.c
 */

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"

// Внешние символы, предоставляемые объектным файлом fsimg.o (образ диска)
extern char _binary__output_fs_img_start[];   // начало образа файловой системы
extern char _binary__output_fs_img_end[];     // конец образа (не используется явно)

/// Указатель на начало ramdisk (просто alias для _binary__output_fs_img_start)
static char *ramdisk_base = (char*)_binary__output_fs_img_start;

/**
 * @brief Инициализация ramdisk (ничего не делает).
 *
 * @details Вся инициализация сводится к тому, что образ уже вшит в ядро.
 */
void ramdisk_init(void)
{
    // Инициализация не требуется
}

/**
 * @brief Выполнить чтение или запись блока в ramdisk.
 * @param b буфер, содержащий номер блока и данные
 * @param write 1 – запись на диск, 0 – чтение с диска
 *
 * @details Блокно вычисляется как b->blockno * BSIZE. Данные копируются
 * между буфером и ramdisk_base. При чтении устанавливается b->valid = 1.
 * Блокировка буфера должна быть уже захвачена.
 */
void ramdisk_rw(struct buf *b, int write)
{
    if (!holdingsleep(&b->lock))
        panic("ramdisk_rw: buf not locked");

    if (b->blockno >= FSSIZE)
        panic("ramdisk_rw: blockno too big");

    uint64 diskaddr = (uint64)b->blockno * BSIZE;
    char *addr = ramdisk_base + diskaddr;

    if (write) {
        memmove(addr, b->data, BSIZE);   // запись: из буфера в ramdisk
    } else {
        memmove(b->data, addr, BSIZE);   // чтение: из ramdisk в буфер
        b->valid = 1;
    }

    b->disk = 0;   // операция завершена
}

/**
 * @brief Обработчик прерывания ramdisk (пустышка).
 *
 * @details В ramdisk прерывания не используются, но функция присутствует
 * для совместимости с интерфейсом блочных устройств.
 */
void ramdisk_intr(void)
{
    // Прерывания не используются
}