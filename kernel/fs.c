/**
 * @file fs.c
 * @brief Низкоуровневые операции файловой системы (блоки, inode, каталоги, пути).
 *
 * Реализует пять слоёв:
 * - блоки: аллокатор дисковых блоков
 * - журнал: восстановление после сбоев
 * - inode: аллокатор, чтение, запись, метаданные
 * - каталоги: специальное содержимое inode (список имён)
 * - имена: разбор путей вида /usr/rtm/xv6/fs.c
 *
 * Системные вызовы высокого уровня находятся в sysfile.c.
 *
 * Принципы ОС: иерархическая ФС, кэширование inode, журналирование,
 * блокировки (sleeplock для inode, spinlock для кэша).
 *
 * @see sysfile.c, log.c, bio.c
 */

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "stat.h"
#include "spinlock.h"
#include "proc.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"
#include "file.h"

#define min(a, b) ((a) < (b) ? (a) : (b))

static void itrunc(struct inode*);

// Суперблок (один на всё устройство, т.к. диск один)
struct superblock sb;

/**
 * @brief Прочитать суперблок с диска.
 * @param dev номер устройства
 * @param sb указатель на структуру суперблока
 */
static void readsb(int dev, struct superblock *sb)
{
    struct buf *bp;
    bp = bread(dev, 1);                 // суперблок всегда в блоке 1
    memmove(sb, bp->data, sizeof(*sb));
    brelse(bp);
}

/**
 * @brief Инициализация файловой системы.
 * @param dev номер устройства
 */
void fsinit(int dev)
{
    readsb(dev, &sb);
    if (sb.magic != FSMAGIC)
        panic("invalid file system");
    initlog(dev, &sb);                  // инициализация журнала
}

/** @brief Обнулить блок на диске. */
static void bzero(int dev, int bno)
{
    struct buf *bp = bread(dev, bno);
    memset(bp->data, 0, BSIZE);
    log_write(bp);
    brelse(bp);
}

/**
 * @brief Выделить новый дисковый блок (обнулённый).
 * @return номер блока
 */
static uint balloc(uint dev)
{
    int b, bi, m;
    struct buf *bp = 0;

    for (b = 0; b < sb.size; b += BPB) {
        bp = bread(dev, BBLOCK(b, sb));
        for (bi = 0; bi < BPB && b + bi < sb.size; bi++) {
            m = 1 << (bi % 8);
            if ((bp->data[bi / 8] & m) == 0) {   // блок свободен?
                bp->data[bi / 8] |= m;           // пометить занятым
                log_write(bp);
                brelse(bp);
                bzero(dev, b + bi);
                return b + bi;
            }
        }
        brelse(bp);
    }
    panic("balloc: out of blocks");
}

/** @brief Освободить дисковый блок. */
static void bfree(int dev, uint b)
{
    struct buf *bp = bread(dev, BBLOCK(b, sb));
    int bi = b % BPB;
    int m = 1 << (bi % 8);
    if ((bp->data[bi / 8] & m) == 0)
        panic("freeing free block");
    bp->data[bi / 8] &= ~m;
    log_write(bp);
    brelse(bp);
}

// ---------- Кэш inode ----------
struct {
    struct spinlock lock;
    struct inode inode[NINODE];
} icache;

/** @brief Инициализация кэша inode. */
void iinit()
{
    initlock(&icache.lock, "icache");
    for (int i = 0; i < NINODE; i++)
        initsleeplock(&icache.inode[i].lock, "inode");
}

static struct inode* iget(uint dev, uint inum);

/**
 * @brief Выделить новый inode на диске.
 * @param dev устройство
 * @param type тип inode (T_DIR, T_FILE, T_DEVICE)
 * @return незаблокированный inode со счётчиком ссылок 1
 */
struct inode* ialloc(uint dev, short type)
{
    int inum;
    struct buf *bp;
    struct dinode *dip;

    for (inum = 1; inum < sb.ninodes; inum++) {
        bp = bread(dev, IBLOCK(inum, sb));
        dip = (struct dinode*)bp->data + (inum % IPB);
        if (dip->type == 0) {          // свободный inode
            memset(dip, 0, sizeof(*dip));
            dip->type = type;
            log_write(bp);
            brelse(bp);
            return iget(dev, inum);
        }
        brelse(bp);
    }
    panic("ialloc: no inodes");
}

/**
 * @brief Записать изменённый inode из памяти на диск.
 * @param ip inode (должен быть заблокирован)
 */
void iupdate(struct inode *ip)
{
    struct buf *bp = bread(ip->dev, IBLOCK(ip->inum, sb));
    struct dinode *dip = (struct dinode*)bp->data + (ip->inum % IPB);
    dip->type = ip->type;
    dip->major = ip->major;
    dip->minor = ip->minor;
    dip->nlink = ip->nlink;
    dip->size = ip->size;
    memmove(dip->addrs, ip->addrs, sizeof(ip->addrs));
    log_write(bp);
    brelse(bp);
}

/**
 * @brief Найти inode в кэше (без блокировки и чтения с диска).
 * @param dev устройство
 * @param inum номер inode
 * @return inode со счётчиком ref++, может быть невалидным (valid=0)
 */
static struct inode* iget(uint dev, uint inum)
{
    struct inode *ip, *empty = 0;

    acquire(&icache.lock);
    // Поиск уже закэшированного
    for (ip = &icache.inode[0]; ip < &icache.inode[NINODE]; ip++) {
        if (ip->ref > 0 && ip->dev == dev && ip->inum == inum) {
            ip->ref++;
            release(&icache.lock);
            return ip;
        }
        if (empty == 0 && ip->ref == 0)
            empty = ip;
    }
    if (empty == 0)
        panic("iget: no inodes");
    // Переиспользование свободного слота
    ip = empty;
    ip->dev = dev;
    ip->inum = inum;
    ip->ref = 1;
    ip->valid = 0;
    release(&icache.lock);
    return ip;
}

/**
 * @brief Увеличить счётчик ссылок на inode.
 * @return тот же ip (для удобства)
 */
struct inode* idup(struct inode *ip)
{
    acquire(&icache.lock);
    ip->ref++;
    release(&icache.lock);
    return ip;
}

/**
 * @brief Заблокировать inode (sleep-блокировка), при необходимости прочитать с диска.
 * @param ip inode
 */
void ilock(struct inode *ip)
{
    if (ip == 0 || ip->ref < 1)
        panic("ilock");
    acquiresleep(&ip->lock);
    if (ip->valid == 0) {
        struct buf *bp = bread(ip->dev, IBLOCK(ip->inum, sb));
        struct dinode *dip = (struct dinode*)bp->data + (ip->inum % IPB);
        ip->type = dip->type;
        ip->major = dip->major;
        ip->minor = dip->minor;
        ip->nlink = dip->nlink;
        ip->size = dip->size;
        memmove(ip->addrs, dip->addrs, sizeof(ip->addrs));
        brelse(bp);
        ip->valid = 1;
        if (ip->type == 0)
            panic("ilock: no type");
    }
}

/** @brief Разблокировать inode. */
void iunlock(struct inode *ip)
{
    if (ip == 0 || !holdingsleep(&ip->lock) || ip->ref < 1)
        panic("iunlock");
    releasesleep(&ip->lock);
}

/**
 * @brief Уменьшить счётчик ссылок на inode.
 * @details Если счётчик стал 0 и нет жёстких ссылок (nlink==0), то удалить inode.
 * Должна вызываться внутри транзакции ФС.
 */
void iput(struct inode *ip)
{
    acquire(&icache.lock);
    if (ip->ref == 1 && ip->valid && ip->nlink == 0) {
        // последняя ссылка, inode не имеет имён → удалить
        acquiresleep(&ip->lock);
        release(&icache.lock);
        itrunc(ip);
        ip->type = 0;
        iupdate(ip);
        ip->valid = 0;
        releasesleep(&ip->lock);
        acquire(&icache.lock);
    }
    ip->ref--;
    release(&icache.lock);
}

/** @brief Разблокировать inode и затем уменьшить счётчик (iput). */
void iunlockput(struct inode *ip)
{
    iunlock(ip);
    iput(ip);
}

// ---------- Отображение логических блоков в физические (bmap) ----------

/**
 * @brief Вернуть номер дискового блока для логического блока bn inode.
 * @details Если блока ещё нет, выделяет новый (balloc).
 */
static uint bmap(struct inode *ip, uint bn)
{
    uint addr, *a;
    struct buf *bp;

    if (bn < NDIRECT) {
        if ((addr = ip->addrs[bn]) == 0)
            ip->addrs[bn] = addr = balloc(ip->dev);
        return addr;
    }
    bn -= NDIRECT;
    if (bn < NINDIRECT) {
        if ((addr = ip->addrs[NDIRECT]) == 0)
            ip->addrs[NDIRECT] = addr = balloc(ip->dev);
        bp = bread(ip->dev, addr);
        a = (uint*)bp->data;
        if ((addr = a[bn]) == 0) {
            a[bn] = addr = balloc(ip->dev);
            log_write(bp);
        }
        brelse(bp);
        return addr;
    }
    panic("bmap: out of range");
}

/**
 * @brief Удалить содержимое inode (освободить все блоки).
 * @details Вызывается при удалении файла (nlink==0 и ref==1).
 */
static void itrunc(struct inode *ip)
{
    int i, j;
    struct buf *bp;
    uint *a;

    for (i = 0; i < NDIRECT; i++) {
        if (ip->addrs[i]) {
            bfree(ip->dev, ip->addrs[i]);
            ip->addrs[i] = 0;
        }
    }
    if (ip->addrs[NDIRECT]) {
        bp = bread(ip->dev, ip->addrs[NDIRECT]);
        a = (uint*)bp->data;
        for (j = 0; j < NINDIRECT; j++) {
            if (a[j])
                bfree(ip->dev, a[j]);
        }
        brelse(bp);
        bfree(ip->dev, ip->addrs[NDIRECT]);
        ip->addrs[NDIRECT] = 0;
    }
    ip->size = 0;
    iupdate(ip);
}

/**
 * @brief Скопировать метаданные inode в struct stat.
 * @param ip inode (заблокирован)
 * @param st указатель на stat
 */
void stati(struct inode *ip, struct stat *st)
{
    st->dev = ip->dev;
    st->ino = ip->inum;
    st->type = ip->type;
    st->nlink = ip->nlink;
    st->size = ip->size;
}

/**
 * @brief Чтение данных из inode.
 * @param ip inode (заблокирован)
 * @param user_dst 1, если dst – пользовательский адрес, иначе 0
 * @param dst адрес назначения
 * @param off смещение в файле
 * @param n количество байт
 * @return число прочитанных байт
 */
int readi(struct inode *ip, int user_dst, uint32 dst, uint off, uint n)
{
    uint tot, m;
    struct buf *bp;

    if (off > ip->size || off + n < off)
        return -1;
    if (off + n > ip->size)
        n = ip->size - off;

    for (tot = 0; tot < n; tot += m, off += m, dst += m) {
        bp = bread(ip->dev, bmap(ip, off / BSIZE));
        m = min(n - tot, BSIZE - off % BSIZE);
        if (either_copyout(user_dst, dst, bp->data + (off % BSIZE), m) == -1) {
            brelse(bp);
            break;
        }
        brelse(bp);
    }
    return n;
}

/**
 * @brief Запись данных в inode.
 * @param ip inode (заблокирован)
 * @param user_src 1, если src – пользовательский адрес, иначе 0
 * @param src адрес источника
 * @param off смещение в файле
 * @param n количество байт
 * @return число записанных байт
 */
int writei(struct inode *ip, int user_src, uint32 src, uint off, uint n)
{
    uint tot, m;
    struct buf *bp;

    if (off > ip->size || off + n < off)
        return -1;
    if (off + n > MAXFILE * BSIZE)
        return -1;

    for (tot = 0; tot < n; tot += m, off += m, src += m) {
        bp = bread(ip->dev, bmap(ip, off / BSIZE));
        m = min(n - tot, BSIZE - off % BSIZE);
        if (either_copyin(bp->data + (off % BSIZE), user_src, src, m) == -1) {
            brelse(bp);
            break;
        }
        log_write(bp);
        brelse(bp);
    }
    if (n > 0) {
        if (off > ip->size)
            ip->size = off;
        iupdate(ip);            // сохранить изменения размера и possibly новые блоки
    }
    return n;
}

// ---------- Каталоги ----------

/** @brief Сравнить имена файлов (до DIRSIZ символов). */
int namecmp(const char *s, const char *t)
{
    return strncmp(s, t, DIRSIZ);
}

/**
 * @brief Поиск записи в каталоге.
 * @param dp inode каталога (заблокирован)
 * @param name имя файла
 * @param poff если не NULL, сюда записывается смещение записи
 * @return inode найденного файла (через iget) или 0
 */
struct inode* dirlookup(struct inode *dp, char *name, uint *poff)
{
    uint off, inum;
    struct dirent de;

    if (dp->type != T_DIR)
        panic("dirlookup not DIR");

    for (off = 0; off < dp->size; off += sizeof(de)) {
        if (readi(dp, 0, (uint32)&de, off, sizeof(de)) != sizeof(de))
            panic("dirlookup read");
        if (de.inum == 0)
            continue;
        if (namecmp(name, de.name) == 0) {
            if (poff)
                *poff = off;
            inum = de.inum;
            return iget(dp->dev, inum);
        }
    }
    return 0;
}

/**
 * @brief Добавить новую запись в каталог.
 * @param dp inode каталога (заблокирован)
 * @param name имя файла
 * @param inum номер inode
 * @return 0 при успехе, -1 если имя уже существует
 */
int dirlink(struct inode *dp, char *name, uint inum)
{
    int off;
    struct dirent de;
    struct inode *ip;

    if ((ip = dirlookup(dp, name, 0)) != 0) {
        iput(ip);
        return -1;
    }
    // Ищем пустую запись
    for (off = 0; off < dp->size; off += sizeof(de)) {
        if (readi(dp, 0, (uint32)&de, off, sizeof(de)) != sizeof(de))
            panic("dirlink read");
        if (de.inum == 0)
            break;
    }
    strncpy(de.name, name, DIRSIZ);
    de.inum = inum;
    if (writei(dp, 0, (uint32)&de, off, sizeof(de)) != sizeof(de))
        panic("dirlink");
    return 0;
}

// ---------- Разбор путей ----------

/**
 * @brief Извлечь следующий элемент пути.
 * @param path входная строка (модифицируется)
 * @param name буфер для имени (DIRSIZ байт)
 * @return указатель на оставшуюся часть пути или 0, если больше нет
 */
static char* skipelem(char *path, char *name)
{
    char *s;
    int len;

    while (*path == '/')
        path++;
    if (*path == 0)
        return 0;
    s = path;
    while (*path != '/' && *path != 0)
        path++;
    len = path - s;
    if (len >= DIRSIZ)
        memmove(name, s, DIRSIZ);
    else {
        memmove(name, s, len);
        name[len] = 0;
    }
    while (*path == '/')
        path++;
    return path;
}

/**
 * @brief Внутренняя функция поиска inode по пути.
 * @param path путь
 * @param nameiparent 1 – вернуть родительский каталог, 0 – сам файл
 * @param name буфер для имени последнего элемента (если nameiparent)
 * @return inode или 0
 */
static struct inode* namex(char *path, int nameiparent, char *name)
{
    struct inode *ip, *next;

    if (*path == '/')
        ip = iget(ROOTDEV, ROOTINO);   // абсолютный путь
    else
        ip = idup(myproc()->cwd);      // относительный путь

    while ((path = skipelem(path, name)) != 0) {
        ilock(ip);
        if (ip->type != T_DIR) {
            iunlockput(ip);
            return 0;
        }
        if (nameiparent && *path == '\0') {
            iunlock(ip);
            return ip;
        }
        if ((next = dirlookup(ip, name, 0)) == 0) {
            iunlockput(ip);
            return 0;
        }
        iunlockput(ip);
        ip = next;
    }
    if (nameiparent) {
        iput(ip);
        return 0;
    }
    return ip;
}

/**
 * @brief Найти inode по пути (последний элемент – файл или каталог).
 * @param path путь
 * @return inode или 0
 */
struct inode* namei(char *path)
{
    char name[DIRSIZ];
    return namex(path, 0, name);
}

/**
 * @brief Найти родительский каталог и имя последнего компонента.
 * @param path путь
 * @param name буфер для имени последнего компонента (выходной)
 * @return inode родительского каталога или 0
 */
struct inode* nameiparent(char *path, char *name)
{
    return namex(path, 1, name);
}