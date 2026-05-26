/**
 * @file ls.c
 * @brief Утилита ls – вывод содержимого каталога или информации о файле.
 *
 * Выводит список файлов в каталоге или информацию об отдельных файлах.
 * Для каждого файла показывает тип, номер inode и размер.
 *
 * Принципы ОС: файловые системы, системные вызовы open/fstat/read,
 * структура каталога (dirent).
 *
 * @see sysfile.c, fs.h, user.h
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fs.h"

/**
 * @brief Преобразовать путь в отформатированное имя для вывода.
 * @param path путь к файлу
 * @return указатель на строку с именем (до 14 символов, дополненную пробелами)
 *
 * @details Удаляет ведущие каталоги, оставляя только имя файла.
 *          Если имя короче DIRSIZ (14), дополняет пробелами справа.
 */
char* fmtname(char *path)
{
    static char buf[DIRSIZ + 1];
    char *p;

    // Найти первый символ после последнего слеша
    for (p = path + strlen(path); p >= path && *p != '/'; p--)
        ;
    p++;

    // Если имя длиннее DIRSIZ, вернуть как есть
    if (strlen(p) >= DIRSIZ)
        return p;

    // Скопировать имя и дополнить пробелами
    memmove(buf, p, strlen(p));
    memset(buf + strlen(p), ' ', DIRSIZ - strlen(p));
    return buf;
}

/**
 * @brief Вывести содержимое каталога или информацию о файле.
 * @param path путь к файлу или каталогу
 */
void ls(char *path)
{
    char buf[512], *p;
    int fd;
    struct dirent de;
    struct stat st;

    if ((fd = open(path, 0)) < 0) {
        fprintf(2, "ls: cannot open %s\n", path);
        return;
    }

    if (fstat(fd, &st) < 0) {
        fprintf(2, "ls: cannot stat %s\n", path);
        close(fd);
        return;
    }

    switch (st.type) {
    case T_FILE:
        // Обычный файл: вывести имя, тип, inode, размер
        printf("%s %d %d %l\n", fmtname(path), st.type, st.ino, st.size);
        break;

    case T_DIR:
        // Каталог: вывести список файлов внутри
        if (strlen(path) + 1 + DIRSIZ + 1 > sizeof(buf)) {
            printf("ls: path too long\n");
            break;
        }
        strcpy(buf, path);
        p = buf + strlen(buf);
        *p++ = '/';
        while (read(fd, &de, sizeof(de)) == sizeof(de)) {
            if (de.inum == 0)
                continue;  // пустая запись
            memmove(p, de.name, DIRSIZ);
            p[DIRSIZ] = 0;
            if (stat(buf, &st) < 0) {
                printf("ls: cannot stat %s\n", buf);
                continue;
            }
            printf("%s %d %d %d\n", fmtname(buf), st.type, st.ino, st.size);
        }
        break;
    }
    close(fd);
}

/**
 * @brief Точка входа программы ls.
 * @param argc количество аргументов
 * @param argv массив аргументов (если нет – вывести текущий каталог ".")
 * @return 0 при успехе
 */
int main(int argc, char *argv[])
{
    if (argc < 2) {
        ls(".");
        exit(0);
    }
    for (int i = 1; i < argc; i++)
        ls(argv[i]);
    exit(0);
}