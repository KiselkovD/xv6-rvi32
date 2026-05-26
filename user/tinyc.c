/**
 * @file tinyc.c
 * @brief Мини-компилятор языка C (подмножество) для xv6.
 *
 * Программа читает исходный код из stdin или из аргумента командной строки,
 * выполняет лексический, синтаксический анализ, генерирует байт-код для
 * встроенной виртуальной машины, а затем исполняет его.
 *
 * Поддерживаемые конструкции:
 * - переменные: a-z (26 глобальных переменных)
 * - целые константы
 * - операции: +, -, <, = (присваивание)
 * - управляющие конструкции: if, if-else, while, do-while
 * - составные операторы { ... }, последовательности (;), пустые операторы
 *
 * Принципы ОС: компиляция «на лету», виртуальная машина, ввод-вывод.
 *
 * @see user.h, ulib.c
 */

#include "kernel/types.h"
#include "user/user.h"

// ============================================================================
// Лексический анализатор (Lexer)
// ============================================================================

/** @brief Типы лексем (токенов). */
enum {
    DO_SYM,    // ключевое слово "do"
    ELSE_SYM,  // "else"
    IF_SYM,    // "if"
    WHILE_SYM, // "while"
    LBRA,      // '{'
    RBRA,      // '}'
    LPAR,      // '('
    RPAR,      // ')'
    PLUS,      // '+'
    MINUS,     // '-'
    LESS,      // '<'
    SEMI,      // ';'
    EQUAL,     // '='
    INT,       // целочисленная константа
    ID,        // идентификатор (буква a-z)
    EOI        // конец входного потока
};

char *words[] = { "do", "else", "if", "while", 0 };   // ключевые слова

int ch = ' ';           // текущий символ
int sym;                // текущая лексема
int int_val;            // значение целочисленной лексемы
char id_name[100];      // имя идентификатора (для ID)

static char *input_ptr = 0;   // указатель на строку (если задана в аргументе)

/** @brief Сообщить об ошибке синтаксиса и завершить программу. */
void syntax_error(void)
{
    printf("syntax error\n");
    exit(1);
}

/** @brief Прочитать следующий символ из источника (stdin или строки). */
void next_ch(void)
{
    if (input_ptr) {
        ch = *input_ptr ? *input_ptr++ : -1;
    } else {
        if (read(0, &ch, 1) != 1)
            ch = -1;
    }
}

/** @brief Прочитать следующую лексему. */
void next_sym(void)
{
again:
    switch (ch) {
        case ' ': case '\n': case '\r': case '\t':
            next_ch();
            goto again;   // пропустить пробельные символы
        case -1:
            sym = EOI;
            break;
        case '{': next_ch(); sym = LBRA; break;
        case '}': next_ch(); sym = RBRA; break;
        case '(': next_ch(); sym = LPAR; break;
        case ')': next_ch(); sym = RPAR; break;
        case '+': next_ch(); sym = PLUS; break;
        case '-': next_ch(); sym = MINUS; break;
        case '<': next_ch(); sym = LESS; break;
        case ';': next_ch(); sym = SEMI; break;
        case '=': next_ch(); sym = EQUAL; break;
        default:
            if (ch >= '0' && ch <= '9') {
                int_val = 0;
                while (ch >= '0' && ch <= '9') {
                    int_val = int_val * 10 + (ch - '0');
                    next_ch();
                }
                sym = INT;
            } else if (ch >= 'a' && ch <= 'z') {
                int i = 0;
                while ((ch >= 'a' && ch <= 'z') || ch == '_') {
                    id_name[i++] = ch;
                    next_ch();
                }
                id_name[i] = '\0';
                sym = 0;
                // ищем ключевое слово
                while (words[sym] != 0 && strcmp(words[sym], id_name) != 0)
                    sym++;
                if (words[sym] == 0) {
                    // не ключевое слово
                    if (id_name[1] == '\0')   // односимвольное имя? тогда это переменная
                        sym = ID;
                    else
                        syntax_error();
                }
            } else {
                syntax_error();
            }
    }
}

// ============================================================================
// Синтаксический анализатор (Parser) и абстрактное синтаксическое дерево (AST)
// ============================================================================

/** @brief Типы узлов AST. */
enum {
    VAR,    // переменная (a-z)
    CST,    // целочисленная константа
    ADD,    // бинарное сложение
    SUB,    // бинарное вычитание
    LT,     // сравнение < (возвращает 0 или 1)
    SET,    // присваивание (переменная = выражение)
    IF1,    // условный оператор без else
    IF2,    // условный оператор с else
    WHILE,  // цикл while
    DO,     // цикл do-while
    EMPTY,  // пустой оператор
    SEQ,    // последовательность операторов
    EXPR,   // выражение (результат отбрасывается)
    PROG    // программа (корень)
};

/**
 * @brief Узел AST.
 * @param kind тип узла
 * @param o1,o2,o3 потомки (для бинарных операций, условных переходов и пр.)
 * @param val значение (индекс переменной для VAR, константа для CST)
 */
struct node {
    int kind;
    struct node *o1, *o2, *o3;
    int val;
};
typedef struct node node;

/** @brief Создать новый узел AST. */
node *new_node(int k)
{
    node *x = (node*)malloc(sizeof(node));
    x->kind = k;
    return x;
}

node *paren_expr(void);   // forward declaration

/** @brief Разобрать терм (переменная, константа или выражение в скобках). */
node *term(void)
{
    node *x;
    if (sym == ID) {
        x = new_node(VAR);
        x->val = id_name[0] - 'a';   // индекс переменной 0..25
        next_sym();
    } else if (sym == INT) {
        x = new_node(CST);
        x->val = int_val;
        next_sym();
    } else {
        x = paren_expr();
    }
    return x;
}

/** @brief Разобрать сумму (слева ассоциативно, + и -). */
node *sum(void)
{
    node *t, *x = term();
    while (sym == PLUS || sym == MINUS) {
        t = x;
        x = new_node(sym == PLUS ? ADD : SUB);
        next_sym();
        x->o1 = t;
        x->o2 = term();
    }
    return x;
}

/** @brief Разобрать сравнение (<). */
node *test(void)
{
    node *t, *x = sum();
    if (sym == LESS) {
        t = x;
        x = new_node(LT);
        next_sym();
        x->o1 = t;
        x->o2 = sum();
    }
    return x;
}

/** @brief Разобрать выражение (возможно, с присваиванием). */
node *expr(void)
{
    node *t, *x;
    if (sym != ID)
        return test();
    x = test();
    if (x->kind == VAR && sym == EQUAL) {
        t = x;
        x = new_node(SET);
        next_sym();
        x->o1 = t;
        x->o2 = expr();
    }
    return x;
}

/** @brief Разобрать выражение в скобках. */
node *paren_expr(void)
{
    node *x;
    if (sym == LPAR)
        next_sym();
    else
        syntax_error();
    x = expr();
    if (sym == RPAR)
        next_sym();
    else
        syntax_error();
    return x;
}

/** @brief Разобрать оператор (statement). */
node *statement(void)
{
    node *t, *x;
    if (sym == IF_SYM) {
        x = new_node(IF1);
        next_sym();
        x->o1 = paren_expr();
        x->o2 = statement();
        if (sym == ELSE_SYM) {
            x->kind = IF2;
            next_sym();
            x->o3 = statement();
        }
    } else if (sym == WHILE_SYM) {
        x = new_node(WHILE);
        next_sym();
        x->o1 = paren_expr();
        x->o2 = statement();
    } else if (sym == DO_SYM) {
        x = new_node(DO);
        next_sym();
        x->o1 = statement();
        if (sym == WHILE_SYM)
            next_sym();
        else
            syntax_error();
        x->o2 = paren_expr();
        if (sym == SEMI)
            next_sym();
        else
            syntax_error();
    } else if (sym == SEMI) {
        x = new_node(EMPTY);
        next_sym();
    } else if (sym == LBRA) {
        x = new_node(EMPTY);
        next_sym();
        while (sym != RBRA) {
            t = x;
            x = new_node(SEQ);
            x->o1 = t;
            x->o2 = statement();
        }
        next_sym();
    } else {
        x = new_node(EXPR);
        x->o1 = expr();
        if (sym == SEMI)
            next_sym();
        else
            syntax_error();
    }
    return x;
}

/** @brief Разобрать программу. */
node *program(void)
{
    node *x = new_node(PROG);
    next_sym();
    x->o1 = statement();
    if (sym != EOI)
        syntax_error();
    return x;
}

// ============================================================================
// Генератор байт-кода
// ============================================================================

/** @brief Коды операций виртуальной машины. */
enum {
    IFETCH,   // загрузить значение глобальной переменной на стек
    ISTORE,   // сохранить значение со стека в глобальную переменную
    IPUSH,    // поместить константу на стек
    IPOP,     // удалить верхушку стека (результат выражения не используется)
    IADD,     // сложить два верхних элемента стека
    ISUB,     // вычесть
    ILT,      // < (меньше)
    JZ,       // переход, если верхушка стека == 0
    JNZ,      // переход, если верхушка стека != 0
    JMP,      // безусловный переход
    HALT      // останов
};

typedef unsigned char code;   // тип байта кода
code object[1000];            // область сгенерированного кода
code *here = object;          // указатель текущей позиции в коде

/** @brief Записать байт в код. */
void g(code c) { *here++ = c; }

/** @brief Зарезервировать место для будущего байта (обычно для адреса перехода). */
code *hole(void) { return here++; }

/**
 * @brief Заполнить «дырку» относительным смещением.
 * @param src указатель на место, куда записать смещение
 * @param dst текущий указатель (here) – цель перехода
 */
void fix(code *src, code *dst) { *src = dst - src; }

/**
 * @brief Рекурсивная генерация кода из AST.
 * @param x узел AST
 */
void c(node *x)
{
    code *p1, *p2;
    switch (x->kind) {
        case VAR:   g(IFETCH); g(x->val); break;
        case CST:   g(IPUSH);  g(x->val); break;
        case ADD:   c(x->o1); c(x->o2); g(IADD); break;
        case SUB:   c(x->o1); c(x->o2); g(ISUB); break;
        case LT:    c(x->o1); c(x->o2); g(ILT); break;
        case SET:   c(x->o2); g(ISTORE); g(x->o1->val); break;
        case IF1:   c(x->o1); g(JZ); p1 = hole(); c(x->o2); fix(p1, here); break;
        case IF2:   c(x->o1); g(JZ); p1 = hole(); c(x->o2); g(JMP); p2 = hole();
                    fix(p1, here); c(x->o3); fix(p2, here); break;
        case WHILE: p1 = here; c(x->o1); g(JZ); p2 = hole(); c(x->o2);
                    g(JMP); fix(hole(), p1); fix(p2, here); break;
        case DO:    p1 = here; c(x->o1); c(x->o2); g(JNZ); fix(hole(), p1); break;
        case EMPTY: break;
        case SEQ:   c(x->o1); c(x->o2); break;
        case EXPR:  c(x->o1); g(IPOP); break;
        case PROG:  c(x->o1); g(HALT); break;
    }
}

// ============================================================================
// Виртуальная машина (интерпретатор байт-кода)
// ============================================================================

int globals[26];   // глобальные переменные (a-z)

/** @brief Запустить выполнение сгенерированного кода. */
void run(void)
{
    int stack[1000], *sp = stack;
    code *pc = object;
again:
    switch (*pc++) {
        case IFETCH: *sp++ = globals[*pc++]; goto again;
        case ISTORE: globals[*pc++] = sp[-1]; goto again;
        case IPUSH:  *sp++ = *pc++; goto again;
        case IPOP:   --sp; goto again;
        case IADD:   sp[-2] = sp[-2] + sp[-1]; --sp; goto again;
        case ISUB:   sp[-2] = sp[-2] - sp[-1]; --sp; goto again;
        case ILT:    sp[-2] = sp[-2] < sp[-1]; --sp; goto again;
        case JMP:    pc += *pc; goto again;
        case JZ:     if (*--sp == 0) pc += *pc; else pc++; goto again;
        case JNZ:    if (*--sp != 0) pc += *pc; else pc++; goto again;
        case HALT:   return;
    }
}

// ============================================================================
// Главная функция
// ============================================================================

/**
 * @brief Точка входа компилятора.
 * @param argc количество аргументов
 * @param argv массив аргументов (argv[1] – необязательная строка с программой)
 * @return 0 при успешном завершении
 */
int main(int argc, char *argv[])
{
    if (argc > 1) {
        // читаем программу из аргумента командной строки
        input_ptr = argv[1];
    }
    next_ch();                     // инициализация лексера
    c(program());                  // парсинг и генерация кода
    for (int i = 0; i < 26; i++)
        globals[i] = 0;            // обнулить переменные
    run();                         // выполнить
    for (int i = 0; i < 26; i++) {
        if (globals[i] != 0)
            printf("%c = %d\n", 'a' + i, globals[i]);
    }
    exit(0);
}