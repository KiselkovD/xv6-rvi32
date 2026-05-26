/**
 * @file cat.c
 * @brief Утилита cat – вывод содержимого файлов в стандартный вывод (stdout).
 *
 * Если аргументы не указаны, читает из stdin. Иначе выводит каждый указанный файл.
 * При ошибках чтения или записи выдаёт сообщение и завершается с кодом 1.
 *
 * Принципы ОС: системные вызовы read/write, файловые дескрипторы, обработка ошибок.
 *
 * @see user.h, sysfile.c
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

char buf[512];   // буфер для чтения данных

/**
 * @brief Вывести содержимое файлового дескриптора fd в stdout (дескриптор 1).
 * @param fd открытый файловый дескриптор
 * @details Читает блоками по 512 байт и записывает в stdout, пока не достигнут конец файла.
 *          При ошибке записи или чтения выводит сообщение и завершает процесс.
 */
void cat(int fd)
{
    int n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        if (write(1, buf, n) != n) {
            printf("cat: write error\n");
            exit(1);
        }
    }
    if (n < 0) {
        printf("cat: read error\n");
        exit(1);
    }
}

/**
 * @brief Точка входа программы cat.
 * @param argc количество аргументов командной строки
 * @param argv массив аргументов
 * @return 0 при успешном завершении, 1 при ошибке
 *
 * @details Если argc == 1, читает из stdin (файловый дескриптор 0).
 *          Иначе открывает каждый указанный файл и вызывает cat() для него.
 */
int main(int argc, char *argv[])
{
    int fd, i;

    if (argc <= 1) {
        cat(0);   // читать из stdin
        exit(0);  // на самом деле exit(0) не достигается, но для единообразия
    }

    for (i = 1; i < argc; i++) {
        if ((fd = open(argv[i], 0)) < 0) {
            printf("cat: cannot open %s\n", argv[i]);
            exit(1);
        }
        cat(fd);
        close(fd);
    }
    exit(0);
}