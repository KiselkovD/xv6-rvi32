/**
 * @file kalloc.c
 * @brief Аллокатор физической памяти (страницы по 4096 байт).
 *
 * Выделяет и освобождает целые страницы физической памяти.
 * Используется для пользовательских процессов, стеков ядра,
 * страниц таблиц страниц и буферов каналов (pipe).
 *
 * Принципы ОС: управление физической памятью, список свободных страниц,
 * защита через спин-блокировку.
 *
 * @see vm.c, proc.c, pipe.c
 */

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end);

extern char end[];   // первый адрес после ядра (определён в kernel.ld)

/**
 * @brief Структура элемента списка свободных страниц.
 */
struct run {
    struct run *next;   // указатель на следующую свободную страницу
};

/**
 * @brief Глобальное состояние аллокатора физической памяти.
 */
struct {
    struct spinlock lock;   // спин-блокировка для защиты freelist
    struct run *freelist;   // односвязный список свободных страниц
} kmem;

/**
 * @brief Инициализация аллокатора.
 */
void kinit()
{
    initlock(&kmem.lock, "kmem");
    freerange(end, (void*)PHYSTOP);
}

/**
 * @brief Добавить диапазон физических страниц в свободный список.
 * @param pa_start начальный адрес (выравнивается вверх)
 * @param pa_end конечный адрес (не включается)
 */
void freerange(void *pa_start, void *pa_end)
{
    char *p;
    p = (char*)PGROUNDUP((uint32)pa_start);   // округление до границы страницы
    for (; p + PGSIZE <= (char*)pa_end; p += PGSIZE) {
        kfree(p);
    }
}

/**
 * @brief Освободить страницу физической памяти.
 * @param pa физический адрес страницы (должен быть выровнен)
 *
 * @details Заполняет страницу мусором (0x01) для обнаружения висячих ссылок,
 *          затем добавляет её в начало списка свободных страниц.
 */
void kfree(void *pa)
{
    struct run *r;

    // Проверка: страница выровнена, находится в допустимом диапазоне
    if (((uint32)pa % PGSIZE) != 0 || (char*)pa < end || (uint32)pa >= PHYSTOP)
        panic("kfree");

    // Заполнение мусором (байт 1)
    memset(pa, 1, PGSIZE);

    r = (struct run*)pa;

    acquire(&kmem.lock);
    r->next = kmem.freelist;
    kmem.freelist = r;
    release(&kmem.lock);
}

/**
 * @brief Выделить одну физическую страницу.
 * @return указатель на страницу (физический адрес в прямом отображении)
 *         или 0, если память закончилась.
 *
 * @details Заполняет страницу мусором (0x05) и удаляет её из списка свободных.
 */
void *kalloc(void)
{
    struct run *r;

    acquire(&kmem.lock);
    r = kmem.freelist;
    if (r)
        kmem.freelist = r->next;
    release(&kmem.lock);

    if (r)
        memset((char*)r, 5, PGSIZE);   // заполнить мусором (байт 5)
    return (void*)r;
}