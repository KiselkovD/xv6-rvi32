/**
 * @file vm.c
 * @brief Управление виртуальной памятью (таблицы страниц, отображение, копирование).
 *
 * Реализует:
 * - таблицу страниц ядра (kvminit, kvmmap, kvmpa)
 * - работу с пользовательскими таблицами страниц (uvmcreate, uvmalloc, uvmdealloc, uvmfree)
 * - отображение страниц (mappages) и удаление отображений (uvmunmap)
 * - копирование памяти при fork (uvmcopy)
 * - копирование данных между ядром и пользователем (copyout, copyin, copyinstr)
 *
 * Принципы ОС: виртуальная память, страничная адресация (Sv32),
 * изоляция процессов, защита памяти.
 *
 * @see riscv.h, kalloc.c, exec.c, proc.c
 */

#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"

// ============================================================================
// Таблица страниц ядра (прямое отображение)
// ============================================================================

pagetable_t kernel_pagetable;          // корень таблицы страниц ядра

extern char etext[];                   // конец секции .text (из kernel.ld)
extern char trampoline[];              // код trampoline (из trampoline.S)

// Прототип функции walk для использования в kvmpa
static pte_t *walk(pagetable_t, uint32, int);

/**
 * @brief Создать прямую таблицу страниц для ядра (direct-map).
 *
 * Отображает все физические адреса на те же виртуальные адреса,
 * а также отображает UART, CLINT, PLIC и trampoline-страницу.
 */
void kvminit(void)
{
    kernel_pagetable = (pagetable_t)kalloc();
    if (kernel_pagetable == 0) {
        printf("kalloc failed\n");
    }
    memset(kernel_pagetable, 0, PGSIZE);

    // Устройства
    kvmmap(UART0, UART0, PGSIZE, PTE_R | PTE_W);
    kvmmap(CLINT, CLINT, 0x10000, PTE_R | PTE_W);
    kvmmap(PLIC, PLIC, 0x400000, PTE_R | PTE_W);

    // Текст ядра (только чтение и исполнение)
    kvmmap(KERNBASE, KERNBASE, (uint32)etext - KERNBASE, PTE_R | PTE_X);

    // Данные ядра и остальная RAM (чтение/запись)
    kvmmap((uint32)etext, (uint32)etext, PHYSTOP - (uint32)etext, PTE_R | PTE_W);

    // Trampoline – код переключения user/kernel
    kvmmap(TRAMPOLINE, (uint32)trampoline, PGSIZE, PTE_R | PTE_X);
}

/**
 * @brief Активировать страничную адресацию (переключиться на таблицу ядра).
 */
void kvminithart(void)
{
    w_satp(MAKE_SATP(kernel_pagetable));
    sfence_vma();
}

/**
 * @brief Добавить отображение в таблицу страниц ядра.
 * @param va виртуальный адрес
 * @param pa физический адрес
 * @param sz размер области
 * @param perm права доступа (PTE_R, PTE_W, PTE_X)
 */
void kvmmap(uint32 va, uint32 pa, uint32 sz, int perm)
{
    if (mappages(kernel_pagetable, va, sz, pa, perm) != 0)
        panic("kvmmap");
}

/**
 * @brief Преобразовать виртуальный адрес ядра в физический.
 * @param va виртуальный адрес (должен быть выровнен на страницу)
 * @return физический адрес
 * @details Нужен для передачи адресов стека ядра в virtio_disk и т.п.
 */
uint32 kvmpa(uint32 va)
{
    uint32 off = va % PGSIZE;
    pte_t *pte = walk(kernel_pagetable, va, 0);
    if (pte == 0)
        panic("kvmpa");
    if ((*pte & PTE_V) == 0)
        panic("kvmpa");
    uint32 pa = PTE2PA(*pte);
    return pa + off;
}

// ============================================================================
// Вспомогательные функции для работы с PTE
// ============================================================================

/**
 * @brief Найти PTE для виртуального адреса (создавая при необходимости).
 * @param pagetable корень таблицы страниц
 * @param va виртуальный адрес
 * @param alloc 1 – разрешить создавать недостающие уровни
 * @return указатель на PTE или 0
 *
 * @details Для Sv32 используется два уровня (level=1 и level=0).
 */
static pte_t *walk(pagetable_t pagetable, uint32 va, int alloc)
{
    if (va >= MAXVA)
        panic("walk");

    for (int level = 1; level > 0; level--) {
        pte_t *pte = &pagetable[PX(level, va)];
        if (*pte & PTE_V) {
            pagetable = (pagetable_t)PTE2PA(*pte);
        } else {
            if (!alloc || (pagetable = (pde_t*)kalloc()) == 0)
                return 0;
            memset(pagetable, 0, PGSIZE);
            *pte = PA2PTE(pagetable) | PTE_V;
        }
    }
    return &pagetable[PX(0, va)];
}

/**
 * @brief Получить физический адрес по виртуальному (только для пользовательских страниц).
 * @param pagetable таблица страниц процесса
 * @param va виртуальный адрес
 * @return физический адрес или 0, если не отображено или нет прав пользователя
 */
uint32 walkaddr(pagetable_t pagetable, uint32 va)
{
    if (va >= MAXVA)
        return 0;
    pte_t *pte = walk(pagetable, va, 0);
    if (pte == 0)
        return 0;
    if ((*pte & PTE_V) == 0)
        return 0;
    if ((*pte & PTE_U) == 0)
        return 0;
    return PTE2PA(*pte);
}

/**
 * @brief Создать отображения для диапазона виртуальных адресов.
 * @param pagetable таблица страниц
 * @param va начальный виртуальный адрес
 * @param size размер (байт)
 * @param pa соответствующий физический адрес
 * @param perm права (PTE_R, PTE_W, PTE_X, PTE_U)
 * @return 0 при успехе, -1 при ошибке
 */
int mappages(pagetable_t pagetable, uint32 va, uint32 size, uint32 pa, int perm)
{
    uint32 a = PGROUNDDOWN(va);
    uint32 last = PGROUNDDOWN(va + size - 1);
    for (;;) {
        pte_t *pte = walk(pagetable, a, 1);
        if (pte == 0)
            return -1;
        if (*pte & PTE_V)
            panic("remap");
        *pte = PA2PTE(pa) | perm | PTE_V;
        if (a == last)
            break;
        a += PGSIZE;
        pa += PGSIZE;
    }
    return 0;
}

/**
 * @brief Удалить отображения для диапазона виртуальных адресов.
 * @param pagetable таблица страниц
 * @param va начальный адрес
 * @param size размер
 * @param do_free 1 – освободить физическую память, 0 – только удалить PTE
 *
 * @details Предполагает, что все отображения существуют.
 */
void uvmunmap(pagetable_t pagetable, uint32 va, uint32 size, int do_free)
{
    uint32 a = PGROUNDDOWN(va);
    uint32 last = PGROUNDDOWN(va + size - 1);
    for (;;) {
        pte_t *pte = walk(pagetable, a, 0);
        if (pte == 0)
            panic("uvmunmap: walk");
        if ((*pte & PTE_V) == 0) {
            printf("va=%p pte=%p\n", a, *pte);
            panic("uvmunmap: not mapped");
        }
        if (PTE_FLAGS(*pte) == PTE_V)
            panic("uvmunmap: not a leaf");
        if (do_free) {
            uint32 pa = PTE2PA(*pte);
            kfree((void*)pa);
        }
        *pte = 0;
        if (a == last)
            break;
        a += PGSIZE;
    }
}

// ============================================================================
// Пользовательские таблицы страниц
// ============================================================================

/**
 * @brief Создать пустую пользовательскую таблицу страниц.
 * @return корень таблицы (один уровень – каталог страниц)
 */
pagetable_t uvmcreate(void)
{
    pagetable_t pagetable = (pagetable_t)kalloc();
    if (pagetable == 0)
        panic("uvmcreate: out of memory");
    memset(pagetable, 0, PGSIZE);
    return pagetable;
}

/**
 * @brief Загрузить initcode в страницу 0 для первого процесса.
 * @param pagetable таблица страниц процесса
 * @param src массив байт initcode
 * @param sz размер (должен быть меньше PGSIZE)
 */
void uvminit(pagetable_t pagetable, uchar *src, uint sz)
{
    if (sz >= PGSIZE)
        panic("inituvm: more than a page");
    char *mem = kalloc();
    memset(mem, 0, PGSIZE);
    mappages(pagetable, 0, PGSIZE, (uint32)mem, PTE_W | PTE_R | PTE_X | PTE_U);
    memmove(mem, src, sz);
}

/**
 * @brief Выделить дополнительную память процессу.
 * @param pagetable таблица страниц
 * @param oldsz старый размер
 * @param newsz новый размер
 * @return newsz при успехе, 0 при ошибке (старая память не меняется)
 */
uint32 uvmalloc(pagetable_t pagetable, uint32 oldsz, uint32 newsz)
{
    if (newsz < oldsz)
        return oldsz;

    uint32 a = PGROUNDUP(oldsz);
    for (; a < newsz; a += PGSIZE) {
        char *mem = kalloc();
        if (mem == 0) {
            uvmdealloc(pagetable, a, oldsz);
            return 0;
        }
        memset(mem, 0, PGSIZE);
        if (mappages(pagetable, a, PGSIZE, (uint32)mem, PTE_W | PTE_X | PTE_R | PTE_U) != 0) {
            kfree(mem);
            uvmdealloc(pagetable, a, oldsz);
            return 0;
        }
    }
    return newsz;
}

/**
 * @brief Освободить часть памяти процесса.
 * @param pagetable таблица страниц
 * @param oldsz старый размер
 * @param newsz новый размер (меньше oldsz)
 * @return newsz
 */
uint32 uvmdealloc(pagetable_t pagetable, uint32 oldsz, uint32 newsz)
{
    if (newsz >= oldsz)
        return oldsz;
    uint32 newup = PGROUNDUP(newsz);
    if (newup < PGROUNDUP(oldsz))
        uvmunmap(pagetable, newup, oldsz - newup, 1);
    return newsz;
}

/**
 * @brief Рекурсивно освободить страницы таблиц (без листьев).
 * @param pagetable корень таблицы
 *
 * @details Удаляет только не-листовые записи (PTE без битов R/W/X).
 *          Листовые отображения должны быть уже удалены через uvmunmap.
 */
static void freewalk(pagetable_t pagetable)
{
    // 1024 записи в таблице страниц для Sv32
    for (int i = 0; i < 512; i++) {
        pte_t pte = pagetable[i];
        if ((pte & PTE_V) && (pte & (PTE_R | PTE_W | PTE_X)) == 0) {
            uint32 child = PTE2PA(pte);
            freewalk((pagetable_t)child);
            pagetable[i] = 0;
        } else if (pte & PTE_V) {
            panic("freewalk: leaf");
        }
    }
    kfree((void*)pagetable);
}

/**
 * @brief Полностью освободить пользовательскую память.
 * @param pagetable таблица страниц
 * @param sz размер пользовательской памяти (для uvmunmap)
 */
void uvmfree(pagetable_t pagetable, uint32 sz)
{
    uvmunmap(pagetable, 0, sz, 1);
    freewalk(pagetable);
}

/**
 * @brief Скопировать память от родителя к дочернему процессу (fork).
 * @param old таблица страниц родителя
 * @param new таблица страниц ребёнка
 * @param sz размер памяти для копирования
 * @return 0 при успехе, -1 при ошибке (освобождает уже выделенное)
 */
int uvmcopy(pagetable_t old, pagetable_t new, uint32 sz)
{
    uint32 i;   // объявлена вне цикла для использования в метке err
    for (i = 0; i < sz; i += PGSIZE) {
        pte_t *pte = walk(old, i, 0);
        if (pte == 0)
            panic("uvmcopy: pte should exist");
        if ((*pte & PTE_V) == 0)
            panic("uvmcopy: page not present");
        uint32 pa = PTE2PA(*pte);
        uint flags = PTE_FLAGS(*pte);
        char *mem = kalloc();
        if (mem == 0)
            goto err;
        memmove(mem, (char*)pa, PGSIZE);
        if (mappages(new, i, PGSIZE, (uint32)mem, flags) != 0) {
            kfree(mem);
            goto err;
        }
    }
    return 0;

err:
    uvmunmap(new, 0, i, 1);
    return -1;
}

/**
 * @brief Снять флаг PTE_U (запретить доступ из пользовательского режима).
 * @param pagetable таблица страниц
 * @param va виртуальный адрес
 * @details Используется для guard-страницы стека в exec.
 */
void uvmclear(pagetable_t pagetable, uint32 va)
{
    pte_t *pte = walk(pagetable, va, 0);
    if (pte == 0)
        panic("uvmclear");
    *pte &= ~PTE_U;
}

// ============================================================================
// Копирование данных между ядром и пользователем
// ============================================================================

/**
 * @brief Скопировать данные из ядра в пользователя.
 * @param pagetable таблица страниц процесса
 * @param dstva виртуальный адрес назначения (пользовательский)
 * @param src указатель на данные в ядре
 * @param len количество байт
 * @return 0 при успехе, -1 при ошибке
 */
int copyout(pagetable_t pagetable, uint32 dstva, char *src, uint32 len)
{
    while (len > 0) {
        uint32 va0 = PGROUNDDOWN(dstva);
        uint32 pa0 = walkaddr(pagetable, va0);
        if (pa0 == 0)
            return -1;
        uint32 n = PGSIZE - (dstva - va0);
        if (n > len)
            n = len;
        memmove((void*)(pa0 + (dstva - va0)), src, n);

        len -= n;
        src += n;
        dstva = va0 + PGSIZE;
    }
    return 0;
}

/**
 * @brief Скопировать данные из пользователя в ядро.
 * @param pagetable таблица страниц процесса
 * @param dst указатель в ядре
 * @param srcva виртуальный адрес источника (пользовательский)
 * @param len количество байт
 * @return 0 при успехе, -1 при ошибке
 */
int copyin(pagetable_t pagetable, char *dst, uint32 srcva, uint32 len)
{
    while (len > 0) {
        uint32 va0 = PGROUNDDOWN(srcva);
        uint32 pa0 = walkaddr(pagetable, va0);
        if (pa0 == 0)
            return -1;
        uint32 n = PGSIZE - (srcva - va0);
        if (n > len)
            n = len;
        memmove(dst, (void*)(pa0 + (srcva - va0)), n);

        len -= n;
        dst += n;
        srcva = va0 + PGSIZE;
    }
    return 0;
}

/**
 * @brief Скопировать строку с нуль-терминатором из пользователя в ядро.
 * @param pagetable таблица страниц процесса
 * @param dst буфер в ядре
 * @param srcva виртуальный адрес строки (пользовательский)
 * @param max максимальная длина (включая '\0')
 * @return 0 при успехе, -1 при ошибке (не найдено '\0' или выход за границы)
 */
int copyinstr(pagetable_t pagetable, char *dst, uint32 srcva, uint32 max)
{
    int got_null = 0;
    while (!got_null && max > 0) {
        uint32 va0 = PGROUNDDOWN(srcva);
        uint32 pa0 = walkaddr(pagetable, va0);
        if (pa0 == 0)
            return -1;
        uint32 n = PGSIZE - (srcva - va0);
        if (n > max)
            n = max;

        char *p = (char*)(pa0 + (srcva - va0));
        while (n > 0) {
            if (*p == '\0') {
                *dst = '\0';
                got_null = 1;
                break;
            } else {
                *dst = *p;
            }
            n--;
            max--;
            p++;
            dst++;
        }
        srcva = va0 + PGSIZE;
    }
    return got_null ? 0 : -1;
}