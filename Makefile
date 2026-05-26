# ============================================================================
# Директория для всех сгенерированных при сборке файлов
BUILD_DIR = .output

# Конфигурационные параметры
CPUS ?= 1
MARCH ?= -march=rv32i_zicsr
# CPUS = 4
# MARCH = -march=rv32ia_zicsr

QEMU_MODE = normal
# QEMU_MODE = debug_log
# QEMU_MODE = singlestep

KK = $(BUILD_DIR)/kernel/kernel
# ============================================================================

CFLAGS_BASE = -Wall -Werror -Wno-unused-but-set-variable -O -fno-omit-frame-pointer -ggdb
CFLAGS_BASE += -MD
CFLAGS_BASE += $(MARCH)
CFLAGS_BASE += -mabi=ilp32
CFLAGS_BASE += -mcmodel=medany
CFLAGS_BASE += -ffreestanding -fno-common -nostdlib -mno-relax
CFLAGS_BASE += -I.
CFLAGS_BASE += $(shell $(CC) -fno-stack-protector -E -x c /dev/null >/dev/null 2>&1 && echo -fno-stack-protector)

ifneq ($(shell $(CC) -dumpspecs 2>/dev/null | grep -e '[^f]no-pie'),)
CFLAGS_BASE += -fno-pie -no-pie
endif
ifneq ($(shell $(CC) -dumpspecs 2>/dev/null | grep -e '[^f]nopie'),)
CFLAGS_BASE += -fno-pie -nopie
endif

CFLAGS = $(CFLAGS_BASE)

QEMU_BASE = qemu-system-riscv32 -monitor telnet:127.0.0.1:55555,server,nowait
ifeq ($(QEMU_MODE), normal)
    QEMU = $(QEMU_BASE)
else ifeq ($(QEMU_MODE), debug_log)
    QEMU = $(QEMU_BASE) -d in_asm,nochain -D qemu.log
else ifeq ($(QEMU_MODE), singlestep)
    QEMU = $(QEMU_BASE) -singlestep -d in_asm,exec,cpu -D qemu_execution.log
endif



K = kernel
U = user

# Объектные файлы (внутри BUILD_DIR)
OBJS = \
  $(BUILD_DIR)/$K/entry.o \
  $(BUILD_DIR)/$K/start.o \
  $(BUILD_DIR)/$K/console.o \
  $(BUILD_DIR)/$K/printf.o \
  $(BUILD_DIR)/$K/uart.o \
  $(BUILD_DIR)/$K/kalloc.o \
  $(BUILD_DIR)/$K/spinlock.o \
  $(BUILD_DIR)/$K/string.o \
  $(BUILD_DIR)/$K/main.o \
  $(BUILD_DIR)/$K/vm.o \
  $(BUILD_DIR)/$K/proc.o \
  $(BUILD_DIR)/$K/swtch.o \
  $(BUILD_DIR)/$K/trampoline.o \
  $(BUILD_DIR)/$K/trap.o \
  $(BUILD_DIR)/$K/syscall.o \
  $(BUILD_DIR)/$K/sysproc.o \
  $(BUILD_DIR)/$K/bio.o \
  $(BUILD_DIR)/$K/fs.o \
  $(BUILD_DIR)/$K/log.o \
  $(BUILD_DIR)/$K/sleeplock.o \
  $(BUILD_DIR)/$K/file.o \
  $(BUILD_DIR)/$K/pipe.o \
  $(BUILD_DIR)/$K/exec.o \
  $(BUILD_DIR)/$K/sysfile.o \
  $(BUILD_DIR)/$K/kernelvec.o \
  $(BUILD_DIR)/$K/plic.o \
  $(BUILD_DIR)/$K/ramdisk.o \
  $(BUILD_DIR)/$K/fsimg.o \
  $(BUILD_DIR)/$K/sync_stubs.o

# Определение тулчейна
TOOLPREFIX ?= riscv32-unknown-elf-
ifndef TOOLPREFIX
TOOLPREFIX := $(shell if riscv32-unknown-elf-objdump -i 2>&1 | grep 'elf64-big' >/dev/null 2>&1; \
	then echo 'riscv32-unknown-elf-'; \
	elif riscv32-linux-gnu-objdump -i 2>&1 | grep 'elf64-big' >/dev/null 2>&1; \
	then echo 'riscv32-linux-gnu-'; \
	else echo "***" 1>&2; \
	echo "*** Error: Couldn't find an riscv32 version of GCC/binutils." 1>&2; \
	echo "*** To turn off this error, run 'gmake TOOLPREFIX= ...'." 1>&2; \
	echo "***" 1>&2; exit 1; fi)
endif

CC = $(TOOLPREFIX)gcc
AS = $(TOOLPREFIX)gas
LD = $(TOOLPREFIX)ld
OBJCOPY = $(TOOLPREFIX)objcopy
OBJDUMP = $(TOOLPREFIX)objdump

LDFLAGS = -z max-page-size=4096

# Создание необходимых поддиректорий
$(BUILD_DIR)/$(K) $(BUILD_DIR)/$(U) $(BUILD_DIR)/mkfs:
	mkdir -p $@

# Правила компиляции для ядра
$(BUILD_DIR)/$(K)/%.o: $(K)/%.S | $(BUILD_DIR)/$(K)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/$(K)/%.o: $(K)/%.c | $(BUILD_DIR)/$(K)
	$(CC) $(CFLAGS) -c -o $@ $<

# Правила компиляции для пользовательского кода
$(BUILD_DIR)/$(U)/%.o: $(U)/%.S | $(BUILD_DIR)/$(U)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/$(U)/%.o: $(U)/%.c | $(BUILD_DIR)/$(U)
	$(CC) $(CFLAGS) -c -o $@ $<

# Ядро
$(BUILD_DIR)/$K/kernel: $(OBJS) $K/kernel.ld $(BUILD_DIR)/$U/initcode | $(BUILD_DIR)/$(K)
	$(LD) $(LDFLAGS) -T $K/kernel.ld -o $@ $(OBJS)
	$(OBJDUMP) -S $@ > $(BUILD_DIR)/$K/kernel.asm
	$(OBJDUMP) -t $@ | sed '1,/SYMBOL TABLE/d; s/ .* / /; /^$$/d' > $(BUILD_DIR)/$K/kernel.sym

# initcode
$(BUILD_DIR)/$U/initcode: $U/initcode.S | $(BUILD_DIR)/$(U)
	$(CC) $(CFLAGS) -nostdinc -I. -Ikernel -c $< -o $(BUILD_DIR)/$U/initcode.o
	$(LD) $(LDFLAGS) -N -e start -Ttext 0 -o $(BUILD_DIR)/$U/initcode.out $(BUILD_DIR)/$U/initcode.o
	$(OBJCOPY) -S -O binary $(BUILD_DIR)/$U/initcode.out $@
	$(OBJDUMP) -S $(BUILD_DIR)/$U/initcode.o > $(BUILD_DIR)/$U/initcode.asm

# fsimg.o (образ диска) – использует fs.img из корня
$(BUILD_DIR)/$K/fsimg.o: $(BUILD_DIR)/fs.img | $(BUILD_DIR)/$(K)
	$(LD) -r -b binary -o $@ $<

# usys.S и usys.o
$(BUILD_DIR)/$U/usys.S: $U/usys.pl | $(BUILD_DIR)/$(U)
	perl $< > $@

$(BUILD_DIR)/$U/usys.o: $(BUILD_DIR)/$U/usys.S | $(BUILD_DIR)/$(U)
	$(CC) $(CFLAGS) -c -o $@ $<

# Пользовательские библиотеки
ULIB = \
  $(BUILD_DIR)/$U/ulib.o \
  $(BUILD_DIR)/$U/usys.o \
  $(BUILD_DIR)/$U/printf.o \
  $(BUILD_DIR)/$U/umalloc.o

# Правило для пользовательских программ (шаблон _%)
$(BUILD_DIR)/$U/_%: $(BUILD_DIR)/$U/%.o $(ULIB) | $(BUILD_DIR)/$(U)
	$(LD) $(LDFLAGS) -N -e main -Ttext 0 -o $@ $^
	$(OBJDUMP) -S $@ > $(BUILD_DIR)/$U/$*.asm
	$(OBJDUMP) -t $@ | sed '1,/SYMBOL TABLE/d; s/ .* / /; /^$$/d' > $(BUILD_DIR)/$U/$*.sym

# sh.o (особое предупреждение)
$(BUILD_DIR)/$U/sh.o: $U/sh.c | $(BUILD_DIR)/$(U)
	$(CC) $(CFLAGS) -Wno-infinite-recursion -c -o $@ $<

# mkfs (хостовая утилита)
$(BUILD_DIR)/mkfs/mkfs: mkfs/mkfs.c $K/fs.h | $(BUILD_DIR)/mkfs
	gcc -Werror -Wall -I. -o $@ $<

# Список пользовательских программ
UPROGS = \
  $(BUILD_DIR)/$U/_cat \
  $(BUILD_DIR)/$U/_echo \
  $(BUILD_DIR)/$U/_forktest \
  $(BUILD_DIR)/$U/_grep \
  $(BUILD_DIR)/$U/_init \
  $(BUILD_DIR)/$U/_kill \
  $(BUILD_DIR)/$U/_ln \
  $(BUILD_DIR)/$U/_ls \
  $(BUILD_DIR)/$U/_mkdir \
  $(BUILD_DIR)/$U/_rm \
  $(BUILD_DIR)/$U/_sh \
  $(BUILD_DIR)/$U/_stressfs \
  $(BUILD_DIR)/$U/_usertests \
  $(BUILD_DIR)/$U/_tinyc \
  $(BUILD_DIR)/$U/_wc \
  $(BUILD_DIR)/$U/_zombie

# Образ файловой системы (fs.img в корне)
$(BUILD_DIR)/fs.img: $(BUILD_DIR)/mkfs/mkfs $(UPROGS)
	$(BUILD_DIR)/mkfs/mkfs $@ $(UPROGS)

# Очистка
clean:
	rm -rf $(BUILD_DIR)
	rm -f .gdbinit
	rm -f fs.img
	rm -f mkfs/mkfs
	rm -f kernel/kernel kernel/*.o kernel/*.d kernel/*.asm kernel/*.sym
	rm -f user/*.o user/*.d user/*.asm user/*.sym user/initcode user/initcode.out user/usys.S
	rm -f $(UPROGS)

# Запуск QEMU
GDBPORT = $(shell expr `id -u` % 5000 + 25000)
QEMUGDB = $(shell if $(QEMU) -help | grep -q '^-gdb'; \
	then echo "-gdb tcp::$(GDBPORT)"; \
	else echo "-s -p $(GDBPORT)"; fi)

QEMUOPTS = -machine virt -bios none -kernel $(BUILD_DIR)/$K/kernel -m 1024M -smp $(CPUS) -nographic

qemu: $(BUILD_DIR)/$K/kernel $(BUILD_DIR)/fs.img
	$(QEMU) $(QEMUOPTS)

.gdbinit: .gdbinit.tmpl-riscv
	sed "s/:1234/:$(GDBPORT)/" < $^ > $@

qemu-gdb: $(BUILD_DIR)/$K/kernel .gdbinit $(BUILD_DIR)/fs.img
	@echo "*** Now run 'gdb' in another window." 1>&2
	$(QEMU) $(QEMUOPTS) -S $(QEMUGDB)

# Raw hex/bin
$(BUILD_DIR)/kernel.raw.hex: $(BUILD_DIR)/$K/kernel
	$(OBJCOPY) -O binary $< $(BUILD_DIR)/kernel.tmp.bin
	xxd -p -c 4 $(BUILD_DIR)/kernel.tmp.bin > $@
	rm $(BUILD_DIR)/kernel.tmp.bin

$(BUILD_DIR)/kernel.raw.bin: $(BUILD_DIR)/kernel.raw.hex
	xxd -r -p $< > $@

qemu-raw: $(BUILD_DIR)/kernel.raw.bin
	$(QEMU) -machine virt -bios none -m 1024M -smp $(CPUS) -nographic \
	  -device loader,file=$<,addr=0x80000000

# Прочие цели (dist, tar, kernel-info, export) – без изменений
EXTRA = \
	mkfs.c ulib.c user.h cat.c echo.c forktest.c grep.c kill.c \
	ln.c ls.c mkdir.c rm.c stressfs.c usertests.c wc.c zombie.c \
	printf.c umalloc.c \
	README dot-bochsrc *.pl \
	.gdbinit.tmpl gdbutil

dist:
	rm -rf dist
	mkdir dist
	for i in $(FILES); do \
		grep -v PAGEBREAK $$i >dist/$$i; \
	done
	sed '/CUT HERE/,$$d' Makefile >dist/Makefile
	echo >dist/runoff.spec
	cp $(EXTRA) dist

dist-test:
	rm -rf dist
	make dist
	rm -rf dist-test
	mkdir dist-test
	cp dist/* dist-test
	cd dist-test; $(MAKE) print
	cd dist-test; $(MAKE) bochs || true
	cd dist-test; $(MAKE) qemu

tar:
	rm -rf /tmp/xv6
	mkdir -p /tmp/xv6
	cp dist/* dist/.gdbinit.tmpl /tmp/xv6
	(cd /tmp; tar cf - xv6) | gzip >xv6-rev10.tar.gz

kernel-info:
	@echo "=== 1. File type ==="
	file $(KK)
	@echo ""
	@echo "=== 2. Size and permissions ==="
	ls -la $(KK)
	@echo ""
	@echo "=== 3. ELF header (first 64 bytes) ==="
	hexdump -C $(KK) | head -5
	@echo ""
	@echo "=== 4. ELF header info ==="
	riscv32-unknown-elf-readelf -h $(KK)
	@echo ""
	@echo "=== 5. Section headers ==="
	riscv32-unknown-elf-readelf -S $(KK)
	@echo ""
	@echo "=== 6. Program headers ==="
	riscv32-unknown-elf-readelf -l $(KK)
	@echo ""
	@echo "=== 7. Disassembly first 256 bytes ==="
	riscv32-unknown-elf-objdump -d --start-address=0x80000000 --stop-address=0x80000100 $(KK)

export:
	@find . -type f ! -name "txt.txt" | while read file; do \
		echo ""; \
		echo "// $$file"; \
		if [ -f "$$file" ]; then \
			size=$$(wc -c < "$$file"); \
			if [ $$size -gt 1048576 ]; then \
				echo "// skipped: file too large ($$file)"; \
				continue; \
			fi; \
			if file "$$file" | grep -q "text"; then \
				cat "$$file"; \
			else \
				echo "// skipped: binary file ($$file)"; \
			fi; \
			echo ""; \
			echo "// ---"; \
		fi; \
	done > txt.txt

.PHONY: all clean qemu qemu-gdb qemu-raw kernel-info dist dist-test tar export