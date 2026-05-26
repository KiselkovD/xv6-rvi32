/**
 * @file stressfs.c
 * @brief Тест для выявления состояний гонки (race conditions) в файловой системе.
 *
 * Создаёт несколько процессов (до 4), каждый записывает 20 блоков данных
 * в свой файл (stressfs0..stressfs3), затем читает их обратно.
 * Тест помогает обнаружить ошибки синхронизации в драйвере диска или журнале.
 *
 * Принципы ОС: многопроцессность, параллельный доступ к ФС, состояния гонки.
 *
 * @see fs.c, log.c, bio.c
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fs.h"
#include "kernel/fcntl.h"

/**
 * @brief Точка входа программы stressfs.
 * @param argc количество аргументов (не используется)
 * @param argv массив аргументов (не используется)
 * @return 0 при успешном завершении
 *
 * @details Создаёт цепочку из 4 процессов (каждый fork() порождает нового,
 *          но только один из них продолжает, остальные выходят из цикла).
 *          Каждый процесс работает со своим файлом stressfsN (N = 0..3),
 *          записывает 20 блоков по 512 байт, затем читает их обратно.
 */
int main(int argc, char *argv[])
{
    int fd, i;
    char path[] = "stressfs0";
    char data[512];

    printf("stressfs starting\n");
    memset(data, 'a', sizeof(data));

    // Создаём до 4 процессов.
    // Каждый fork(): если fork() > 0 – родитель, выходим из цикла.
    // В итоге получится 4 процесса, каждый со своим индексом i.
    for (i = 0; i < 4; i++) {
        if (fork() > 0)
            break;
    }

    printf("write %d\n", i);

    // Меняем последний символ имени файла: stressfs0, stressfs1, ...
    path[8] += i;
    fd = open(path, O_CREATE | O_RDWR);
    for (i = 0; i < 20; i++) {
        // (закомментированная отладочная печать)
        // printf(fd, "%d\n", i);
        write(fd, data, sizeof(data));
    }
    close(fd);

    printf("read\n");

    fd = open(path, O_RDONLY);
    for (i = 0; i < 20; i++) {
        read(fd, data, sizeof(data));
    }
    close(fd);

    wait(0);   // дождаться завершения всех потомков
    exit(0);
}