/**
 * @file sh.c
 * @brief Командный интерпретатор (оболочка) для xv6.
 *
 * Поддерживает:
 * - выполнение команд (EXEC)
 * - перенаправление ввода/вывода (REDIR: <, >, >>)
 * - пайпы (PIPE: |)
 * - последовательное выполнение (LIST: ;)
 * - фоновый режим (BACK: &)
 * - встроенная команда cd (меняет текущий каталог)
 *
 * Принципы ОС: fork + exec, пайпы, перенаправление файловых дескрипторов,
 * обработка синтаксиса командной строки.
 *
 * @see user.h, sysfile.c (pipe, open, dup, close, chdir)
 */

#include "kernel/types.h"
#include "user/user.h"
#include "kernel/fcntl.h"

// ============================================================================
// Типы команд
// ============================================================================

#define EXEC  1   // простая команда (программа с аргументами)
#define REDIR 2   // перенаправление ввода/вывода (<, >, >>)
#define PIPE  3   // пайп (|)
#define LIST  4   // последовательное выполнение (;)
#define BACK  5   // фоновое выполнение (&)

#define MAXARGS 10   // максимальное количество аргументов команды

// ============================================================================
// Структуры команд
// ============================================================================

/// Базовый тип команды
struct cmd {
    int type;   // тип команды (EXEC, REDIR, PIPE, LIST, BACK)
};

/// Команда EXEC: запуск программы
struct execcmd {
    int type;
    char *argv[MAXARGS];   // массив аргументов (argv[0] – имя программы)
    char *eargv[MAXARGS];  // указатели на концы аргументов (для NUL-терминации)
};

/// Команда REDIR: перенаправление потока
struct redircmd {
    int type;
    struct cmd *cmd;       // подкоманда, к которой применяется перенаправление
    char *file;            // имя файла
    char *efile;           // указатель на конец имени файла (для NUL-терминации)
    int mode;              // режим open (O_RDONLY, O_WRONLY|O_CREATE, ...)
    int fd;                // номер файлового дескриптора для перенаправления (0 или 1)
};

/// Команда PIPE: конвейер из двух команд
struct pipecmd {
    int type;
    struct cmd *left;      // левая команда (пишет в pipe)
    struct cmd *right;     // правая команда (читает из pipe)
};

/// Команда LIST: последовательное выполнение (cmd1 ; cmd2)
struct listcmd {
    int type;
    struct cmd *left;
    struct cmd *right;
};

/// Команда BACK: фоновое выполнение (cmd &)
struct backcmd {
    int type;
    struct cmd *cmd;       // команда, запускаемая в фоне
};

int fork1(void);             // обёртка fork с паникой при ошибке
void panic(char*);           // аварийное завершение оболочки
struct cmd *parsecmd(char*); // разбор командной строки

// ============================================================================
// Выполнение команды (runcmd)
// ============================================================================

/**
 * @brief Выполнить команду (рекурсивно).
 * @param cmd структура команды (может быть любой из типов)
 * @return никогда не возвращается (завершает процесс или вызывает exit)
 *
 * @details Разбирает тип команды и выполняет соответствующие действия:
 *          - EXEC: запуск программы через exec
 *          - REDIR: перенаправление дескриптора и выполнение подкоманды
 *          - PIPE: создание pipe, два fork'а, связывание через dup, ожидание
 *          - LIST: fork для левой части, wait, выполнение правой
 *          - BACK: fork для фонового выполнения
 */
void runcmd(struct cmd *cmd)
{
    int p[2];
    struct backcmd *bcmd;
    struct execcmd *ecmd;
    struct listcmd *lcmd;
    struct pipecmd *pcmd;
    struct redircmd *rcmd;

    if (cmd == 0)
        exit(1);

    switch (cmd->type) {
    default:
        panic("runcmd");

    case EXEC:
        ecmd = (struct execcmd*)cmd;
        if (ecmd->argv[0] == 0)
            exit(1);
        exec(ecmd->argv[0], ecmd->argv);
        fprintf(2, "exec %s failed\n", ecmd->argv[0]);
        break;

    case REDIR:
        rcmd = (struct redircmd*)cmd;
        close(rcmd->fd);
        if (open(rcmd->file, rcmd->mode) < 0) {
            fprintf(2, "open %s failed\n", rcmd->file);
            exit(1);
        }
        runcmd(rcmd->cmd);
        break;

    case LIST:
        lcmd = (struct listcmd*)cmd;
        if (fork1() == 0)
            runcmd(lcmd->left);
        wait(0);
        runcmd(lcmd->right);
        break;

    case PIPE:
        pcmd = (struct pipecmd*)cmd;
        if (pipe(p) < 0)
            panic("pipe");
        if (fork1() == 0) {
            // левый потомок: перенаправить stdout в pipe[1]
            close(1);
            dup(p[1]);
            close(p[0]);
            close(p[1]);
            runcmd(pcmd->left);
        }
        if (fork1() == 0) {
            // правый потомок: перенаправить stdin из pipe[0]
            close(0);
            dup(p[0]);
            close(p[0]);
            close(p[1]);
            runcmd(pcmd->right);
        }
        close(p[0]);
        close(p[1]);
        wait(0);
        wait(0);
        break;

    case BACK:
        bcmd = (struct backcmd*)cmd;
        if (fork1() == 0)
            runcmd(bcmd->cmd);
        break;
    }
    exit(0);
}

// ============================================================================
// Ввод командной строки
// ============================================================================

/**
 * @brief Прочитать строку команды с приглашением "$ ".
 * @param buf буфер для строки
 * @param nbuf размер буфера
 * @return 0 при успехе, -1 при EOF (Ctrl+D)
 */
int getcmd(char *buf, int nbuf)
{
    fprintf(2, "$ ");
    memset(buf, 0, nbuf);
    gets(buf, nbuf);
    if (buf[0] == 0)   // EOF (пользователь ввёл Ctrl+D)
        return -1;
    return 0;
}

// ============================================================================
// Главная функция оболочки
// ============================================================================

/**
 * @brief Точка входа оболочки.
 *
 * @details Открывает консоль (устройство) для дескрипторов 0,1,2,
 *          затем в бесконечном цикле читает команды, обрабатывает встроенную
 *          команду "cd", а остальное передаёт parsecmd и runcmd в дочернем процессе.
 */
int main(void)
{
    static char buf[100];
    int fd;

    // Обеспечить наличие трёх открытых файловых дескрипторов (0,1,2)
    while ((fd = open("console", O_RDWR)) >= 0) {
        if (fd >= 3) {
            close(fd);
            break;
        }
    }

    // Основной цикл обработки команд
    while (getcmd(buf, sizeof(buf)) >= 0) {
        if (buf[0] == 'c' && buf[1] == 'd' && buf[2] == ' ') {
            // Встроенная команда cd: меняет текущий каталог родительского процесса
            buf[strlen(buf) - 1] = 0;   // убрать '\n'
            if (chdir(buf + 3) < 0)
                fprintf(2, "cannot cd %s\n", buf + 3);
            continue;
        }
        if (fork1() == 0) {
            runcmd(parsecmd(buf));
        }
        wait(0);
    }
    exit(0);
}

// ============================================================================
// Вспомогательные функции: panic и fork1
// ============================================================================

/**
 * @brief Аварийное завершение оболочки (вывод сообщения в stderr и exit(1)).
 * @param s сообщение об ошибке
 */
void panic(char *s)
{
    fprintf(2, "%s\n", s);
    exit(1);
}

/**
 * @brief Вызвать fork, при ошибке – panic.
 * @return PID дочернего процесса (в родителе) или 0 (в потомке)
 */
int fork1(void)
{
    int pid = fork();
    if (pid == -1)
        panic("fork");
    return pid;
}

// ============================================================================
// Конструкторы команд
// ============================================================================

/**
 * @brief Создать команду типа EXEC.
 * @return указатель на struct cmd (фактически на struct execcmd)
 */
struct cmd* execcmd(void)
{
    struct execcmd *cmd = malloc(sizeof(*cmd));
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = EXEC;
    return (struct cmd*)cmd;
}

/**
 * @brief Создать команду перенаправления.
 * @param subcmd подкоманда
 * @param file имя файла
 * @param efile указатель на конец имени (для NUL-терминации)
 * @param mode режим open
 * @param fd файловый дескриптор для перенаправления (0 – stdin, 1 – stdout)
 * @return указатель на struct cmd
 */
struct cmd* redircmd(struct cmd *subcmd, char *file, char *efile, int mode, int fd)
{
    struct redircmd *cmd = malloc(sizeof(*cmd));
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = REDIR;
    cmd->cmd = subcmd;
    cmd->file = file;
    cmd->efile = efile;
    cmd->mode = mode;
    cmd->fd = fd;
    return (struct cmd*)cmd;
}

/**
 * @brief Создать команду пайпа.
 * @param left левая часть
 * @param right правая часть
 * @return указатель на struct cmd
 */
struct cmd* pipecmd(struct cmd *left, struct cmd *right)
{
    struct pipecmd *cmd = malloc(sizeof(*cmd));
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = PIPE;
    cmd->left = left;
    cmd->right = right;
    return (struct cmd*)cmd;
}

/**
 * @brief Создать команду последовательного выполнения (list).
 * @param left левая команда
 * @param right правая команда
 * @return указатель на struct cmd
 */
struct cmd* listcmd(struct cmd *left, struct cmd *right)
{
    struct listcmd *cmd = malloc(sizeof(*cmd));
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = LIST;
    cmd->left = left;
    cmd->right = right;
    return (struct cmd*)cmd;
}

/**
 * @brief Создать команду фонового выполнения.
 * @param subcmd подкоманда
 * @return указатель на struct cmd
 */
struct cmd* backcmd(struct cmd *subcmd)
{
    struct backcmd *cmd = malloc(sizeof(*cmd));
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = BACK;
    cmd->cmd = subcmd;
    return (struct cmd*)cmd;
}

// ============================================================================
// Лексический и синтаксический анализ
// ============================================================================

char whitespace[] = " \t\r\n\v";
char symbols[] = "<|>&;()";

/**
 * @brief Извлечь следующий токен из строки.
 * @param ps указатель на текущую позицию (обновляется)
 * @param es указатель на конец строки
 * @param q если не NULL, сюда записывается начало токена
 * @param eq если не NULL, сюда записывается конец токена
 * @return тип токена: 0 – конец строки, 'a' – слово (имя файла/аргумент),
 *         '|', '&', ';', '(', ')', '<', '>', '+' (>>)
 */
int gettoken(char **ps, char *es, char **q, char **eq)
{
    char *s;
    int ret;

    s = *ps;
    // пропустить пробелы
    while (s < es && strchr(whitespace, *s))
        s++;
    if (q)
        *q = s;
    ret = *s;
    switch (*s) {
    case 0:
        break;
    case '|':
    case '(':
    case ')':
    case ';':
    case '&':
    case '<':
        s++;
        break;
    case '>':
        s++;
        if (*s == '>') {
            ret = '+';
            s++;
        }
        break;
    default:
        ret = 'a';
        while (s < es && !strchr(whitespace, *s) && !strchr(symbols, *s))
            s++;
        break;
    }
    if (eq)
        *eq = s;

    // пропустить пробелы после токена
    while (s < es && strchr(whitespace, *s))
        s++;
    *ps = s;
    return ret;
}

/**
 * @brief Проверить, совпадает ли следующий токен с одним из символов toks.
 * @param ps указатель на текущую позицию
 * @param es конец строки
 * @param toks строка с возможными символами (например, "|&;")
 * @return 1 – если следующий символ (после пробелов) есть в toks, иначе 0
 */
int peek(char **ps, char *es, char *toks)
{
    char *s = *ps;
    while (s < es && strchr(whitespace, *s))
        s++;
    *ps = s;
    return *s && strchr(toks, *s);
}

struct cmd *parseline(char**, char*);
struct cmd *parsepipe(char**, char*);
struct cmd *parseexec(char**, char*);
struct cmd *nulterminate(struct cmd*);

/**
 * @brief Разобрать всю командную строку.
 * @param s строка
 * @return структура команды
 */
struct cmd* parsecmd(char *s)
{
    char *es = s + strlen(s);
    struct cmd *cmd = parseline(&s, es);
    peek(&s, es, "");
    if (s != es) {
        fprintf(2, "leftovers: %s\n", s);
        panic("syntax");
    }
    nulterminate(cmd);
    return cmd;
}

/**
 * @brief Разобрать строку с учётом ';' и '&'.
 * @param ps указатель на позицию
 * @param es конец строки
 * @return команда
 */
struct cmd* parseline(char **ps, char *es)
{
    struct cmd *cmd = parsepipe(ps, es);
    while (peek(ps, es, "&")) {
        gettoken(ps, es, 0, 0);
        cmd = backcmd(cmd);
    }
    if (peek(ps, es, ";")) {
        gettoken(ps, es, 0, 0);
        cmd = listcmd(cmd, parseline(ps, es));
    }
    return cmd;
}

/**
 * @brief Разобрать пайп (команды, разделённые '|').
 * @param ps указатель на позицию
 * @param es конец строки
 * @return команда
 */
struct cmd* parsepipe(char **ps, char *es)
{
    struct cmd *cmd = parseexec(ps, es);
    if (peek(ps, es, "|")) {
        gettoken(ps, es, 0, 0);
        cmd = pipecmd(cmd, parsepipe(ps, es));
    }
    return cmd;
}

/**
 * @brief Добавить перенаправления к команде.
 * @param cmd текущая команда
 * @param ps указатель на позицию
 * @param es конец строки
 * @return команда с добавленными перенаправлениями
 */
struct cmd* parseredirs(struct cmd *cmd, char **ps, char *es)
{
    int tok;
    char *q, *eq;

    while (peek(ps, es, "<>")) {
        tok = gettoken(ps, es, 0, 0);
        if (gettoken(ps, es, &q, &eq) != 'a')
            panic("missing file for redirection");
        switch (tok) {
        case '<':
            cmd = redircmd(cmd, q, eq, O_RDONLY, 0);
            break;
        case '>':
            cmd = redircmd(cmd, q, eq, O_WRONLY | O_CREATE, 1);
            break;
        case '+':   // >>
            cmd = redircmd(cmd, q, eq, O_WRONLY | O_CREATE, 1);
            break;
        }
    }
    return cmd;
}

/**
 * @brief Разобрать блок в скобках "( ... )".
 * @param ps указатель на позицию
 * @param es конец строки
 * @return команда
 */
struct cmd* parseblock(char **ps, char *es)
{
    if (!peek(ps, es, "("))
        panic("parseblock");
    gettoken(ps, es, 0, 0);
    struct cmd *cmd = parseline(ps, es);
    if (!peek(ps, es, ")"))
        panic("syntax - missing )");
    gettoken(ps, es, 0, 0);
    cmd = parseredirs(cmd, ps, es);
    return cmd;
}

/**
 * @brief Разобрать простую команду (программа с аргументами).
 * @param ps указатель на позицию
 * @param es конец строки
 * @return команда
 */
struct cmd* parseexec(char **ps, char *es)
{
    char *q, *eq;
    int tok, argc;
    struct execcmd *cmd;
    struct cmd *ret;

    if (peek(ps, es, "("))
        return parseblock(ps, es);

    ret = execcmd();
    cmd = (struct execcmd*)ret;

    argc = 0;
    ret = parseredirs(ret, ps, es);
    while (!peek(ps, es, "|)&;")) {
        if ((tok = gettoken(ps, es, &q, &eq)) == 0)
            break;
        if (tok != 'a')
            panic("syntax");
        cmd->argv[argc] = q;
        cmd->eargv[argc] = eq;
        argc++;
        if (argc >= MAXARGS)
            panic("too many args");
        ret = parseredirs(ret, ps, es);
    }
    cmd->argv[argc] = 0;
    cmd->eargv[argc] = 0;
    return ret;
}

/**
 * @brief Заменить все указатели eargv на NUL-терминаторы (завершить строки).
 * @param cmd команда
 * @return тот же cmd
 */
struct cmd* nulterminate(struct cmd *cmd)
{
    struct backcmd *bcmd;
    struct execcmd *ecmd;
    struct listcmd *lcmd;
    struct pipecmd *pcmd;
    struct redircmd *rcmd;

    if (cmd == 0)
        return 0;

    switch (cmd->type) {
    case EXEC:
        ecmd = (struct execcmd*)cmd;
        for (int i = 0; ecmd->argv[i]; i++)
            *ecmd->eargv[i] = 0;
        break;
    case REDIR:
        rcmd = (struct redircmd*)cmd;
        nulterminate(rcmd->cmd);
        *rcmd->efile = 0;
        break;
    case PIPE:
        pcmd = (struct pipecmd*)cmd;
        nulterminate(pcmd->left);
        nulterminate(pcmd->right);
        break;
    case LIST:
        lcmd = (struct listcmd*)cmd;
        nulterminate(lcmd->left);
        nulterminate(lcmd->right);
        break;
    case BACK:
        bcmd = (struct backcmd*)cmd;
        nulterminate(bcmd->cmd);
        break;
    }
    return cmd;
}