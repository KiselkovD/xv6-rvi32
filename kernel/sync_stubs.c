/**
 * @file sync_stubs.c
 * @brief Заглушки для атомарных операций (без поддержки A-расширения RISC-V).
 *
 * Предоставляет программные реализации __sync_lock_test_and_set_4,
 * __sync_lock_release_4 и __sync_synchronize для использования в
 * одноядерной среде без аппаратной поддержки атомарных инструкций.
 * Эти функции используются спин-блокировками (spinlock.c).
 *
 * Принципы ОС: атомарность, синхронизация, совместимость.
 *
 * @see spinlock.c
 */

/**
 * @brief Атомарный test-and-set для одноядерного окружения.
 * @param ptr указатель на переменную (volatile для предотвращения оптимизаций)
 * @param val новое значение
 * @return старое значение переменной
 *
 * @details В одноядерной системе без прерываний между чтением и записью
 *          невозможно перемежать, поэтому достаточно простого чтения и записи.
 *          Прерывания должны быть отключены вызывающим кодом.
 */
unsigned int __sync_lock_test_and_set_4(volatile void *ptr, unsigned int val)
{
    volatile unsigned int *p = (volatile unsigned int*)ptr;
    unsigned int old = *p;
    *p = val;
    return old;
}

/**
 * @brief Атомарный release (сброс) для одноядерного окружения.
 * @param ptr указатель на переменную
 *
 * @details Устанавливает значение в 0 (освобождает блокировку).
 *          Вызывающий код должен отключать прерывания.
 */
void __sync_lock_release_4(volatile void *ptr)
{
    volatile unsigned int *p = (volatile unsigned int*)ptr;
    *p = 0;
}

/**
 * @brief Барьер памяти (memory barrier) для одноядерной системы.
 *
 * @details В одноядерной системе без переупорядочивания операций
 *          аппаратурой достаточно барьера для компилятора (asm volatile),
 *          чтобы предотвратить перестановки инструкций.
 */
void __sync_synchronize(void)
{
    // memory barrier not needed for single-core simulation
    asm volatile("" ::: "memory");
}