// FatFs's configuration (third_party/fatfs), for the SD card: FAT16, FAT32 and exFAT, long names in
// UTF-8, without the functions the firmware doesn't use. Its buffers are static.
#define FFCONF_DEF 80386 // the revision ff.h expects (R0.16)

#define FF_FS_READONLY  0
#define FF_FS_MINIMIZE  0
#define FF_USE_FIND     0
#define FF_USE_MKFS     0
#define FF_USE_FASTSEEK 0
#define FF_USE_EXPAND   0
#define FF_USE_CHMOD    0
#define FF_USE_LABEL    0
#define FF_USE_FORWARD  0
#define FF_USE_STRFUNC  0
#define FF_PRINT_LLI    0
#define FF_PRINT_FLOAT  0
#define FF_STRF_ENCODE  0

// short (8.3) names in the US code page; long ones (up to 255 UTF-16 units) in a static buffer, as
// UTF-8
#define FF_CODE_PAGE   437
#define FF_USE_LFN     1
#define FF_MAX_LFN     255
#define FF_LFN_UNICODE 2
#define FF_LFN_BUF     255
#define FF_SFN_BUF     12

// paths always from the root
#define FF_FS_RPATH 0

#define FF_VOLUMES         1
#define FF_STR_VOLUME_ID   0
#define FF_VOLUME_STRS     "SD"
#define FF_MULTI_PARTITION 0 // the first FAT partition, or a card without partitions
#define FF_MIN_SS          512
#define FF_MAX_SS          512
#define FF_LBA64           0
#define FF_MIN_GPT         0x10000000
#define FF_USE_TRIM        0

// one sector buffer, the volume's, shared by its files
#define FF_FS_TINY  1
#define FF_FS_EXFAT 1

// files written get get_fattime()'s date (storage.cpp)
#define FF_FS_NORTC    0
#define FF_FS_CRTIME   0
#define FF_FS_NOFSINFO 0

#define FF_FS_LOCK      0
#define FF_FS_REENTRANT 0
#define FF_FS_TIMEOUT   1000
