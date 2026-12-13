/*
        Shared preamble for satellite translation units of fs/shell.
        Skips lib.c asm bodies (owned by tu_lib.c), lib.util.c umbrella/POSIX
        bodies (owned by programs/shell.c), and ui.asm.c bodies (owned by
        tu_ui_asm.c) so every satellite TU compiles fast with zero duplicate
        global symbols.
*/
#define STANDARD_APPLETS
#define LIBRARY_BODIES_ELSEWHERE
#define LIB_UTIL_ASM_NO_IMPL
#define CANVAS_UI_ASM_NO_IMPL
#define LIB_SKIP_UMBRELLA
#define STANDARD_SKIP_ALLOCATOR
#define STANDARD_SKIP_ERROR
#define STANDARD_SKIP_LOCK
#define STANDARD_SKIP_SCAN
#define STANDARD_SKIP_STREAM
#define STANDARD_SKIP_SPOOL
#define STANDARD_SKIP_NUMBERS
#define STANDARD_SKIP_CLOCK
#define STANDARD_SKIP_STDLIB
#define STANDARD_SKIP_PROCESS
#define STANDARD_SKIP_SIGNAL
#define STANDARD_SKIP_FORMAT
#define top_bit_known(value) (63u - (positive)__builtin_clzll((positive)(value)))
#define bottom_bit_known(value) ((positive)__builtin_ctzll((positive)(value)))
#include "../src/lib.util.c"

#ifndef SPARE
#define SPARE __attribute__((unused))
#endif

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_BOOTTIME 7
typedef b64 time_t;
typedef struct tm
{
        b32 tm_sec;
        b32 tm_min;
        b32 tm_hour;
        b32 tm_mday;
        b32 tm_mon;
        b32 tm_year;
        b32 tm_wday;
        b32 tm_yday;
        b32 tm_isdst;
        b64 tm_gmtoff;
        const char address_to tm_zone;
} tm;
extern positive clock_monotonic_nanoseconds();
extern b32 clock_gettime(b32 clock_id, struct timespec address_to out);
extern tm address_to localtime_r(const time_t address_to clock, tm address_to result);
extern bipolar clock_days_from_civil(bipolar year, bipolar month, bipolar day);
extern thread address_to thread_start(fn (address_to entry)(address_any), address_any arg);
extern fn thread_join(thread address_to t);
extern fn claim_standard_descriptors();
extern char address_to getenv(const char address_to name);
extern char address_to getcwd(char address_to buffer, positive size);

#define PARALLEL_MINIMUM_BYTES (256ull << 10)
typedef fn(address_to parallel_job)(address_any context, positive index);
extern positive parallel_width(void);
extern bool parallel_for(parallel_job job, address_any context, positive count,
                         positive bytes);


typedef struct
{
        b64 seconds;
        p32 nanoseconds;
        b32 reserved;
} file_moment;

typedef struct
{
        p32 mask;
        p32 blocksize;
        p64 attributes;
        p32 hard_links;
        p32 owner;
        p32 group;
        p16 mode;
        p16 spare;
        p64 inode;
        p64 size;
        p64 blocks;
        p64 attributes_mask;
        file_moment accessed;
        file_moment created;
        file_moment changed;
        file_moment modified;
        p32 rdev_major;
        p32 rdev_minor;
        p32 device_major;
        p32 device_minor;
        p64 mount_id;
        p8 remainder[104];
} file_facts;

extern HOT bipolar file_look_code(bipolar directory, string_address path,
                                  positive flags, file_facts address_to out);
extern string_address address_to file_environment_all();
extern b32 setenv(string_address name, string_address value, b32 overwrite);
extern bipolar shell_exec_file(string_address path,
                               string_address address_to arguments,
                               positive count,
                               string_address address_to environment);
