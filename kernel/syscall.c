/**
 * @file syscall.c
 * @brief Диспетчер системных вызовов.
 *
 * Обрабатывает системные вызовы из пользовательского пространства.
 * Номер системного вызова передаётся в регистре a7, аргументы – в a0..a5.
 * Результат возвращается в a0 (или -1 при ошибке). Функции fetchaddr/fetchstr
 * безопасно извлекают данные из пользовательской памяти.
 *
 * Принципы ОС: системные вызовы как интерфейс между пользователем и ядром,
 * изоляция, проверка границ памяти.
 *
 * @see sysproc.c, sysfile.c, trap.c
 */

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "syscall.h"
#include "defs.h"

/**
 * @brief Прочитать 32-битное слово из пользовательской памяти.
 * @param addr пользовательский адрес
 * @param ip куда сохранить прочитанное значение
 * @return 0 при успехе, -1 при ошибке (выход за границы)
 */
int fetchaddr(uint32 addr, uint32 *ip)
{
    struct proc *p = myproc();
    if (addr >= p->sz || addr + sizeof(uint32) > p->sz)
        return -1;
    if (copyin(p->pagetable, (char *)ip, addr, sizeof(*ip)) != 0)
        return -1;
    return 0;
}

/**
 * @brief Прочитать нуль-терминированную строку из пользовательской памяти.
 * @param addr пользовательский адрес
 * @param buf буфер ядра для строки
 * @param max максимальная длина (включая нуль-терминатор)
 * @return длина строки (без нуль-терминатора) или -1 при ошибке
 */
int fetchstr(uint32 addr, char *buf, int max)
{
    struct proc *p = myproc();
    int err = copyinstr(p->pagetable, buf, addr, max);
    if (err < 0)
        return err;
    return strlen(buf);
}

/**
 * @brief Извлечь "сырое" значение аргумента из регистра.
 * @param n номер аргумента (0..5)
 * @return значение регистра
 * @details Для RISC-V аргументы передаются в a0..a5.
 */
static uint32 argraw(int n)
{
    struct proc *p = myproc();
    switch (n) {
    case 0: return p->tf->a0;
    case 1: return p->tf->a1;
    case 2: return p->tf->a2;
    case 3: return p->tf->a3;
    case 4: return p->tf->a4;
    case 5: return p->tf->a5;
    }
    panic("argraw");
    return -1; // не достигается
}

/**
 * @brief Получить целочисленный аргумент системного вызова.
 * @param n номер аргумента (0..5)
 * @param ip указатель для сохранения значения
 * @return 0 (всегда успех, т.к. проверка не проводится)
 */
int argint(int n, int *ip)
{
    *ip = argraw(n);
    return 0;
}

/**
 * @brief Получить аргумент-указатель (адрес) системного вызова.
 * @param n номер аргумента (0..5)
 * @param ip указатель для сохранения адреса
 * @return 0 (всегда успех)
 */
int argaddr(int n, uint32 *ip)
{
    *ip = argraw(n);
    return 0;
}

/**
 * @brief Получить строковый аргумент системного вызова.
 * @param n номер аргумента (0..5)
 * @param buf буфер ядра для строки
 * @param max максимальная длина
 * @return длина строки (без нуль-терминатора) или -1 при ошибке
 */
int argstr(int n, char *buf, int max)
{
    uint32 addr;
    if (argaddr(n, &addr) < 0)
        return -1;
    return fetchstr(addr, buf, max);
}

// Прототипы функций, реализующих системные вызовы
extern uint32 sys_chdir(void);
extern uint32 sys_close(void);
extern uint32 sys_dup(void);
extern uint32 sys_exec(void);
extern uint32 sys_exit(void);
extern uint32 sys_fork(void);
extern uint32 sys_fstat(void);
extern uint32 sys_getpid(void);
extern uint32 sys_kill(void);
extern uint32 sys_link(void);
extern uint32 sys_mkdir(void);
extern uint32 sys_mknod(void);
extern uint32 sys_open(void);
extern uint32 sys_pipe(void);
extern uint32 sys_read(void);
extern uint32 sys_sbrk(void);
extern uint32 sys_sleep(void);
extern uint32 sys_unlink(void);
extern uint32 sys_wait(void);
extern uint32 sys_write(void);
extern uint32 sys_uptime(void);

/**
 * @brief Таблица диспетчеризации системных вызовов.
 * Индекс – номер системного вызова (из syscall.h).
 */
static uint32 (*syscalls[])(void) = {
    [SYS_fork]    sys_fork,
    [SYS_exit]    sys_exit,
    [SYS_wait]    sys_wait,
    [SYS_pipe]    sys_pipe,
    [SYS_read]    sys_read,
    [SYS_kill]    sys_kill,
    [SYS_exec]    sys_exec,
    [SYS_fstat]   sys_fstat,
    [SYS_chdir]   sys_chdir,
    [SYS_dup]     sys_dup,
    [SYS_getpid]  sys_getpid,
    [SYS_sbrk]    sys_sbrk,
    [SYS_sleep]   sys_sleep,
    [SYS_uptime]  sys_uptime,
    [SYS_open]    sys_open,
    [SYS_write]   sys_write,
    [SYS_mknod]   sys_mknod,
    [SYS_unlink]  sys_unlink,
    [SYS_link]    sys_link,
    [SYS_mkdir]   sys_mkdir,
    [SYS_close]   sys_close,
};

/**
 * @brief Главный обработчик системных вызовов (вызывается из usertrap).
 * @details Читает номер системного вызова из a7, вызывает соответствующую
 *          функцию из таблицы syscalls, результат помещает в a0.
 *          При неизвестном номере выводит сообщение и возвращает -1.
 */
void syscall(void)
{
    struct proc *p = myproc();
    int num = p->tf->a7;   // номер системного вызова

    if (num > 0 && num < NELEM(syscalls) && syscalls[num]) {
        p->tf->a0 = syscalls[num]();   // результат в a0
    } else {
        printf("%d %s: unknown sys call %d\n", p->pid, p->name, num);
        p->tf->a0 = -1;
    }
}