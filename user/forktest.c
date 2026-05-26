/**
 * @file forktest.c
 * @brief Тест создания множества процессов (fork).
 *
 * Пытается создать 1000 процессов (максимум NPROC=64 в ядре, поэтому
 * fork должен начать возвращать ошибку после заполнения таблицы процессов).
 * Проверяет, что wait возвращает корректные PID и что лишние wait() дают -1.
 *
 * Принципы ОС: лимиты на процессы, системные вызовы fork/wait, обработка ошибок.
 *
 * @see proc.c, sysproc.c
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define N 1000   // количество попыток форка (больше NPROC)

/**
 * @brief Вывести строку в stdout.
 * @param s строка (должна оканчиваться на '\0')
 */
void print(const char *s)
{
    write(1, s, strlen(s));
}

/**
 * @brief Выполнить тест fork.
 *
 * @details В цикле до N вызывает fork(). После каждого успешного fork
 *          дочерний процесс сразу завершается (exit(0)). Родитель продолжает.
 *          Тест проверяет, что:
 *          - после заполнения таблицы процессов fork начинает возвращать -1
 *          - wait() дожидается всех детей и не даёт лишних успешных вызовов
 */
void forktest(void)
{
    int n, pid;

    print("fork test\n");

    for (n = 0; n < N; n++) {
        pid = fork();
        if (pid < 0)
            break;
        if (pid == 0)
            exit(0);   // ребёнок сразу завершается
    }

    if (n == N) {
        print("fork claimed to work N times!\n");
        exit(1);
    }

    // Дождаться всех завершившихся детей (n штук)
    for (; n > 0; n--) {
        if (wait(0) < 0) {
            print("wait stopped early\n");
            exit(1);
        }
    }

    // Ещё один wait должен вернуть -1, т.к. детей больше нет
    if (wait(0) != -1) {
        print("wait got too many\n");
        exit(1);
    }

    print("fork test OK\n");
}

/**
 * @brief Точка входа программы forktest.
 * @return 0 при успехе
 */
int main(void)
{
    forktest();
    exit(0);
}