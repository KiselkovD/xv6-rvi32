/**
 * @file riscv.h
 * @brief Работа с регистрами RISC-V, управление прерываниями и страничной памятью (Sv32).
 *
 * Предоставляет inline-функции для чтения/записи системных регистров (CSR),
 * макросы для работы с таблицами страниц (PTE, PGSIZE, PXMASK) и
 * вспомогательные функции включения/отключения прерываний.
 *
 * Принципы ОС: доступ к привилегированным регистрам, управление прерываниями,
 * страничная адресация (SV32 для 32-бит RISC-V).
 *
 * @see start.c, trap.c, vm.c
 */

// ============================================================================
// Идентификация ядра (hartid)
// ============================================================================

/**
 * @brief Прочитать номер текущего процессорного ядра (hartid) из регистра mhartid.
 * @return номер hart (0 .. NCPU-1)
 */
static inline uint32 r_mhartid(void)
{
    uint32 x;
    asm volatile("csrr %0, mhartid" : "=r" (x));
    return x;
}

// ============================================================================
// Регистр mstatus (машинный статус)
// ============================================================================

#define MSTATUS_MPP_MASK (3L << 11)   // маска для битов MPP (предыдущий режим)
#define MSTATUS_MPP_M    (3L << 11)   // режим машинный (Machine)
#define MSTATUS_MPP_S    (1L << 11)   // режим супервизора (Supervisor)
#define MSTATUS_MPP_U    (0L << 11)   // режим пользователя (User)
#define MSTATUS_MIE      (1L << 3)    // глобальное разрешение прерываний в машинном режиме

/** @brief Прочитать mstatus. */
static inline uint32 r_mstatus(void)
{
    uint32 x;
    asm volatile("csrr %0, mstatus" : "=r" (x));
    return x;
}

/** @brief Записать mstatus. */
static inline void w_mstatus(uint32 x)
{
    asm volatile("csrw mstatus, %0" : : "r" (x));
}

/** @brief Записать mepc (адрес возврата из исключения в машинном режиме). */
static inline void w_mepc(uint32 x)
{
    asm volatile("csrw mepc, %0" : : "r" (x));
}

// ============================================================================
// Регистр sstatus (статус супервизора)
// ============================================================================

#define SSTATUS_SPP (1L << 8)   // предыдущий режим (1 – Supervisor, 0 – User)
#define SSTATUS_SPIE (1L << 5)  // предыдущее разрешение прерываний Supervisor
#define SSTATUS_UPIE (1L << 4)  // предыдущее разрешение прерываний User
#define SSTATUS_SIE  (1L << 1)  // разрешение прерываний Supervisor
#define SSTATUS_UIE  (1L << 0)  // разрешение прерываний User

/** @brief Прочитать sstatus. */
static inline uint32 r_sstatus(void)
{
    uint32 x;
    asm volatile("csrr %0, sstatus" : "=r" (x));
    return x;
}

/** @brief Записать sstatus. */
static inline void w_sstatus(uint32 x)
{
    asm volatile("csrw sstatus, %0" : : "r" (x));
}

// ============================================================================
// Регистры прерываний супервизора: sip (ожидающие) и sie (разрешённые)
// ============================================================================

/** @brief Прочитать sip (Supervisor Interrupt Pending). */
static inline uint32 r_sip(void)
{
    uint32 x;
    asm volatile("csrr %0, sip" : "=r" (x));
    return x;
}

/** @brief Записать sip. */
static inline void w_sip(uint32 x)
{
    asm volatile("csrw sip, %0" : : "r" (x));
}

#define SIE_SEIE (1L << 9)   // разрешить внешние прерывания (UART, диск)
#define SIE_STIE (1L << 5)   // разрешить таймерные прерывания
#define SIE_SSIE (1L << 1)   // разрешить программные прерывания

/** @brief Прочитать sie (Supervisor Interrupt Enable). */
static inline uint32 r_sie(void)
{
    uint32 x;
    asm volatile("csrr %0, sie" : "=r" (x));
    return x;
}

/** @brief Записать sie. */
static inline void w_sie(uint32 x)
{
    asm volatile("csrw sie, %0" : : "r" (x));
}

// ============================================================================
// Регистры машинных прерываний: mie
// ============================================================================

#define MIE_MEIE (1L << 11)  // внешние прерывания в машинном режиме
#define MIE_MTIE (1L << 7)   // таймерные прерывания в машинном режиме
#define MIE_MSIE (1L << 3)   // программные прерывания в машинном режиме

/** @brief Прочитать mie (Machine Interrupt Enable). */
static inline uint32 r_mie(void)
{
    uint32 x;
    asm volatile("csrr %0, mie" : "=r" (x));
    return x;
}

/** @brief Записать mie. */
static inline void w_mie(uint32 x)
{
    asm volatile("csrw mie, %0" : : "r" (x));
}

// ============================================================================
// Регистры sepc (исключения в супервизоре)
// ============================================================================

/** @brief Записать sepc (адрес возврата из исключения). */
static inline void w_sepc(uint32 x)
{
    asm volatile("csrw sepc, %0" : : "r" (x));
}

/** @brief Прочитать sepc. */
static inline uint32 r_sepc(void)
{
    uint32 x;
    asm volatile("csrr %0, sepc" : "=r" (x));
    return x;
}

// ============================================================================
// Делегирование прерываний и исключений
// ============================================================================

/** @brief Прочитать medeleg (делегирование исключений машинному режиму). */
static inline uint32 r_medeleg(void)
{
    uint32 x;
    asm volatile("csrr %0, medeleg" : "=r" (x));
    return x;
}

/** @brief Записать medeleg. */
static inline void w_medeleg(uint32 x)
{
    asm volatile("csrw medeleg, %0" : : "r" (x));
}

/** @brief Прочитать mideleg (делегирование прерываний). */
static inline uint32 r_mideleg(void)
{
    uint32 x;
    asm volatile("csrr %0, mideleg" : "=r" (x));
    return x;
}

/** @brief Записать mideleg. */
static inline void w_mideleg(uint32 x)
{
    asm volatile("csrw mideleg, %0" : : "r" (x));
}

// ============================================================================
// Векторы прерываний (stvec, mtvec)
// ============================================================================

/** @brief Записать stvec (адрес обработчика ловушек супервизора). */
static inline void w_stvec(uint32 x)
{
    asm volatile("csrw stvec, %0" : : "r" (x));
}

/** @brief Прочитать stvec. */
static inline uint32 r_stvec(void)
{
    uint32 x;
    asm volatile("csrr %0, stvec" : "=r" (x));
    return x;
}

/** @brief Записать mtvec (адрес обработчика ловушек машинного режима). */
static inline void w_mtvec(uint32 x)
{
    asm volatile("csrw mtvec, %0" : : "r" (x));
}

// ============================================================================
// Таблицы страниц (SV32)
// ============================================================================

#define SATP_SV32 (1L << 31)                     // режим страничной адресации Sv32
#define MAKE_SATP(pagetable) (SATP_SV32 | (((uint32)(pagetable)) >> 12)) // сформировать значение satp

/** @brief Записать satp (корень таблицы страниц). */
static inline void w_satp(uint32 x)
{
    asm volatile("csrw satp, %0" : : "r" (x));
}

/** @brief Прочитать satp. */
static inline uint32 r_satp(void)
{
    uint32 x;
    asm volatile("csrr %0, satp" : "=r" (x));
    return x;
}

// ============================================================================
// Вспомогательные регистры (sscratch, mscratch, scause, stval, counteren, time)
// ============================================================================

/** @brief Записать sscratch (временное хранилище для trampoline). */
static inline void w_sscratch(uint32 x)
{
    asm volatile("csrw sscratch, %0" : : "r" (x));
}

/** @brief Записать mscratch (временное хранилище для обработчика таймера). */
static inline void w_mscratch(uint32 x)
{
    asm volatile("csrw mscratch, %0" : : "r" (x));
}

/** @brief Прочитать scause (причина исключения/прерывания). */
static inline uint32 r_scause(void)
{
    uint32 x;
    asm volatile("csrr %0, scause" : "=r" (x));
    return x;
}

/** @brief Прочитать stval (дополнительная информация об исключении). */
static inline uint32 r_stval(void)
{
    uint32 x;
    asm volatile("csrr %0, stval" : "=r" (x));
    return x;
}

/** @brief Записать mcounteren (разрешение счётчиков в машинном режиме). */
static inline void w_mcounteren(uint32 x)
{
    asm volatile("csrw mcounteren, %0" : : "r" (x));
}

/** @brief Прочитать mcounteren. */
static inline uint32 r_mcounteren(void)
{
    uint32 x;
    asm volatile("csrr %0, mcounteren" : "=r" (x));
    return x;
}

/** @brief Прочитать таймер (time, количество циклов с момента загрузки). */
static inline uint32 r_time(void)
{
    uint32 x;
    asm volatile("csrr %0, time" : "=r" (x));
    return x;
}

// ============================================================================
// Управление прерываниями
// ============================================================================

/** @brief Включить все прерывания супервизора (таймер, внешние, программные). */
static inline void intr_on(void)
{
    w_sie(r_sie() | SIE_SEIE | SIE_STIE | SIE_SSIE);
    w_sstatus(r_sstatus() | SSTATUS_SIE);
}

/** @brief Выключить прерывания супервизора. */
static inline void intr_off(void)
{
    w_sstatus(r_sstatus() & ~SSTATUS_SIE);
}

/** @brief Проверить, включены ли прерывания супервизора. */
static inline int intr_get(void)
{
    uint32 x = r_sstatus();
    return (x & SSTATUS_SIE) != 0;
}

// ============================================================================
// Доступ к регистрам общего назначения (sp, tp, ra)
// ============================================================================

/** @brief Прочитать указатель стека (sp). */
static inline uint32 r_sp(void)
{
    uint32 x;
    asm volatile("mv %0, sp" : "=r" (x));
    return x;
}

/** @brief Прочитать tp (thread pointer – хранит hartid). */
static inline uint32 r_tp(void)
{
    uint32 x;
    asm volatile("mv %0, tp" : "=r" (x));
    return x;
}

/** @brief Записать tp. */
static inline void w_tp(uint32 x)
{
    asm volatile("mv tp, %0" : : "r" (x));
}

/** @brief Прочитать ra (return address). */
static inline uint32 r_ra(void)
{
    uint32 x;
    asm volatile("mv %0, ra" : "=r" (x));
    return x;
}

// ============================================================================
// Кэш TLB
// ============================================================================

/** @brief Сбросить Translation Lookaside Buffer (TLB). */
static inline void sfence_vma(void)
{
    asm volatile("sfence.vma zero, zero");
}

// ============================================================================
// Константы для работы со страницами (4 КБ)
// ============================================================================

#define PGSIZE   4096          // размер страницы (байт)
#define PGSHIFT  12            // число битов на смещение внутри страницы

#define PGROUNDUP(sz)   (((sz) + PGSIZE - 1) & ~(PGSIZE - 1))   // выровнять вверх
#define PGROUNDDOWN(a)  ((a) & ~(PGSIZE - 1))                   // выровнять вниз

// ============================================================================
// Биты в записи таблицы страниц (PTE)
// ============================================================================

#define PTE_V (1L << 0)   // запись действительна (valid)
#define PTE_R (1L << 1)   // разрешено чтение
#define PTE_W (1L << 2)   // разрешена запись
#define PTE_X (1L << 3)   // разрешено исполнение
#define PTE_U (1L << 4)   // доступно из пользовательского режима

// Преобразование физического адреса в PTE (сдвиг для хранения в 32-битном слове)
#define PA2PTE(pa) ((((uint32)(pa)) >> 12) << 10)

// Обратное преобразование PTE в физический адрес
#define PTE2PA(pte) (((pte) >> 10) << 12)

// Получить флаги из PTE (младшие 10 бит)
#define PTE_FLAGS(pte) ((pte) & 0x3FF)

// ============================================================================
// Извлечение индексов для двухуровневой таблицы страниц (SV32)
// ============================================================================

#define PXMASK          0x3FF   // 10 бит для индекса (для двух уровней)
#define PXSHIFT(level)  (PGSHIFT + (10 * (level)))   // сдвиг для уровня (level=0 или 1)
#define PX(level, va)   ((((uint32)(va)) >> PXSHIFT(level)) & PXMASK)  // извлечь индекс уровня

// ============================================================================
// Максимальный виртуальный адрес (32 бита)
// ============================================================================

// Для 32-битной RISC-V верхняя граница – 2^32 – 1
#define MAXVA 0xFFFFFFFF

// ============================================================================
// Типы для работы с таблицами страниц
// ============================================================================

typedef uint32 pte_t;               // запись таблицы страниц (Page Table Entry)
typedef uint32 *pagetable_t;        // указатель на таблицу страниц (массив из 1024 pte_t)