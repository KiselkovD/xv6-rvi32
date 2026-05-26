/**
 * @file types.h
 * @brief Базовые определения типов для ядра xv6.
 *
 * Содержит простые псевдонимы для стандартных целочисленных типов,
 * используемых в ядре и пользовательских программах.
 *
 * Принципы ОС: переносимость, единообразие типов данных.
 */

typedef unsigned int   uint;     // беззнаковое целое (32 бита)
typedef unsigned short ushort;   // беззнаковое короткое (16 бит)
typedef unsigned char  uchar;    // беззнаковый байт (8 бит)

typedef unsigned char  uint8;    // 8-битное беззнаковое целое
typedef unsigned short uint16;   // 16-битное беззнаковое целое
typedef unsigned int   uint32;   // 32-битное беззнаковое целое
typedef unsigned long long uint64; // 64-битное беззнаковое целое

typedef uint32 pde_t;            // запись каталога страниц (Page Directory Entry)