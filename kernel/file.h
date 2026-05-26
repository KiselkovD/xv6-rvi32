/**
 * @file file.h
 * @brief Структуры файлов, inode и устройств.
 *
 * Определяет внутреннее представление открытого файла (file),
 * кэшированного inode, а также таблицу драйверов устройств (devsw).
 *
 * Принципы ОС: унификация ввода-вывода, счётчик ссылок,
 * разделение на типы (pipe, inode, устройство).
 *
 * @see file.c, fs.h, pipe.c
 */

// Тип файла: none, pipe, обычный файл/inode, устройство
struct file {
    enum { FD_NONE, FD_PIPE, FD_INODE, FD_DEVICE } type;
    int ref;           // счётчик ссылок (сколько дескрипторов указывают)
    char readable;     // разрешено чтение?
    char writable;     // разрешена запись?
    struct pipe *pipe; // если type == FD_PIPE
    struct inode *ip;  // если type == FD_INODE или FD_DEVICE
    uint off;          // текущая позиция в файле (для FD_INODE)
    short major;       // старший номер устройства (для FD_DEVICE)
};

// Извлечь старший номер устройства из dev
#define major(dev)  ((dev) >> 16 & 0xFFFF)
// Извлечь младший номер устройства из dev
#define minor(dev)  ((dev) & 0xFFFF)
// Собрать номер устройства из старшего и младшего
#define mkdev(m, n) ((uint)((m) << 16 | (n)))

// Кэшированная копия inode в памяти
struct inode {
    uint dev;           // номер устройства, где находится inode
    uint inum;          // номер inode на устройстве
    int ref;            // счётчик ссылок в памяти
    struct sleeplock lock; // блокировка для защиты полей ниже
    int valid;          // 1, если данные прочитаны с диска

    // ниже – копия полей с диска (struct dinode)
    short type;         // тип файла (T_DIR, T_FILE, T_DEVICE)
    short major;        // для устройств
    short minor;
    short nlink;        // количество жёстких ссылок
    uint size;          // размер в байтах
    uint addrs[NDIRECT + 1]; // номера блоков (прямые + косвенный)
};

// Таблица функций драйверов устройств (по старшему номеру)
struct devsw {
    int (*read)(int, uint32, int);  // функция чтения
    int (*write)(int, uint32, int); // функция записи
};

extern struct devsw devsw[]; // определена в file.c

#define CONSOLE 1   // старший номер устройства консоли