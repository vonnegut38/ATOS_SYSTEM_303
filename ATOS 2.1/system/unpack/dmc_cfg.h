/* dmc_unrar configuration for UNRAR.APP (freestanding m68k) */
#define DMC_UNRAR_32BIT 1
#define DMC_UNRAR_DISABLE_MALLOC 1
#define DMC_UNRAR_DISABLE_STDIO 1
#define DMC_UNRAR_DISABLE_WIN32 1
#define DMC_UNRAR_DISABLE_BE32TOH_BE64TOH 1
#define DMC_UNRAR_MAX_DICT_SIZE (8u * 1024u * 1024u)
#define DMC_UNRAR_MAX_PPMD_SIZE_MB 12u
#ifndef NDEBUG
#define NDEBUG 1
#endif
