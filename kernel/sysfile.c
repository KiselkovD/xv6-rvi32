/**
 * @file sysfile.c
 * @brief Системные вызовы файловой системы.
 *
 * Реализует системные вызовы для работы с файлами и каталогами:
 * open, read, write, close, dup, link, unlink, mkdir, mknod, chdir, exec, pipe.
 * Включает проверку аргументов (т.к. пользовательскому коду доверять нельзя)
 * и вызовы соответствующих функций из file.c и fs.c.
 *
 * Принципы ОС: системные вызовы как интерфейс, проверка прав доступа,
 * атомарность операций ФС (через begin_op/end_op).
 *
 * @see file.c, fs.c, syscall.c
 */

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "stat.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"
#include "fcntl.h"

/**
 * @brief Получить аргумент-файловый дескриптор и соответствующую структуру file.
 * @param n номер аргумента
 * @param pfd если не NULL, сюда сохраняется fd
 * @param pf если не NULL, сюда сохраняется указатель на struct file
 * @return 0 при успехе, -1 при ошибке
 */
static int argfd(int n, int *pfd, struct file **pf)
{
    int fd;
    struct file *f;

    if (argint(n, &fd) < 0)
        return -1;
    if (fd < 0 || fd >= NOFILE || (f = myproc()->ofile[fd]) == 0)
        return -1;
    if (pfd)
        *pfd = fd;
    if (pf)
        *pf = f;
    return 0;
}

/**
 * @brief Выделить новый файловый дескриптор для заданного файла.
 * @param f файл (ссылку на него заберёт дескриптор)
 * @return номер дескриптора или -1, если нет свободных
 */
static int fdalloc(struct file *f)
{
    struct proc *p = myproc();
    for (int fd = 0; fd < NOFILE; fd++) {
        if (p->ofile[fd] == 0) {
            p->ofile[fd] = f;
            return fd;
        }
    }
    return -1;
}

/**
 * @brief Системный вызов dup – дублировать файловый дескриптор.
 * @return новый дескриптор или -1
 */
uint32 sys_dup(void)
{
    struct file *f;
    if (argfd(0, 0, &f) < 0)
        return -1;
    int fd = fdalloc(f);
    if (fd < 0)
        return -1;
    filedup(f);
    return fd;
}

/**
 * @brief Системный вызов read – чтение из файла.
 * @return количество прочитанных байт или -1
 */
uint32 sys_read(void)
{
    struct file *f;
    int n;
    uint32 p;
    if (argfd(0, 0, &f) < 0 || argint(2, &n) < 0 || argaddr(1, &p) < 0)
        return -1;
    return fileread(f, p, n);
}

/**
 * @brief Системный вызов write – запись в файл.
 * @return количество записанных байт или -1
 */
uint32 sys_write(void)
{
    struct file *f;
    int n;
    uint32 p;
    if (argfd(0, 0, &f) < 0 || argint(2, &n) < 0 || argaddr(1, &p) < 0)
        return -1;
    return filewrite(f, p, n);
}

/**
 * @brief Системный вызов close – закрыть файловый дескриптор.
 * @return 0 при успехе, -1 при ошибке
 */
uint32 sys_close(void)
{
    int fd;
    struct file *f;
    if (argfd(0, &fd, &f) < 0)
        return -1;
    myproc()->ofile[fd] = 0;
    fileclose(f);
    return 0;
}

/**
 * @brief Системный вызов fstat – получить статус файла.
 * @return 0 при успехе, -1 при ошибке
 */
uint32 sys_fstat(void)
{
    struct file *f;
    uint32 st; // пользовательский указатель на struct stat
    if (argfd(0, 0, &f) < 0 || argaddr(1, &st) < 0)
        return -1;
    return filestat(f, st);
}

/**
 * @brief Системный вызов link – создать жёсткую ссылку.
 * @param old существующий файл
 * @param new новое имя (путь)
 * @return 0 при успехе, -1 при ошибке
 */
uint32 sys_link(void)
{
    char name[DIRSIZ], new[MAXPATH], old[MAXPATH];
    struct inode *dp, *ip;

    if (argstr(0, old, MAXPATH) < 0 || argstr(1, new, MAXPATH) < 0)
        return -1;

    begin_op();
    if ((ip = namei(old)) == 0) {
        end_op();
        return -1;
    }

    ilock(ip);
    if (ip->type == T_DIR) {
        iunlockput(ip);
        end_op();
        return -1;
    }

    ip->nlink++;
    iupdate(ip);
    iunlock(ip);

    if ((dp = nameiparent(new, name)) == 0)
        goto bad;
    ilock(dp);
    if (dp->dev != ip->dev || dirlink(dp, name, ip->inum) < 0) {
        iunlockput(dp);
        goto bad;
    }
    iunlockput(dp);
    iput(ip);
    end_op();
    return 0;

bad:
    ilock(ip);
    ip->nlink--;
    iupdate(ip);
    iunlockput(ip);
    end_op();
    return -1;
}

/**
 * @brief Проверить, пуст ли каталог (кроме "." и "..").
 * @param dp inode каталога (заблокирован)
 * @return 1 – пуст, 0 – не пуст
 */
static int isdirempty(struct inode *dp)
{
    struct dirent de;
    for (int off = 2 * sizeof(de); off < dp->size; off += sizeof(de)) {
        if (readi(dp, 0, (uint32)&de, off, sizeof(de)) != sizeof(de))
            panic("isdirempty: readi");
        if (de.inum != 0)
            return 0;
    }
    return 1;
}

/**
 * @brief Системный вызов unlink – удалить имя файла (жёсткую ссылку).
 * @param path путь к файлу
 * @return 0 при успехе, -1 при ошибке
 */
uint32 sys_unlink(void)
{
    struct inode *ip, *dp;
    struct dirent de;
    char name[DIRSIZ], path[MAXPATH];
    uint off;

    if (argstr(0, path, MAXPATH) < 0)
        return -1;

    begin_op();
    if ((dp = nameiparent(path, name)) == 0) {
        end_op();
        return -1;
    }

    ilock(dp);
    // Нельзя удалить "." и ".."
    if (namecmp(name, ".") == 0 || namecmp(name, "..") == 0)
        goto bad;

    if ((ip = dirlookup(dp, name, &off)) == 0)
        goto bad;
    ilock(ip);

    if (ip->nlink < 1)
        panic("unlink: nlink < 1");
    if (ip->type == T_DIR && !isdirempty(ip)) {
        iunlockput(ip);
        goto bad;
    }

    memset(&de, 0, sizeof(de));
    if (writei(dp, 0, (uint32)&de, off, sizeof(de)) != sizeof(de))
        panic("unlink: writei");
    if (ip->type == T_DIR) {
        dp->nlink--;
        iupdate(dp);
    }
    iunlockput(dp);

    ip->nlink--;
    iupdate(ip);
    iunlockput(ip);

    end_op();
    return 0;

bad:
    iunlockput(dp);
    end_op();
    return -1;
}

/**
 * @brief Вспомогательная функция: создать файл/каталог/устройство.
 * @param path путь
 * @param тип (T_FILE, T_DIR, T_DEVICE)
 * @param major старший номер устройства (для T_DEVICE)
 * @param minor младший номер устройства (для T_DEVICE)
 * @return inode созданного объекта (заблокированный) или 0
 */
static struct inode* create(char *path, short type, short major, short minor)
{
    struct inode *ip, *dp;
    char name[DIRSIZ];

    if ((dp = nameiparent(path, name)) == 0)
        return 0;

    ilock(dp);
    // Проверяем, не существует ли уже
    if ((ip = dirlookup(dp, name, 0)) != 0) {
        iunlockput(dp);
        ilock(ip);
        if (type == T_FILE && (ip->type == T_FILE || ip->type == T_DEVICE))
            return ip;
        iunlockput(ip);
        return 0;
    }

    if ((ip = ialloc(dp->dev, type)) == 0)
        panic("create: ialloc");

    ilock(ip);
    ip->major = major;
    ip->minor = minor;
    ip->nlink = 1;
    iupdate(ip);

    if (type == T_DIR) {
        // Создаём записи "." и ".."
        dp->nlink++;   // для ".."
        iupdate(dp);
        if (dirlink(ip, ".", ip->inum) < 0 || dirlink(ip, "..", dp->inum) < 0)
            panic("create dots");
    }

    if (dirlink(dp, name, ip->inum) < 0)
        panic("create: dirlink");

    iunlockput(dp);
    return ip;
}

/**
 * @brief Системный вызов open – открыть или создать файл.
 * @param path путь
 * @param omode режим (O_RDONLY, O_WRONLY, O_RDWR, O_CREATE)
 * @return файловый дескриптор или -1
 */
uint32 sys_open(void)
{
    char path[MAXPATH];
    int fd, omode;
    struct file *f;
    struct inode *ip;

    if (argstr(0, path, MAXPATH) < 0 || argint(1, &omode) < 0)
        return -1;

    begin_op();

    if (omode & O_CREATE) {
        ip = create(path, T_FILE, 0, 0);
        if (ip == 0) {
            end_op();
            return -1;
        }
    } else {
        if ((ip = namei(path)) == 0) {
            end_op();
            return -1;
        }
        ilock(ip);
        if (ip->type == T_DIR && omode != O_RDONLY) {
            iunlockput(ip);
            end_op();
            return -1;
        }
    }

    if (ip->type == T_DEVICE && (ip->major < 0 || ip->major >= NDEV)) {
        iunlockput(ip);
        end_op();
        return -1;
    }

    if ((f = filealloc()) == 0 || (fd = fdalloc(f)) < 0) {
        if (f)
            fileclose(f);
        iunlockput(ip);
        end_op();
        return -1;
    }

    if (ip->type == T_DEVICE) {
        f->type = FD_DEVICE;
        f->major = ip->major;
    } else {
        f->type = FD_INODE;
        f->off = 0;
    }
    f->ip = ip;
    f->readable = !(omode & O_WRONLY);
    f->writable = (omode & O_WRONLY) || (omode & O_RDWR);

    iunlock(ip);
    end_op();
    return fd;
}

/**
 * @brief Системный вызов mkdir – создать каталог.
 * @param path путь
 * @return 0 при успехе, -1 при ошибке
 */
uint32 sys_mkdir(void)
{
    char path[MAXPATH];
    begin_op();
    if (argstr(0, path, MAXPATH) < 0) {
        end_op();
        return -1;
    }
    struct inode *ip = create(path, T_DIR, 0, 0);
    if (ip == 0) {
        end_op();
        return -1;
    }
    iunlockput(ip);
    end_op();
    return 0;
}

/**
 * @brief Системный вызов mknod – создать специальный файл устройства.
 * @param path путь
 * @param major старший номер устройства
 * @param minor младший номер устройства
 * @return 0 при успехе, -1 при ошибке
 */
uint32 sys_mknod(void)
{
    char path[MAXPATH];
    int major, minor;
    begin_op();
    if (argstr(0, path, MAXPATH) < 0 ||
        argint(1, &major) < 0 ||
        argint(2, &minor) < 0) {
        end_op();
        return -1;
    }
    struct inode *ip = create(path, T_DEVICE, major, minor);
    if (ip == 0) {
        end_op();
        return -1;
    }
    iunlockput(ip);
    end_op();
    return 0;
}

/**
 * @brief Системный вызов chdir – сменить текущий рабочий каталог.
 * @param path путь к новому каталогу
 * @return 0 при успехе, -1 при ошибке
 */
uint32 sys_chdir(void)
{
    char path[MAXPATH];
    struct proc *p = myproc();
    begin_op();
    if (argstr(0, path, MAXPATH) < 0) {
        end_op();
        return -1;
    }
    struct inode *ip = namei(path);
    if (ip == 0) {
        end_op();
        return -1;
    }
    ilock(ip);
    if (ip->type != T_DIR) {
        iunlockput(ip);
        end_op();
        return -1;
    }
    iunlock(ip);
    iput(p->cwd);
    end_op();
    p->cwd = ip;
    return 0;
}

/**
 * @brief Системный вызов exec – заменить образ процесса новой программой.
 * @param path путь к исполняемому файлу
 * @param uargv пользовательский указатель на массив строк аргументов
 * @return 0 при успехе, -1 при ошибке (на самом деле exec не возвращает при успехе)
 */
uint32 sys_exec(void)
{
    char path[MAXPATH], *argv[MAXARG];
    uint32 uargv, uarg;

    if (argstr(0, path, MAXPATH) < 0 || argaddr(1, &uargv) < 0)
        return -1;

    memset(argv, 0, sizeof(argv));
    int i;
    for (i = 0;; i++) {
        if (i >= NELEM(argv))
            goto bad;
        if (fetchaddr(uargv + sizeof(uint32) * i, (uint32*)&uarg) < 0)
            goto bad;
        if (uarg == 0) {
            argv[i] = 0;
            break;
        }
        argv[i] = kalloc();
        if (argv[i] == 0)
            panic("sys_exec kalloc");
        if (fetchstr(uarg, argv[i], PGSIZE) < 0)
            goto bad;
    }

    int ret = exec(path, argv);

    for (i = 0; i < NELEM(argv) && argv[i] != 0; i++)
        kfree(argv[i]);
    return ret;

bad:
    for (i = 0; i < NELEM(argv) && argv[i] != 0; i++)
        kfree(argv[i]);
    return -1;
}

/**
 * @brief Системный вызов pipe – создать канал.
 * @param fdarray пользовательский адрес массива из двух int (для fd чтения и записи)
 * @return 0 при успехе, -1 при ошибке
 */
uint32 sys_pipe(void)
{
    uint32 fdarray;          // пользовательский указатель на массив из двух int
    struct file *rf, *wf;
    struct proc *p = myproc();

    if (argaddr(0, &fdarray) < 0)
        return -1;
    if (pipealloc(&rf, &wf) < 0)
        return -1;
    int fd0 = fdalloc(rf);
    int fd1 = fdalloc(wf);
    if (fd0 < 0 || fd1 < 0) {
        if (fd0 >= 0)
            p->ofile[fd0] = 0;
        fileclose(rf);
        fileclose(wf);
        return -1;
    }
    if (copyout(p->pagetable, fdarray, (char*)&fd0, sizeof(fd0)) < 0 ||
        copyout(p->pagetable, fdarray + sizeof(fd0), (char*)&fd1, sizeof(fd1)) < 0) {
        p->ofile[fd0] = 0;
        p->ofile[fd1] = 0;
        fileclose(rf);
        fileclose(wf);
        return -1;
    }
    return 0;
}