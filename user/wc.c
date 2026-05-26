/**
 * @file wc.c
 * @brief Утилита wc – подсчёт строк, слов и байт в файле.
 *
 * Выводит количество строк, слов и байт для каждого указанного файла
 * (или для стандартного ввода, если файлы не заданы).
 * Словом считается последовательность символов, не являющихся пробельными.
 *
 * Принципы ОС: системные вызовы read/open/close, обработка файлов,
 * стандартный ввод-вывод.
 *
 * @see user.h, sysfile.c
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

char buf[512];   // буфер для чтения данных

/**
 * @brief Подсчитать статистику для файлового дескриптора.
 * @param fd открытый файловый дескриптор
 * @param name имя файла (для вывода)
 *
 * @details Читает файл блоками до 512 байт, подсчитывает:
 *          - количество строк (l)
 *          - количество слов (w) – последовательности непробельных символов
 *          - количество байт (c)
 *          Результат выводит в формате "l w c name".
 */
void wc(int fd, char *name)
{
    int n;
    int l = 0, w = 0, c = 0;
    int inword = 0;

    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n; i++) {
            c++;                         // увеличить счётчик байт
            if (buf[i] == '\n')
                l++;                     // новая строка
            if (strchr(" \r\t\n\v", buf[i])) {
                inword = 0;              // конец слова
            } else if (!inword) {
                w++;                     // начало нового слова
                inword = 1;
            }
        }
    }
    if (n < 0) {
        printf("wc: read error\n");
        exit(1);
    }
    printf("%d %d %d %s\n", l, w, c, name);
}

/**
 * @brief Точка входа программы wc.
 * @param argc количество аргументов
 * @param argv массив аргументов (если нет аргументов – читать stdin)
 * @return 0 при успехе, 1 при ошибке
 *
 * @details Если argc == 1, вызывает wc(0, "") – чтение из stdin.
 *          Иначе открывает каждый указанный файл и вызывает wc() для него.
 */
int main(int argc, char *argv[])
{
    if (argc <= 1) {
        wc(0, "");
        exit(0);
    }

    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], 0);
        if (fd < 0) {
            printf("wc: cannot open %s\n", argv[i]);
            exit(1);
        }
        wc(fd, argv[i]);
        close(fd);
    }
    exit(0);
}