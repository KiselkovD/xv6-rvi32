/**
 * @file init.c
 * @brief Первый пользовательский процесс (init) – родитель всех процессов.
 *
 * Создаёт консольное устройство, запускает оболочку (sh) и перезапускает её
 * при завершении. Также принимает осиротевшие процессы (reparenting).
 *
 * Принципы ОС: процесс init, перезапуск оболочки, обработка осиротевших процессов.
 *
 * @see userinit() в proc.c, sh.c
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fcntl.h"

// Аргументы для exec() оболочки
char *argv[] = { "sh", 0 };

/**
 * @brief Точка входа процесса init.
 *
 * @details Создаёт файл устройства /dev/console (если его нет), открывает его
 *          как stdin, stdout, stderr (через dup), затем в бесконечном цикле
 *          запускает оболочку sh, перезапуская её при завершении.
 *
 * @return никогда не возвращается (бесконечный цикл)
 */
int main(void)
{
    int pid, wpid;

    // Попытаться открыть консоль (устройство 1:1)
    if (open("console", O_RDWR) < 0) {
        // Если консоли нет – создать специальный файл устройства
        mknod("console", 1, 1);
        open("console", O_RDWR);
    }
    // Дублировать дескриптор 0 (stdin) для stdout (1) и stderr (2)
    dup(0);  // stdout
    dup(0);  // stderr

    // Бесконечный цикл перезапуска оболочки
    for (;;) {
        printf("init: starting sh\n");
        pid = fork();
        if (pid < 0) {
            printf("init: fork failed\n");
            exit(1);
        }
        if (pid == 0) {
            // Дочерний процесс – запустить sh
            exec("sh", argv);
            printf("init: exec sh failed\n");
            exit(1);
        }
        // Родитель (init) ждёт завершения дочернего процесса
        while ((wpid = wait(0)) >= 0 && wpid != pid) {
            // Игнорируем осиротевших детей (они уже переподчинены init)
            // printf("zombie!\n");
        }
    }
}