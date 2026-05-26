/**
 * @file grep.c
 * @brief Утилита grep – поиск строк, соответствующих регулярному выражению.
 *
 * Поддерживает простейшие операторы: ^ (начало строки), . (любой символ),
 * * (0 или более повторений предыдущего символа), $ (конец строки).
 * Реализует алгоритм поиска из книги Кернигана и Пайка "The Practice of Programming".
 *
 * Принципы ОС: системные вызовы read/write/open/close, обработка строк,
 * работа с файлами.
 *
 * @see user.h, sysfile.c
 */

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

char buf[1024];   // буфер для чтения данных из файла
int match(char*, char*);   // поиск регулярного выражения в строке

/**
 * @brief Поиск строк, соответствующих pattern, в файле fd.
 * @param pattern регулярное выражение
 * @param fd файловый дескриптор (0 – stdin)
 *
 * @details Читает файл блоками, разбивает на строки по '\n',
 *          проверяет каждую строку на соответствие pattern и выводит
 *          совпавшие строки в stdout.
 */
void grep(char *pattern, int fd)
{
    int n, m;
    char *p, *q;

    m = 0;
    while ((n = read(fd, buf + m, sizeof(buf) - m - 1)) > 0) {
        m += n;
        buf[m] = '\0';
        p = buf;
        while ((q = strchr(p, '\n')) != 0) {
            *q = 0;   // временно заменяем '\n' на '\0'
            if (match(pattern, p)) {
                *q = '\n';
                write(1, p, q + 1 - p);
            }
            p = q + 1;
        }
        if (m > 0) {
            m -= p - buf;
            memmove(buf, p, m);
        }
    }
}

/**
 * @brief Точка входа программы grep.
 * @param argc количество аргументов
 * @param argv массив аргументов (argv[1] – pattern, argv[2..] – файлы)
 * @return 0 при успехе, 1 при ошибке
 */
int main(int argc, char *argv[])
{
    int fd, i;
    char *pattern;

    if (argc <= 1) {
        fprintf(2, "usage: grep pattern [file ...]\n");
        exit(1);
    }
    pattern = argv[1];

    if (argc <= 2) {
        grep(pattern, 0);   // читать из stdin
        exit(0);
    }

    for (i = 2; i < argc; i++) {
        if ((fd = open(argv[i], 0)) < 0) {
            printf("grep: cannot open %s\n", argv[i]);
            exit(1);
        }
        grep(pattern, fd);
        close(fd);
    }
    exit(0);
}

// ============================================================================
// Реализация поиска по регулярному выражению (Керниган и Пайк)
// ============================================================================

int matchhere(char*, char*);
int matchstar(int, char*, char*);

/**
 * @brief Проверить, соответствует ли текст регулярному выражению.
 * @param re регулярное выражение
 * @param text строка для проверки
 * @return 1 – соответствует, 0 – нет
 */
int match(char *re, char *text)
{
    if (re[0] == '^')
        return matchhere(re + 1, text);
    do {   // пробуем все позиции в строке
        if (matchhere(re, text))
            return 1;
    } while (*text++ != '\0');
    return 0;
}

/**
 * @brief Проверить, соответствует ли начало текста выражению (без ^).
 * @param re регулярное выражение
 * @param text текст
 * @return 1 – соответствует, 0 – нет
 */
int matchhere(char *re, char *text)
{
    if (re[0] == '\0')
        return 1;
    if (re[1] == '*')
        return matchstar(re[0], re + 2, text);
    if (re[0] == '$' && re[1] == '\0')
        return *text == '\0';
    if (*text != '\0' && (re[0] == '.' || re[0] == *text))
        return matchhere(re + 1, text + 1);
    return 0;
}

/**
 * @brief Обработка конструкции c* (ноль или более повторений символа c).
 * @param c символ (или '.' для любого)
 * @param re остаток выражения после '*'
 * @param text текст
 * @return 1 – соответствует, 0 – нет
 */
int matchstar(int c, char *re, char *text)
{
    do {   // ноль или более повторений
        if (matchhere(re, text))
            return 1;
    } while (*text != '\0' && (*text++ == c || c == '.'));
    return 0;
}