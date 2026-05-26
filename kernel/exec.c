/**
 * @file exec.c
 * @brief Загрузчик исполняемых ELF-файлов.
 *
 * Реализует системный вызов exec(). Загружает программу из файла на диске,
 * заменяя текущий образ процесса новым: очищает старое адресное пространство,
 * выделяет новые страницы, копирует сегменты ELF, настраивает стек и аргументы,
 * и передаёт управление на точку входа программы.
 *
 * Принципы ОС: загрузка программ, виртуальная память, формат ELF,
 * защита памяти (разделение кода/данных/стека).
 *
 * @see elf.h, proc.c, vm.c, fs.c
 */

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "elf.h"

// Вспомогательная функция загрузки одного сегмента
static int loadseg(pde_t *pgdir, uint32 addr, struct inode *ip, uint offset, uint sz);

/**
 * @brief Заменить образ текущего процесса новой программой.
 *
 * @param path путь к исполняемому файлу
 * @param argv массив аргументов (завершается NULL)
 * @return количество аргументов (argc) при успехе, -1 при ошибке
 *
 * @details Выполняет следующие шаги:
 * 1. Открывает файл и проверяет ELF-заголовок.
 * 2. Создаёт новую таблицу страниц для процесса.
 * 3. Загружает все LOAD-сегменты в память (через uvmalloc + loadseg).
 * 4. Выделяет две страницы для стека (одна – guard с запретом доступа из user).
 * 5. Копирует аргументы и указатели на них в стек.
 * 6. Заменяет старую таблицу страниц на новую и освобождает старую память.
 * 7. Устанавливает регистры: pc (epc) = entry point, sp = вершина стека.
 * 8. Возвращает argc (в регистре a0) – так main получает аргументы.
 */
int exec(char *path, char **argv)
{
    char *s, *last;
    int i, off;
    uint32 argc, sz, sp, ustack[MAXARG + 1], stackbase;
    struct elfhdr elf;
    struct inode *ip;
    struct proghdr ph;
    pagetable_t pagetable = 0, oldpagetable;
    struct proc *p = myproc();

    // Начинаем операцию файловой системы (для журнала)
    begin_op();

    // Находим inode по пути
    if ((ip = namei(path)) == 0) {
        end_op();
        return -1;
    }
    ilock(ip);  // блокируем inode для чтения

    // --- Проверка ELF-заголовка ---
    if (readi(ip, 0, (uint32) &elf, 0, sizeof(elf)) != sizeof(elf))
        goto bad;
    if (elf.magic != ELF_MAGIC)
        goto bad;

    // Создаём новую таблицу страниц для процесса
    if ((pagetable = proc_pagetable(p)) == 0)
        goto bad;

    // --- Загрузка сегментов (program headers) ---
    sz = 0;
    for (i = 0, off = elf.phoff; i < elf.phnum; i++, off += sizeof(ph)) {
        if (readi(ip, 0, (uint32) &ph, off, sizeof(ph)) != sizeof(ph))
            goto bad;

        if (ph.type != ELF_PROG_LOAD)   // нас интересуют только загружаемые сегменты
            continue;
        if (ph.memsz < ph.filesz)       // размер в памяти не может быть меньше, чем в файле
            goto bad;
        if (ph.vaddr + ph.memsz < ph.vaddr)  // переполнение адреса
            goto bad;
        // Выделяем память до конца сегмента (расширяем sz)
        if ((sz = uvmalloc(pagetable, sz, ph.vaddr + ph.memsz)) == 0)
            goto bad;
        if (ph.vaddr % PGSIZE != 0)     // адрес должен быть выровнен на страницу
            goto bad;
        // Загружаем данные из файла в память
        if (loadseg(pagetable, ph.vaddr, ip, ph.off, ph.filesz) < 0)
            goto bad;
    }

    // Освобождаем inode и завершаем транзакцию ФС
    iunlockput(ip);
    end_op();
    ip = 0;

    p = myproc();
    uint32 oldsz = p->sz;   // старый размер памяти (сохраним для освобождения позже)

    // --- Выделение стека пользователя ---
    // Выравниваем размер на границу страницы
    sz = PGROUNDUP(sz);
    // Выделяем две страницы: одна для стека, вторая — guard (снизу, без PTE_U)
    if ((sz = uvmalloc(pagetable, sz, sz + 2 * PGSIZE)) == 0)
        goto bad;
    // Убираем флаг PTE_U у нижней страницы (guard page) — при обращении будет fault
    uvmclear(pagetable, sz - 2 * PGSIZE);
    sp = sz;                     // вершина стека (растёт вниз)
    stackbase = sp - PGSIZE;     // нижняя граница допустимой области стека

    // --- Подготовка аргументов на стеке ---
    // Сначала копируем строки аргументов, затем массив указателей ustack[],
    // и в конце помещаем сам ustack.
    for (argc = 0; argv[argc]; argc++) {
        if (argc >= MAXARG)
            goto bad;
        sp -= strlen(argv[argc]) + 1;        // место под строку + нуль-терминатор
        sp -= sp % 16;                       // выравнивание по 16 байт (ABI RISC‑V)
        if (sp < stackbase)
            goto bad;
        if (copyout(pagetable, sp, argv[argc], strlen(argv[argc]) + 1) < 0)
            goto bad;
        ustack[argc] = sp;                   // сохраняем указатель на строку
    }
    ustack[argc] = 0;   // NULL-терминатор массива argv

    // Размещаем сам массив ustack[] на стеке
    sp -= (argc + 1) * sizeof(uint32);
    sp -= sp % 16;       // выравнивание стека
    if (sp < stackbase)
        goto bad;
    if (copyout(pagetable, sp, (char *) ustack, (argc + 1) * sizeof(uint32)) < 0)
        goto bad;

    // Помещаем указатель на argv (sp) в регистр a1 (второй аргумент main)
    p->tf->a1 = sp;   // a1 = адрес массива argv на стеке

    // --- Сохраняем имя программы для отладки ---
    for (last = s = path; *s; s++)
        if (*s == '/')
            last = s + 1;
    safestrcpy(p->name, last, sizeof(p->name));

    // --- Коммит нового образа ---
    oldpagetable = p->pagetable;
    p->pagetable = pagetable;
    p->sz = sz;
    p->tf->epc = elf.entry;   // счётчик команд = точка входа ELF
    p->tf->sp = sp;           // указатель стека
    proc_freepagetable(oldpagetable, oldsz);   // освобождаем старую память
    return argc;   // возвращаем argc (попадёт в a0 для main)

bad:
    // Очистка при ошибке
    if (pagetable)
        proc_freepagetable(pagetable, sz);
    if (ip) {
        iunlockput(ip);
        end_op();
    }
    return -1;
}

/**
 * @brief Загрузить один сегмент программы в память.
 *
 * @param pagetable таблица страниц процесса
 * @param va виртуальный адрес загрузки (выровнен на страницу)
 * @param ip inode исполняемого файла
 * @param offset смещение в файле, откуда читать
 * @param sz размер данных в файле (сколько байт скопировать)
 * @return 0 при успехе, -1 при ошибке
 *
 * @details Предполагает, что страницы в диапазоне [va, va+sz) уже выделены
 *          (например, через uvmalloc). Читает данные из файла прямо в физические
 *          страницы, соответствующие виртуальному адресу va+i.
 */
static int
loadseg(pagetable_t pagetable, uint32 va, struct inode *ip,
        uint offset, uint sz)
{
    uint i, n;
    uint32 pa;

    if ((va % PGSIZE) != 0)
        panic("loadseg: va must be page aligned");

    for (i = 0; i < sz; i += PGSIZE) {
        // Получаем физический адрес страницы, куда будем писать
        pa = walkaddr(pagetable, va + i);
        if (pa == 0)
            panic("loadseg: address should exist");

        // Сколько байт копировать в этой итерации (не больше страницы)
        if (sz - i < PGSIZE)
            n = sz - i;
        else
            n = PGSIZE;

        // Читаем из inode прямо в физическую память (адрес pa)
        if (readi(ip, 0, (uint32) pa, offset + i, n) != n)
            return -1;
    }
    return 0;
}