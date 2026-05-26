/**
 * @file proc.c
 * @brief Управление процессами: создание, планирование, ожидание, завершение.
 *
 * Реализует таблицу процессов (proc[]), планировщик (scheduler),
 * системные вызовы fork, exit, wait, kill, sleep/wakeup.
 * Также содержит код для первого пользовательского процесса (initcode).
 *
 * Принципы ОС: мультипрограммирование, вытесняющая многозадачность,
 * состояния процессов, контекстное переключение, синхронизация.
 *
 * @see proc.h, swtch.S, trap.c, sysproc.c
 */

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"

struct cpu cpus[NCPU];          // массив структур CPU (по одному на ядро)
struct proc proc[NPROC];        // таблица процессов
struct proc *initproc;          // указатель на процесс init (первый пользовательский)

int nextpid = 1;                // следующий свободный PID
struct spinlock pid_lock;       // блокировка для nextpid

extern void forkret(void);      // точка входа для первого запуска нового процесса
static void wakeup1(struct proc *chan); // разбудить конкретный процесс (удерживая lock)

extern char trampoline[];       // код trampoline (из trampoline.S)

/**
 * @brief Инициализация таблицы процессов и стеков ядра.
 *
 * Для каждого процесса выделяет физическую страницу под стек ядра
 * и отображает её по виртуальному адресу KSTACK(i).
 */
void procinit(void)
{
    struct proc *p;

    initlock(&pid_lock, "nextpid");
    for (p = proc; p < &proc[NPROC]; p++) {
        initlock(&p->lock, "proc");

        // Выделить страницу для стека ядра процесса
        char *pa = kalloc();
        if (pa == 0)
            panic("kalloc");
        uint32 va = KSTACK((int)(p - proc));
        kvmmap(va, (uint32)pa, PGSIZE, PTE_R | PTE_W);
        p->kstack = va;
    }
    kvminithart();   // обновить satp (включить отображение)
}

/**
 * @brief Вернуть номер текущего процессорного ядра (hartid).
 * @details Должна вызываться с отключёнными прерываниями.
 */
int cpuid(void)
{
    int id = r_tp();   // tp хранит hartid
    return id;
}

/**
 * @brief Вернуть указатель на структуру cpu текущего ядра.
 */
struct cpu* mycpu(void)
{
    int id = cpuid();
    struct cpu *c = &cpus[id];
    return c;
}

/**
 * @brief Вернуть указатель на текущий процесс (или NULL, если нет).
 */
struct proc* myproc(void)
{
    push_off();                // отключить прерывания
    struct cpu *c = mycpu();
    struct proc *p = c->proc;
    pop_off();                 // восстановить прерывания
    return p;
}

/**
 * @brief Выделить новый уникальный PID.
 */
int allocpid(void)
{
    int pid;
    acquire(&pid_lock);
    pid = nextpid;
    nextpid = nextpid + 1;
    release(&pid_lock);
    return pid;
}

/**
 * @brief Найти свободный слот в таблице процессов и инициализировать его.
 * @return указатель на новый процесс (с захваченной блокировкой) или 0
 */
static struct proc* allocproc(void)
{
    struct proc *p;

    for (p = proc; p < &proc[NPROC]; p++) {
        acquire(&p->lock);
        if (p->state == UNUSED) {
            goto found;
        } else {
            release(&p->lock);
        }
    }
    return 0;

found:
    p->pid = allocpid();

    // Выделить страницу для trapframe
    if ((p->tf = (struct trapframe *)kalloc()) == 0) {
        release(&p->lock);
        return 0;
    }

    // Создать пустую таблицу страниц (с trampoline и trapframe)
    p->pagetable = proc_pagetable(p);

    // Настроить контекст для первого запуска через forkret
    memset(&p->context, 0, sizeof(p->context));
    p->context.ra = (uint32)forkret;      // адрес возврата
    p->context.sp = p->kstack + PGSIZE;   // вершина стека ядра

    return p;
}

/**
 * @brief Освободить ресурсы процесса (не таблицу страниц, а сам proc).
 * @param p процесс (должен быть заблокирован)
 */
static void freeproc(struct proc *p)
{
    if (p->tf)
        kfree((void*)p->tf);
    p->tf = 0;
    if (p->pagetable)
        proc_freepagetable(p->pagetable, p->sz);
    p->pagetable = 0;
    p->sz = 0;
    p->pid = 0;
    p->parent = 0;
    p->name[0] = 0;
    p->chan = 0;
    p->killed = 0;
    p->xstate = 0;
    p->state = UNUSED;
}

/**
 * @brief Создать таблицу страниц для процесса (с отображениями trampoline и trapframe).
 * @param p процесс
 * @return новая таблица страниц
 */
pagetable_t proc_pagetable(struct proc *p)
{
    pagetable_t pagetable = uvmcreate();

    // Отобразить trampoline (код переключения) в самом высоком виртуальном адресе
    mappages(pagetable, TRAMPOLINE, PGSIZE,
             (uint32)trampoline, PTE_R | PTE_X);

    // Отобразить trapframe сразу под trampoline
    mappages(pagetable, TRAPFRAME, PGSIZE,
             (uint32)(p->tf), PTE_R | PTE_W);

    return pagetable;
}

/**
 * @brief Освободить таблицу страниц процесса и всю связанную память.
 * @param pagetable таблица страниц
 * @param sz размер пользовательской памяти (для uvmfree)
 */
void proc_freepagetable(pagetable_t pagetable, uint32 sz)
{
    uvmunmap(pagetable, TRAMPOLINE, PGSIZE, 0);
    uvmunmap(pagetable, TRAPFRAME, PGSIZE, 0);
    if (sz > 0)
        uvmfree(pagetable, sz);
}

// Код первого пользовательского процесса (initcode) – в машинных кодах RISC-V.
// Выполняет exec("/init") и exit().
uchar initcode[] = {
    0x17, 0x05, 0x00, 0x00, 0x13, 0x05, 0x05, 0x02,
    0x97, 0x05, 0x00, 0x00, 0x93, 0x85, 0x05, 0x02,
    0x9d, 0x48, 0x73, 0x00, 0x00, 0x00, 0x89, 0x48,
    0x73, 0x00, 0x00, 0x00, 0xef, 0xf0, 0xbf, 0xff,
    0x2f, 0x69, 0x6e, 0x69, 0x74, 0x00, 0x00, 0x01,
    0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00
};

/**
 * @brief Создать первый пользовательский процесс (init).
 */
void userinit(void)
{
    struct proc *p = allocproc();
    initproc = p;

    // Выделить одну страницу и скопировать туда initcode
    uvminit(p->pagetable, initcode, sizeof(initcode));
    p->sz = PGSIZE;

    // Настроить trapframe для первого возврата в user mode
    p->tf->epc = 0;           // программа начнёт с адреса 0 (начало initcode)
    p->tf->sp = PGSIZE;       // вершина стека – сразу за кодом

    safestrcpy(p->name, "initcode", sizeof(p->name));
    p->cwd = namei("/");      // текущий рабочий каталог – корень

    p->state = RUNNABLE;
    release(&p->lock);
}

/**
 * @brief Увеличить или уменьшить память процесса (sbrk).
 * @param n количество байт (положительное – увеличить, отрицательное – уменьшить)
 * @return 0 при успехе, -1 при ошибке
 */
int growproc(int n)
{
    struct proc *p = myproc();
    uint sz = p->sz;
    if (n > 0) {
        if ((sz = uvmalloc(p->pagetable, sz, sz + n)) == 0)
            return -1;
    } else if (n < 0) {
        sz = uvmdealloc(p->pagetable, sz, sz + n);
    }
    p->sz = sz;
    return 0;
}

/**
 * @brief Создать новый процесс (копию текущего).
 * @return PID дочернего процесса в родителе, 0 – в ребёнке, -1 при ошибке
 */
int fork(void)
{
    struct proc *p = myproc();
    struct proc *np = allocproc();
    if (np == 0)
        return -1;

    // Скопировать память
    if (uvmcopy(p->pagetable, np->pagetable, p->sz) < 0) {
        freeproc(np);
        release(&np->lock);
        return -1;
    }
    np->sz = p->sz;
    np->parent = p;

    // Скопировать trapframe (состояние регистров)
    *(np->tf) = *(p->tf);
    // В ребёнке fork() должен вернуть 0
    np->tf->a0 = 0;

    // Копировать открытые файлы (увеличить счётчики ссылок)
    for (int i = 0; i < NOFILE; i++) {
        if (p->ofile[i])
            np->ofile[i] = filedup(p->ofile[i]);
    }
    np->cwd = idup(p->cwd);

    safestrcpy(np->name, p->name, sizeof(p->name));
    int pid = np->pid;
    np->state = RUNNABLE;
    release(&np->lock);
    return pid;
}

/**
 * @brief Передать осиротевших детей процесса p процессу init.
 * @param p процесс, который завершается (его lock уже захвачен)
 */
static void reparent(struct proc *p)
{
    struct proc *pp;
    for (pp = proc; pp < &proc[NPROC]; pp++) {
        if (pp->parent == p) {
            acquire(&pp->lock);
            pp->parent = initproc;
            release(&pp->lock);
        }
    }
}

/**
 * @brief Завершить текущий процесс (системный вызов exit).
 * @param status код завершения (сохраняется в xstate)
 * @details Переходит в состояние ZOMBIE, будит родителя, передаёт детей init.
 *          Никогда не возвращается.
 */
void exit(int status)
{
    struct proc *p = myproc();
    if (p == initproc)
        panic("init exiting");

    // Закрыть все открытые файлы
    for (int fd = 0; fd < NOFILE; fd++) {
        if (p->ofile[fd]) {
            fileclose(p->ofile[fd]);
            p->ofile[fd] = 0;
        }
    }

    begin_op();
    iput(p->cwd);       // уменьшить счётчик ссылок на текущий каталог
    end_op();
    p->cwd = 0;

    // Разбудить init (на случай, если он ждёт осиротевших)
    acquire(&initproc->lock);
    wakeup1(initproc);
    release(&initproc->lock);

    // Запомнить родителя (без блокировки) для последующего пробуждения
    acquire(&p->lock);
    struct proc *original_parent = p->parent;
    release(&p->lock);

    // Пробудить родителя (сначала взять его lock во избежание deadlock)
    acquire(&original_parent->lock);
    acquire(&p->lock);

    reparent(p);                // отдать детей init
    wakeup1(original_parent);   // разбудить родителя, если он в wait()
    p->xstate = status;
    p->state = ZOMBIE;

    release(&original_parent->lock);
    sched();                    // передать управление планировщику
    panic("zombie exit");
}

/**
 * @brief Ожидать завершения дочернего процесса (wait).
 * @param addr пользовательский адрес, куда записать код завершения (может быть 0)
 * @return PID завершившегося дочернего процесса или -1
 */
int wait(uint32 addr)
{
    struct proc *p = myproc();
    acquire(&p->lock);          // блокировка на всё время поиска

    for (;;) {
        int havekids = 0;
        for (struct proc *np = proc; np < &proc[NPROC]; np++) {
            if (np->parent == p) {
                acquire(&np->lock);
                havekids = 1;
                if (np->state == ZOMBIE) {
                    int pid = np->pid;
                    if (addr != 0) {
                        if (copyout(p->pagetable, addr, (char*)&np->xstate,
                                    sizeof(np->xstate)) < 0) {
                            release(&np->lock);
                            release(&p->lock);
                            return -1;
                        }
                    }
                    freeproc(np);
                    release(&np->lock);
                    release(&p->lock);
                    return pid;
                }
                release(&np->lock);
            }
        }
        if (!havekids || p->killed) {
            release(&p->lock);
            return -1;
        }
        sleep(p, &p->lock);      // уснуть до пробуждения от exit()
    }
}

/**
 * @brief Планировщик (бесконечный цикл, запускается на каждом CPU).
 * @details Выбирает процесс в состоянии RUNNABLE, переключается на него.
 *          Никогда не возвращается.
 */
void scheduler(void)
{
    struct cpu *c = mycpu();
    c->proc = 0;
    for (;;) {
        intr_on();   // разрешить прерывания (для таймера и устройств)

        for (struct proc *p = proc; p < &proc[NPROC]; p++) {
            acquire(&p->lock);
            if (p->state == RUNNABLE) {
                p->state = RUNNING;
                c->proc = p;
                swtch(&c->scheduler, &p->context);
                c->proc = 0;
            }
            release(&p->lock);
        }
    }
}

/**
 * @brief Переключиться на планировщик (вызывается из процесса).
 * @details Должна вызываться с захваченной p->lock и состоянием != RUNNING.
 */
void sched(void)
{
    struct proc *p = myproc();
    if (!holding(&p->lock))
        panic("sched p->lock");
    if (mycpu()->noff != 1)
        panic("sched locks");
    if (p->state == RUNNING)
        panic("sched running");
    if (intr_get())
        panic("sched interruptible");

    int intena = mycpu()->intena;
    swtch(&p->context, &mycpu()->scheduler);
    mycpu()->intena = intena;
}

/**
 * @brief Добровольно уступить процессор (вызывается по таймеру).
 */
void yield(void)
{
    struct proc *p = myproc();
    acquire(&p->lock);
    p->state = RUNNABLE;
    sched();
    release(&p->lock);
}

/**
 * @brief Первая функция, запускаемая в новом процессе (после fork).
 * @details Освобождает lock процесса, инициализирует файловую систему
 *          (только один раз), затем вызывает usertrapret() для возврата в user.
 */
void forkret(void)
{
    static int first = 1;
    release(&myproc()->lock);      // lock был захвачен в allocproc()
    if (first) {
        first = 0;
        fsinit(ROOTDEV);           // инициализация ФС (только один раз)
    }
    usertrapret();                 // вернуться в пользовательский режим
}

/**
 * @brief Усыпить процесс до наступления события.
 * @param chan канал ожидания (произвольный указатель)
 * @param lk блокировка, которая будет отпущена перед сном и захвачена после пробуждения
 */
void sleep(void *chan, struct spinlock *lk)
{
    struct proc *p = myproc();
    if (lk != &p->lock) {
        acquire(&p->lock);
        release(lk);
    }
    p->chan = chan;
    p->state = SLEEPING;
    sched();
    p->chan = 0;
    if (lk != &p->lock) {
        release(&p->lock);
        acquire(lk);
    }
}

/**
 * @brief Разбудить все процессы, спящие на заданном канале.
 * @param chan канал ожидания
 */
void wakeup(void *chan)
{
    for (struct proc *p = proc; p < &proc[NPROC]; p++) {
        acquire(&p->lock);
        if (p->state == SLEEPING && p->chan == chan) {
            p->state = RUNNABLE;
        }
        release(&p->lock);
    }
}

/**
 * @brief Разбудить конкретный процесс (для exit/wait).
 * @param p процесс (его lock уже захвачен)
 */
static void wakeup1(struct proc *p)
{
    if (!holding(&p->lock))
        panic("wakeup1");
    if (p->chan == p && p->state == SLEEPING) {
        p->state = RUNNABLE;
    }
}

/**
 * @brief Послать сигнал завершения процессу с заданным pid.
 * @param pid идентификатор процесса
 * @return 0 при успехе, -1 если процесс не найден
 */
int kill(int pid)
{
    for (struct proc *p = proc; p < &proc[NPROC]; p++) {
        acquire(&p->lock);
        if (p->pid == pid) {
            p->killed = 1;
            if (p->state == SLEEPING) {
                p->state = RUNNABLE;   // разбудить, чтобы он мог умереть
            }
            release(&p->lock);
            return 0;
        }
        release(&p->lock);
    }
    return -1;
}

/**
 * @brief Копирование данных в пользователя или ядро (в зависимости от флага).
 */
int either_copyout(int user_dst, uint32 dst, void *src, uint32 len)
{
    struct proc *p = myproc();
    if (user_dst)
        return copyout(p->pagetable, dst, src, len);
    else {
        memmove((char *)dst, src, len);
        return 0;
    }
}

/**
 * @brief Копирование данных из пользователя или ядра (в зависимости от флага).
 */
int either_copyin(void *dst, int user_src, uint32 src, uint32 len)
{
    struct proc *p = myproc();
    if (user_src)
        return copyin(p->pagetable, dst, src, len);
    else {
        memmove(dst, (char*)src, len);
        return 0;
    }
}

/**
 * @brief Вывести список процессов в консоль (отладка по ^P).
 */
void procdump(void)
{
    static char *states[] = {
        [UNUSED]    "unused",
        [SLEEPING]  "sleep ",
        [RUNNABLE]  "runble",
        [RUNNING]   "run   ",
        [ZOMBIE]    "zombie"
    };
    printf("\n");
    for (struct proc *p = proc; p < &proc[NPROC]; p++) {
        if (p->state == UNUSED)
            continue;
        char *state = (p->state >= 0 && p->state < NELEM(states)) ? states[p->state] : "???";
        printf("%d %s %s\n", p->pid, state, p->name);
    }
}