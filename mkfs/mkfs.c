/**
 * @file mkfs.c
 * @brief Утилита для создания образа файловой системы xv6 (mkfs).
 *
 * Форматирует диск (файл-образ), создаёт суперблок, корневой каталог,
 * выделяет inode и копирует в образ исполняемые файлы из user/.
 *
 * Принципы ОС: форматирование диска, структура суперблока, inode,
 * битовая карта свободных блоков, каталоги.
 *
 * @see kernel/fs.h, kernel/param.h
 */

#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <assert.h>

#define stat xv6_stat  // избегаем конфликта с host struct stat
#include "kernel/types.h"
#include "kernel/fs.h"
#include "kernel/stat.h"
#include "kernel/param.h"

#ifndef static_assert
#define static_assert(a, b) do { switch (0) case 0: case (a): ; } while (0)
#endif

#define NINODES 200   // количество inode в файловой системе

// Расположение блоков на диске:
// [ boot block | sb block | log | inode blocks | free bit map | data blocks ]

int nbitmap = FSSIZE / (BSIZE * 8) + 1;   // количество блоков битовой карты
int ninodeblocks = NINODES / IPB + 1;     // количество блоков inode
int nlog = LOGSIZE;                       // количество блоков журнала
int nmeta;                                // количество мета-блоков (boot, sb, log, inode, bitmap)
int nblocks;                              // количество блоков данных

int fsfd;                     // файловый дескриптор образа диска
struct superblock sb;         // суперблок (заполняется и записывается)
char zeroes[BSIZE];           // буфер нулей для обнуления блоков
uint freeinode = 1;           // следующий свободный inode (0 не используется)
uint freeblock;               // следующий свободный блок данных

void balloc(int);
void wsect(uint, void*);
void winode(uint, struct dinode*);
void rinode(uint inum, struct dinode *ip);
void rsect(uint sec, void *buf);
uint ialloc(ushort type);
void iappend(uint inum, void *p, int n);

/**
 * @brief Преобразовать 16-битное число в порядок байт Intel (little-endian).
 * @param x исходное число
 * @return число в little-endian
 */
ushort xshort(ushort x)
{
    ushort y;
    uchar *a = (uchar*)&y;
    a[0] = x;
    a[1] = x >> 8;
    return y;
}

/**
 * @brief Преобразовать 32-битное число в порядок байт Intel (little-endian).
 * @param x исходное число
 * @return число в little-endian
 */
uint xint(uint x)
{
    uint y;
    uchar *a = (uchar*)&y;
    a[0] = x;
    a[1] = x >> 8;
    a[2] = x >> 16;
    a[3] = x >> 24;
    return y;
}

/**
 * @brief Главная функция – создание образа файловой системы.
 * @param argc количество аргументов
 * @param argv аргументы: argv[1] – имя файла-образа, далее список файлов для копирования
 * @return 0 при успехе, 1 при ошибке
 */
int main(int argc, char *argv[])
{
    int i, cc, fd = -1;
    uint rootino, inum, off;
    struct dirent de;
    char buf[BSIZE];
    struct dinode din;

    static_assert(sizeof(int) == 4, "Integers must be 4 bytes!");

    if (argc < 2) {
        fprintf(stderr, "Usage: mkfs fs.img files...\n");
        exit(1);
    }

    // Проверка выравнивания
    assert((BSIZE % sizeof(struct dinode)) == 0);
    assert((BSIZE % sizeof(struct dirent)) == 0);

    // Создаём файл-образ (чтение/запись, создать, усечь)
    fsfd = open(argv[1], O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (fsfd < 0) {
        perror(argv[1]);
        exit(1);
    }

    // Расчёт количества мета-блоков и блоков данных
    nmeta = 2 + nlog + ninodeblocks + nbitmap;   // 2 = boot block + superblock
    nblocks = FSSIZE - nmeta;

    // Заполнение суперблока (с преобразованием в little-endian)
    sb.magic = FSMAGIC;
    sb.size = xint(FSSIZE);
    sb.nblocks = xint(nblocks);
    sb.ninodes = xint(NINODES);
    sb.nlog = xint(nlog);
    sb.logstart = xint(2);
    sb.inodestart = xint(2 + nlog);
    sb.bmapstart = xint(2 + nlog + ninodeblocks);

    printf("nmeta %d (boot, super, log blocks %u inode blocks %u, bitmap blocks %u) blocks %d total %d\n",
           nmeta, nlog, ninodeblocks, nbitmap, nblocks, FSSIZE);

    freeblock = nmeta;   // первый свободный блок данных

    // Обнуляем все блоки диска
    for (i = 0; i < FSSIZE; i++)
        wsect(i, zeroes);

    // Записываем суперблок в блок 1
    memset(buf, 0, sizeof(buf));
    memmove(buf, &sb, sizeof(sb));
    wsect(1, buf);

    // Создаём корневой каталог (inode 1)
    rootino = ialloc(T_DIR);
    assert(rootino == ROOTINO);

    // Добавляем записи "." и ".." в корневой каталог
    bzero(&de, sizeof(de));
    de.inum = xshort(rootino);
    strcpy(de.name, ".");
    iappend(rootino, &de, sizeof(de));

    bzero(&de, sizeof(de));
    de.inum = xshort(rootino);
    strcpy(de.name, "..");
    iappend(rootino, &de, sizeof(de));

    // Копируем все переданные файлы в образ
    for (i = 2; i < argc; i++) {
        // Убираем префикс "user/" из пути, если он есть
                char *shortname = strrchr(argv[i], '/');
        if (shortname == NULL)
            shortname = argv[i];
        else
            shortname++;  // пропускаем сам '/'

        // Проверяем, что в имени нет других слэшей
        assert(index(shortname, '/') == 0);   // имя не должно содержать '/'

        // ОТКРЫВАЕМ ФАЙЛ ДЛЯ ЧТЕНИЯ
        if ((fd = open(argv[i], 0)) < 0) {
            perror(argv[i]);
            exit(1);
        }

        // Пропускаем ведущий символ '_' в имени (например, _cat -> cat)
        if (shortname[0] == '_')
            shortname += 1;

        inum = ialloc(T_FILE);   // выделяем inode для файла

        // Создаём запись в корневом каталоге
        bzero(&de, sizeof(de));
        de.inum = xshort(inum);
        strncpy(de.name, shortname, DIRSIZ);
        iappend(rootino, &de, sizeof(de));

        

        // Копируем содержимое файла в образ
        while ((cc = read(fd, buf, sizeof(buf))) > 0)
            iappend(inum, buf, cc);

        close(fd);
    }

    // Корректируем размер корневого каталога (округляем до целого числа блоков)
    rinode(rootino, &din);
    off = xint(din.size);
    off = ((off / BSIZE) + 1) * BSIZE;
    din.size = xint(off);
    winode(rootino, &din);

    // Отмечаем использованные блоки в битовой карте
    balloc(freeblock);

    exit(0);
}

/**
 * @brief Записать сектор (блок) в образ диска.
 * @param sec номер сектора (блока)
 * @param buf указатель на данные (BSIZE байт)
 */
void wsect(uint sec, void *buf)
{
    if (lseek(fsfd, sec * BSIZE, 0) != sec * BSIZE) {
        perror("lseek");
        exit(1);
    }
    if (write(fsfd, buf, BSIZE) != BSIZE) {
        perror("write");
        exit(1);
    }
}

/**
 * @brief Записать inode на диск.
 * @param inum номер inode
 * @param ip указатель на структуру dinode (в хостовом порядке байт)
 */
void winode(uint inum, struct dinode *ip)
{
    char buf[BSIZE];
    uint bn = IBLOCK(inum, sb);
    rsect(bn, buf);
    struct dinode *dip = (struct dinode*)buf + (inum % IPB);
    *dip = *ip;
    wsect(bn, buf);
}

/**
 * @brief Прочитать inode с диска.
 * @param inum номер inode
 * @param ip куда сохранить (хостовый порядок байт)
 */
void rinode(uint inum, struct dinode *ip)
{
    char buf[BSIZE];
    uint bn = IBLOCK(inum, sb);
    rsect(bn, buf);
    struct dinode *dip = (struct dinode*)buf + (inum % IPB);
    *ip = *dip;
}

/**
 * @brief Прочитать сектор с диска.
 * @param sec номер сектора
 * @param buf буфер для данных
 */
void rsect(uint sec, void *buf)
{
    if (lseek(fsfd, sec * BSIZE, 0) != sec * BSIZE) {
        perror("lseek");
        exit(1);
    }
    if (read(fsfd, buf, BSIZE) != BSIZE) {
        perror("read");
        exit(1);
    }
}

/**
 * @brief Выделить новый inode на диске.
 * @param тип inode (T_FILE, T_DIR, T_DEVICE)
 * @return номер выделенного inode
 */
uint ialloc(ushort type)
{
    uint inum = freeinode++;
    struct dinode din;
    bzero(&din, sizeof(din));
    din.type = xshort(type);
    din.nlink = xshort(1);
    din.size = xint(0);
    winode(inum, &din);
    return inum;
}

/**
 * @brief Отметить использованные блоки в битовой карте.
 * @param used количество первых блоков (0..used-1) – занято
 */
void balloc(int used)
{
    uchar buf[BSIZE];
    printf("balloc: first %d blocks have been allocated\n", used);
    assert(used < BSIZE * 8);
    bzero(buf, BSIZE);
    for (int i = 0; i < used; i++) {
        buf[i / 8] |= (0x1 << (i % 8));
    }
    printf("balloc: write bitmap block at sector %d\n", sb.bmapstart);
    wsect(sb.bmapstart, buf);
}

#define min(a, b) ((a) < (b) ? (a) : (b))

/**
 * @brief Добавить данные (содержимое файла) к inode.
 * @param inum номер inode
 * @param xp указатель на данные (в хостовой памяти)
 * @param n количество байт
 *
 * @details Реализует запись в файл, создавая прямые и косвенные блоки
 *          по мере необходимости. Обновляет размер inode в конце.
 */
void iappend(uint inum, void *xp, int n)
{
    char *p = (char*)xp;
    uint fbn, off, n1;
    struct dinode din;
    char buf[BSIZE];
    uint indirect[NINDIRECT];
    uint x;

    rinode(inum, &din);
    off = xint(din.size);
    while (n > 0) {
        fbn = off / BSIZE;
        assert(fbn < MAXFILE);
        if (fbn < NDIRECT) {
            if (xint(din.addrs[fbn]) == 0) {
                din.addrs[fbn] = xint(freeblock++);
            }
            x = xint(din.addrs[fbn]);
        } else {
            if (xint(din.addrs[NDIRECT]) == 0) {
                din.addrs[NDIRECT] = xint(freeblock++);
            }
            rsect(xint(din.addrs[NDIRECT]), (char*)indirect);
            if (indirect[fbn - NDIRECT] == 0) {
                indirect[fbn - NDIRECT] = xint(freeblock++);
                wsect(xint(din.addrs[NDIRECT]), (char*)indirect);
            }
            x = xint(indirect[fbn - NDIRECT]);
        }
        n1 = min(n, (fbn + 1) * BSIZE - off);
        rsect(x, buf);
        memmove(buf + off - (fbn * BSIZE), p, n1); //
        wsect(x, buf);
        n -= n1;
        off += n1;
        p += n1;
    }
    din.size = xint(off);
    winode(inum, &din);
}