/**
 * @file trap.c
 * @brief Обработка прерываний, исключений и системных вызовов.
 *
 * Содержит обработчики ловушек (traps) из пользовательского режима (usertrap)
 * и из режима ядра (kerneltrap), а также вспомогательные функции для работы
 * с таймером и внешними прерываниями (devintr, clockintr).
 *
 * Принципы ОС: обработка прерываний, системные вызовы, переключение контекста,
 * вытесняющая многозадачность (таймер).
 *
 * @see trampoline.S, kernelvec.S, plic.c, uart.c
 */

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"

struct spinlock tickslock;   // блокировка для защиты счётчика ticks
uint ticks;                  // счётчик таймерных прерываний (тиков)

extern char trampoline[], uservec[], userret[];   // из trampoline.S
void kernelvec(void);        // из kernelvec.S, обработчик ловушек ядра
extern int devintr(void);    // проверка и обработка внешних прерываний

/**
 * @brief Инициализация обработки ловушек (глобальная).
 */
void trapinit(void)
{
    initlock(&tickslock, "time");
}

/**
 * @brief Установка вектора ловушек для текущего процессорного ядра.
 *
 * Устанавливает stvec на kernelvec, чтобы прерывания и исключения
 * в режиме ядра обрабатывались через kerneltrap.
 */
void trapinithart(void)
{
    w_stvec((uint32)kernelvec);
}

/**
 * @brief Обработчик ловушек из пользовательского режима.
 *
 * Вызывается из trampoline.S (uservec). Сохраняет пользовательский
 * sepc в trapframe, анализирует причину (scause):
 * - 8 – системный вызов (ecall)
 * - внешнее или таймерное прерывание – devintr()
 * - иное – убивает процесс
 *
 * При системном вызове увеличивает epc на 4, чтобы вернуться к следующей инструкции.
 * Если прерывание – таймерное, вызывает yield() для вытеснения.
 */
void usertrap(void)
{
    int which_dev = 0;

    if ((r_sstatus() & SSTATUS_SPP) != 0)
        panic("usertrap: not from user mode");

    // Теперь мы в ядре – перенаправляем все ловушки на kerneltrap
    w_stvec((uint32)kernelvec);

    struct proc *p = myproc();
    p->tf->epc = r_sepc();   // сохранить пользовательский счётчик команд

    if (r_scause() == 8) {
        // Системный вызов
        if (p->killed)
            exit(-1);

        // sepc указывает на инструкцию ecall, нужно вернуться к следующей
        p->tf->epc += 4;

        intr_on();           // разрешить прерывания во время обработки
        syscall();           // диспетчер системных вызовов
    } else if ((which_dev = devintr()) != 0) {
        // Внешнее или таймерное прерывание – уже обработано
    } else {
        printf("usertrap(): unexpected scause %p pid=%d\n", r_scause(), p->pid);
        printf("            sepc=%p stval=%p\n", r_sepc(), r_stval());
        p->killed = 1;
    }

    if (p->killed)
        exit(-1);

    // Если это таймерное прерывание, уступить процессор
    if (which_dev == 2)
        yield();

    usertrapret();   // вернуться в пользовательский режим
}

/**
 * @brief Вернуться из обработчика ловушки в пользовательское пространство.
 *
 * Настраивает stvec на trampoline.S (uservec), заполняет trapframe
 * параметрами для следующего входа в ядро (kernel_satp, kernel_sp,
 * kernel_trap, kernel_hartid), настраивает sstatus и sepc и вызывает
 * userret из trampoline.S.
 */
void usertrapret(void)
{
    struct proc *p = myproc();

    intr_off();   // отключить прерывания перед переключением

    // Перенаправить ловушки на trampoline.S (uservec)
    w_stvec(TRAMPOLINE + (uservec - trampoline));

    // Подготовить trapframe для следующего входа в ядро
    p->tf->kernel_satp = r_satp();                     // таблица страниц ядра
    p->tf->kernel_sp = p->kstack + PGSIZE;             // стек ядра
    p->tf->kernel_trap = (uint32)usertrap;             // обработчик usertrap
    p->tf->kernel_hartid = r_tp();                     // hartid для cpuid()

    // Настроить sstatus для возврата в пользовательский режим
    unsigned long x = r_sstatus();
    x &= ~SSTATUS_SPP;   // SPP = 0 (User mode)
    x |= SSTATUS_SPIE;   // разрешить прерывания в пользовательском режиме
    w_sstatus(x);

    w_sepc(p->tf->epc);  // установить sepc на сохранённый пользовательский pc

    uint32 satp = MAKE_SATP(p->pagetable);   // пользовательская таблица страниц

    // Перейти на trampoline.S (userret), который переключит таблицу,
    // восстановит регистры и выполнит sret.
    uint32 fn = TRAMPOLINE + (userret - trampoline);
    ((void (*)(uint32, uint32))fn)(TRAPFRAME, satp);
}

/**
 * @brief Обработчик ловушек из режима ядра.
 *
 * Вызывается из kernelvec.S. Сохраняет sepc, sstatus, scause.
 * Если прерывание не распознано – паника.
 * При таймерном прерывании (which_dev == 2) и наличии текущего процесса
 * в состоянии RUNNING вызывает yield() (вытеснение).
 * Восстанавливает sepc и sstatus после возможного переключения.
 */
void kerneltrap(void)
{
    uint32 sepc = r_sepc();
    uint32 sstatus = r_sstatus();
    uint32 scause = r_scause();

    if ((sstatus & SSTATUS_SPP) == 0)
        panic("kerneltrap: not from supervisor mode");
    if (intr_get() != 0)
        panic("kerneltrap: interrupts enabled");

    int which_dev = devintr();
    if (which_dev == 0) {
        printf("scause %p\n", scause);
        printf("sepc=%p stval=%p\n", r_sepc(), r_stval());
        panic("kerneltrap");
    }

    // Вытеснение по таймеру, если есть процесс в RUNNING
    if (which_dev == 2 && myproc() != 0 && myproc()->state == RUNNING)
        yield();

    // Восстановить sepc и sstatus (могли измениться при yield)
    w_sepc(sepc);
    w_sstatus(sstatus);
}

/**
 * @brief Обработчик таймерных прерываний.
 *
 * Увеличивает счётчик ticks и будит процессы, ожидающие на &ticks
 * (например, в sys_sleep).
 */
void clockintr(void)
{
    acquire(&tickslock);
    ticks++;
    wakeup(&ticks);
    release(&tickslock);
}

/**
 * @brief Определить и обработать внешнее или программное прерывание.
 *
 * @return 2 – таймерное прерывание, 1 – внешнее устройство (UART), 0 – не распознано.
 *
 * Для внешнего прерывания (scause == 9) обращается к PLIC, обрабатывает UART,
 * подтверждает прерывание.
 * Для программного прерывания (scause == 0x80000001) – это сигнал от машинного
 * таймера, вызывает clockintr() на первом ядре и сбрасывает SSIP.
 */
int devintr(void)
{
    uint32 scause = r_scause();

    if ((scause & 0x80000000L) && (scause & 0xff) == 9) {
        // Внешнее прерывание супервизора (через PLIC)
        int irq = plic_claim();
        if (irq == UART0_IRQ) {
            uartintr();
        }
        // Другие прерывания (например, диск) можно добавить
        plic_complete(irq);
        return 1;
    } else if (scause == 0x80000001L) {
        // Программное прерывание от машинного таймера (через timervec)
        if (cpuid() == 0) {
            clockintr();
        }
        // Сбросить бит SSIP в регистре sip
        w_sip(r_sip() & ~2);
        return 2;
    }
    return 0;
}