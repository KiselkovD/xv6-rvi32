/**
 * @file mkdir.c
 * @brief Утилита mkdir – создание каталогов.
 *
 * Вызывает системный вызов mkdir() для каждого аргумента командной строки.
 * При ошибке выводит сообщение и завершается с кодом 1.
 *
 * Принципы ОС: системные вызовы, управление файловой системой, создание каталогов.
 *
 * @see sysfile.c (sys_mkdir), user.h
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

/**
 * @brief Точка входа программы mkdir.
 * @param argc количество аргументов
 * @param argv массив аргументов (argv[1], argv[2], ... – имена каталогов)
 * @return 0 при успехе, 1 при ошибке
 *
 * @details Если argc < 2, выводит сообщение об использовании и завершается с ошибкой.
 *          Для каждого аргумента (начиная с 1) вызывает mkdir().
 *          При первой же ошибке выводит сообщение и прекращает дальнейшие попытки.
 */
int main(int argc, char *argv[])
{
    if (argc < 2) {
        fprintf(2, "Usage: mkdir files...\n");
        exit(1);
    }

    for (int i = 1; i < argc; i++) {
        if (mkdir(argv[i]) < 0) {
            fprintf(2, "mkdir: %s failed to create\n", argv[i]);
            break;
        }
    }

    exit(0);
}