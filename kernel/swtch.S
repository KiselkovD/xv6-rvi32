# @file swtch.S
# @brief Переключение контекста между процессами или между процессом и планировщиком.
#
# Сохраняет текущие callee-saved регистры (ra, sp, s0-s11) в структуру context
# по адресу a0, затем загружает сохранённые регистры из структуры context
# по адресу a1 и выполняет ret (возврат на новый адрес ra).
#
# Принципы ОС: контекстное переключение, сохранение/восстановление состояния.
#
# @see proc.h, proc.c

# void swtch(struct context *old, struct context *new);
.globl swtch
swtch:
        # Сохранить текущие регистры в old (a0)
        sw ra, 0(a0)          # return address
        sw sp, 4(a0)          # stack pointer
        sw s0, 8(a0)
        sw s1, 12(a0)
        sw s2, 16(a0)
        sw s3, 20(a0)
        sw s4, 24(a0)
        sw s5, 28(a0)
        sw s6, 32(a0)
        sw s7, 36(a0)
        sw s8, 40(a0)
        sw s9, 44(a0)
        sw s10, 48(a0)
        sw s11, 52(a0)

        # Загрузить новые регистры из new (a1)
        lw ra, 0(a1)
        lw sp, 4(a1)
        lw s0, 8(a1)
        lw s1, 12(a1)
        lw s2, 16(a1)
        lw s3, 20(a1)
        lw s4, 24(a1)
        lw s5, 28(a1)
        lw s6, 32(a1)
        lw s7, 36(a1)
        lw s8, 40(a1)
        lw s9, 44(a1)
        lw s10, 48(a1)
        lw s11, 52(a1)

        ret                   # перейти по адресу, сохранённому в ra