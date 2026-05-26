/**
 * @file ln.c
 * @brief Утилита ln – создание жёсткой ссылки на файл.
 *
 * Вызывает системный вызов link(old, new) для создания дополнительного имени
 * (жёсткой ссылки) для существующего файла. Принимает ровно два аргумента.
 *
 * Принципы ОС: файловые системы, жёсткие ссылки, системный вызов link.
 *
 * @see sysfile.c (sys_link), fs.c (link)
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

/**
 * @brief Точка входа программы ln.
 * @param argc количество аргументов (должно быть 3)
 * @param argv массив аргументов (argv[1] – существующий файл, argv[2] – новая ссылка)
 * @return 0 при успехе, 1 при ошибке
 *
 * @details Проверяет, что передано ровно 3 аргумента (включая имя программы).
 *          Вызывает link(), при ошибке выводит сообщение.
 */
int main(int argc, char *argv[])
{
    if (argc != 3) {
        fprintf(2, "Usage: ln old new\n");
        exit(1);
    }
    if (link(argv[1], argv[2]) < 0) {
        fprintf(2, "link %s %s: failed\n", argv[1], argv[2]);
    }
    exit(0);
}