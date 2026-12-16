/*
        init is what the kernel execs.

        It remains a command in the multicall binary, but its responsibility is
        the Moonwater host. Distribution-root policy belongs to src/bowl.
*/

// init -----------------------------------------------------------
#define init_label TERM_BOLD "[Init]" TERM_RESET " "
#define init_program "/shell"

// A shell that dies immediately would otherwise be restarted as fast as the
// machine can fork, forever. Backing off turns that into something a person
// can read and interrupt rather than a spin.
#define RESTART_BACKOFF_NS 250000000
#define RESTART_BACKOFF_MAX_NS 4000000000
#define RESTART_BACKOFF_AFTER 3

// A shell that stayed up this long was doing its job, so whatever came before
// it is not a crash loop and the backoff starts over.
#define SHELL_SETTLED_NS 2000000000

#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 1
#endif

// Raw kernel return values: there is no errno here, a failed call comes back
// as the negated error itself.
#define ERROR_NO_CHILDREN (-10)

// PID 1 has two jobs: start the first program, and reap every orphan the
// system ever produces. It must not exec into the shell -- doing that makes
// the shell PID 1, so the kernel panics the moment the shell exits, and
// nothing is left to reap anything.

static string_address init_argv[] = {init_program, null};
//      What init hands what it starts: not the kernel's HOME=/ and
//      TERM=linux, but root's home, which the shell no longer makes up for
//      itself when nothing gave it one.
static string_address init_envp[] = {"HOME=/root", null};

/*
        The network, brought up by the system rather than by whoever logs in.

        ip watch configures whatever is plugged in and then waits on a netlink
        socket for a link to gain or lose carrier, so a machine that boots with
        a cable in is on the network before the prompt appears, and one whose
        cable is moved follows it without anybody typing anything.

        It is started here rather than from the shell's profile because it is
        not a shell thing: a machine with no interactive session should still
        be reachable, and a shell that exits should not take the network with
        it.

        /ip is the shell under another name, like every other utility, so this
        costs no second binary.
*/
#define network_program "/ip"

static string_address network_argv[] = {(string_address)network_program,
                                 (string_address) "watch", null};

/*
        The disks, settled before any shell starts.

        moonwater boot finds an installed Moonwater and mounts its data over
        the directories it keeps, or leaves a question for the first terminal.
        The shell waits for it because a shell that started first would have
        read /root before the disk's /root was there -- but only so long: a
        service stuck on a bad disk costs this wait and no more, and the
        shell starts anyway.
*/
#define settle_program "/moonwater"
#define SETTLE_WAIT_NS 20000000000
#define WAIT_NO_HANG 1

static string_address settle_argv[] = {(string_address)settle_program,
                                (string_address) "boot", null};

/*
        The machine process, the rover runner (src/rover/runner.c). Started
        with the network, not after the disks: it waits for boot's verdict
        before anything reads /root. /shell -c once at boot, not per event:
        the kernel hands events to it, and its ring, while it is attached. A clean 0 or 1 is an orderly stop or a refused
        attach; those are not a crash loop.
*/
#define machine_program "/shell"
#define MACHINE_SETTLED_NS 1000000000
#define MACHINE_GIVE_UP 5

static string_address machine_argv[] = {(string_address)machine_program,
                                 (string_address) "-c",
                                 (string_address) "moonwater machine", null};

//      A watcher that dies this quickly is not going to work on the next try
//      either -- a missing /ip, most likely -- so say so once and stop.
#define NETWORK_SETTLED_NS 1000000000
#define NETWORK_GIVE_UP 3

/* Start every boot service through the shared final-executable decision.
   The old direct Spark request skipped target-specific run, flag and network
   policy.  Boot starts two long-lived services, so the one fork also removes
   a private launch backend without affecting steady-state performance. */
static bipolar start_service(string_address path,
                             string_address address_to arguments,
                             positive count)
{
        bipolar child = system_fork();

        if (child == 0)
        {
                (void)shell_exec_file(path, arguments, count, init_envp);
                system_call_1(syscall(exit), 127);
        }

        return child;
}

/*
        A boot service, by what the console calls it and what is run.
*/
typedef struct
{
        string_address name;
        string_address path;
        string_address address_to arguments;
        positive count;
} init_service;

typedef bipolar (*init_starter)(string_address path, string_address address_to arguments,
                                positive count);

static const init_service init_settle = {(string_address) "moonwater boot",
                                         (string_address)settle_program, settle_argv, 2};
#ifndef SHELL_NO_UTILITIES
static const init_service init_network = {(string_address) "ip watch",
                                          (string_address)network_program, network_argv, 2};
#endif
static const init_service init_machine = {(string_address) "the machine script",
                                          (string_address)machine_program, machine_argv, 3};

static positive machine_restart_wait(positive failures);

/*
        A boot service started by start (start_service, but for the checks),
        and a start that fails said on the console with its reason and tried
        again: at once, and then after machine_restart_wait's pause for that
        many failures in a row, the machine process's own, 250 ms doubling.
        MACHINE_GIVE_UP of them in a row are said, and the service is left
        alone (-1). A fork that failed -- clone's EAGAIN or ENOMEM, on a
        machine short of processes or of memory -- was neither said nor tried
        again: the settle, network or machine service was not there for the
        rest of the boot, and nothing on the screen said why.
*/
static bipolar init_service_start(writer say, init_starter start,
                                  const init_service address_to service)
{
        for (positive failures = 1;; failures++)
        {
                bipolar child = start(service->path, service->arguments, service->count);

                if (child > 0)
                        return child;

                string_format(say, init_label "could not start %s: %b\n", service->name, child);
                log_flush();
                if (failures >= MACHINE_GIVE_UP)
                {
                        string_format(say, init_label "%s did not start in %p tries; leaving "
                                                      "it alone\n",
                                      service->name, failures);
                        log_flush();
                        return -1;
                }
                host_pause(machine_restart_wait(failures));
        }
}



/*
        How long before the machine process is started again, by how many
        times in a row it has not stayed. The first failure is tried at once,
        as it was, and after that the shell's own steps, 250 ms doubling to
        four seconds: a machine that failed because something it needs was
        not there yet (the last process still leaving, a device node) is
        given the moment that takes, and one that never will is given up on
        after the same few tries.
*/
static positive machine_restart_wait(positive failures)
{
        positive wait = 0;

        for (positive step = 1; step < failures && wait < RESTART_BACKOFF_MAX_NS; step++)
                wait = wait ? wait * 2 : RESTART_BACKOFF_NS;
        return wait < RESTART_BACKOFF_MAX_NS ? wait : RESTART_BACKOFF_MAX_NS;
}

/*
        Waits for the settling service to end, or for SETTLE_WAIT_NS to pass.
        The service's pidfd is polled with the time left, so the boot goes on
        the moment the service ends; a loop that slept 20 ms between looks
        added up to that much to every boot.
*/
static fn wait_for_settling(bipolar service)
{
        positive started = clock_monotonic_nanoseconds();
        bipolar pidfd = service > 0
                            ? system_call_2(syscall(pidfd_open), (positive)service, 0)
                            : -1;

        while (service > 0)
        {
                positive status = 0;
                positive elapsed = clock_monotonic_nanoseconds() - started;

                if (elapsed >= SETTLE_WAIT_NS)
                        break;

                //      lib.c's retry: an interruption here is not an
                //      answer about the service, and asking again is the
                //      whole of what this loop used to do about one.
                if (system_wait4_retry(service, address_of status,
                                       WAIT_NO_HANG, null) != 0)
                        break;

                if (pidfd < 0)
                {
                        host_pause(20000000);
                        continue;
                }

                positive left = SETTLE_WAIT_NS - elapsed;
                timespec span = {left / 1000000000, left % 1000000000};
                system_poll_descriptor waited = {(b32)pidfd, SYSTEM_POLL_READ, 0};

                system_poll_wait(address_of waited, 1, address_of span, null);
        }

        if (pidfd >= 0)
                system_close(pidfd);
}

static bipolar start_shell_until_ready(positive address_to started)
{
        bipolar shell;

        while ((shell = start_service((string_address)init_program,
                                      init_argv, 1)) < 0)
        {
                string_format(log, init_label "could not start %s: %b\n",
                              init_program, shell);
                log_flush();
                host_pause(RESTART_BACKOFF_MAX_NS);
                address_to started = clock_monotonic_nanoseconds();
        }

        return shell;
}

/*
        A pty needs somewhere for its other end to appear.

        Not the kernel's job here even though the kernel does the other
        mounts: devpts registers itself with module_init, which for built-in
        code runs at the same initcall level the compositor starts at, and
        kernel/ links before fs/. By the time there is an init there is a
        devpts, and this is where a system mounts it anyway.
*/
static fn mount_devpts()
{
        bipolar made = system_make_directory_at(AT_FDCWD, "/dev/pts", 0755);

        if (made < 0 && made != -ERROR_EXISTS)
        {
                string_format(log, init_label "/dev/pts could not be created: %b\n", made);
                log_flush();
        }

        bipolar mounted = system_mount("devpts", "/dev/pts", "devpts",
                                       MS_NOSUID | MS_NOEXEC, 0);

        // Nothing needs a pty this early, so this is not worth refusing to
        // boot over. It is worth saying: without it the terminal fails much
        // later, and for a reason that looks nothing like this one.
        if (mounted < 0)
        {
                string_format(log, init_label "devpts mount failed: %b, terminals will not work\n",
                              mounted);
                log_flush();
        }
}

/*
        POSIX shared memory lives in /dev/shm, a tmpfs anybody may make files
        in (1777, as every distribution mounts it): Chrome's renderers, Qt
        and Wayland clients' buffers and sem_open all go through it. Without
        the mount it was a directory of devtmpfs, which is root's alone and
        not the filesystem a program that checks what /dev/shm is expects, and
        every bowl launch made it, which is the init's to do once.
*/
static fn mount_shm()
{
        bipolar made = system_make_directory_at(AT_FDCWD, "/dev/shm", 0755);

        if (made < 0 && made != -ERROR_EXISTS)
        {
                string_format(log, init_label "/dev/shm could not be created: %b\n", made);
                log_flush();
                return;
        }

        //      The locked tier also refuses to run what is written there: a
        //      program that maps shared memory executable (a JIT through a
        //      memfd or a shm file) is not what a machine that does one job
        //      runs.
#if MOONWATER_STRICT_HOST >= STRICT_LOCKED
        bipolar mounted = system_mount("tmpfs", "/dev/shm", "tmpfs",
                                       MS_NOSUID | MS_NODEV | MS_NOEXEC,
                                       "mode=1777");
#else
        bipolar mounted = system_mount("tmpfs", "/dev/shm", "tmpfs",
                                       MS_NOSUID | MS_NODEV, "mode=1777");
#endif

        if (mounted < 0)
        {
                string_format(log, init_label "/dev/shm mount failed: %b\n", mounted);
                log_flush();
        }
}

/*
        /dev/uinput in the input group, on a build with CONFIG_MOONWATER_INPUT_GROUP
        (SHELL_NO_INPUT_GROUP is the other). The kernel makes it at boot with devtmpfs's
        default, 0600 root: a misc device names no owner, and the input core's device
        type (kernel/patch/apply) does not reach it. So init sets it, 0660 in the group
        MOONWATER_INPUT_GID: the group the input device nodes are owned by, the same
        number the kernel is built with. Without the node (a kernel with no uinput, as
        in the hardened and locked profiles) there is nothing to set.
*/
#ifndef SHELL_NO_INPUT_GROUP
static COLD fn system_input_group(void)
{
        system_path_identity facts;

        if (system_path_identity_at(AT_FDCWD, "/dev/uinput",
                                    AT_SYMLINK_NOFOLLOW, SYSTEM_PATH_STATX_TYPE,
                                    address_of facts) < 0 ||
            (facts.mode & 0170000) != 0020000)
                return;

        system_change_owner_at(AT_FDCWD, "/dev/uinput", 0, MOONWATER_INPUT_GID,
                               AT_SYMLINK_NOFOLLOW);
        system_change_mode_at(AT_FDCWD, "/dev/uinput", 0660);
}
#endif

static COLD fn system_ensure_directory(string_address path, positive mode)
{
        bipolar opened;

        (void)system_make_directory_at(AT_FDCWD, path, mode);
        opened = system_open_at(AT_FDCWD, path,
                                FILE_READ | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (opened < 0)
                return;
        (void)system_call_2(syscall(fchmod), (positive)opened, mode);
        system_close((positive)opened);
}

/*
        /dev/dri/renderD* in the render group (105, matching src/bowl.c's
        BOWL_GROUP_RENDER), 0660 root:105, and /tmp/.X11-unix owned by root
        at 01777. devtmpfs leaves DRM render nodes 0600 root:root before any
        bowl or udev runs, and an unprivileged bowl session dropping to uid
        1000 would otherwise either lack permission for Vulkan/EGL or make
        /tmp/.X11-unix owned by user instead of root.
*/
#ifndef SHELL_NO_CANVAS
static COLD fn system_render_group(void)
{
        bowl_grant_devices(MOONWATER_STRICT_HOST < STRICT_LOCKED);
}

static COLD fn system_x11_directory(void)
{
        system_ensure_directory("/tmp", 01777);
        system_ensure_directory("/tmp/.X11-unix", 01777);
}
#endif

/*
        The names a program opens by habit for the descriptors it holds:
        /dev/fd and the three that stand for 0, 1 and 2, which devtmpfs does
        not make and a machine with a udev has made for it. Bash's process
        substitution opens /dev/fd/N, and so does the kernel when it runs a
        script it was given as a descriptor (execveat of an O_PATH handle, as
        every program a bowl launches by its guest path is run), which is
        how Debian's chromium and Google Chrome, both shell scripts, ended at
        "sh: /dev/fd/4: cannot open" on a machine that had not run a package
        manager since it started: bowl made these in the isolated view, whose
        /dev is this one, and only there.
*/
static fn link_dev_fd()
{
        static const struct { string_address target; string_address name; } links[] = {
            {"/proc/self/fd", "/dev/fd"},
            {"/proc/self/fd/0", "/dev/stdin"},
            {"/proc/self/fd/1", "/dev/stdout"},
            {"/proc/self/fd/2", "/dev/stderr"},
        };

        for (positive at = 0; at < array_count(links); at++)
        {
                bipolar made = system_symbolic_link_at(links[at].target, AT_FDCWD,
                                                       links[at].name);

                if (made < 0 && made != -ERROR_EXISTS)
                {
                        string_format(log, init_label "%s could not be made: %b\n",
                                      links[at].name, made);
                        log_flush();
                }
        }
}

/*
        What the image asks of the kernel before it starts anything.

        The kernel ships its sysctls at the settings that suit a general
        machine, and nothing in this image wrote /proc/sys but the network
        watcher, so the settings below were applied by whichever process
        happened to be that, a moment after the machine was already running
        everything else, and not at all where the watcher never started or
        gave up. They are init's, written once before the first service.

        FILES: fs.protected_symlinks and protected_hardlinks 1 (a link in a
        sticky world-writable directory is followed or made only by its
        owner or the directory's), protected_fifos and protected_regular 1
        (2 at the tight tier: group-writable sticky directories too).
        Root is not exempt from these four: they judge the file's owner
        against the opener's, not capabilities, so root's `>file` onto a
        file another user made in a sticky /tmp fails with EACCES, and so
        does root following that user's symlink there. That is the attack
        they close, and no tool of this image writes that way. The locked tier
        also writes fs.suid_dumpable 0, the kernel's default, written so that
        nothing earlier in a boot can have raised it.

        HOST: kptr_restrict 1 (pointers read as zero to a process without
        CAP_SYSLOG; 2 hides them from root as well), dmesg_restrict 1, and
        randomize_va_space 2. io_uring stays enabled on the default desktop
        tier for games, browsers and bowls; at the tight tier io_uring_disabled
        is set to 2 (refused to everybody), mmap's randomisation is the widest
        the kernel allows (28 bits is its default on x86-64, 32 its limit), and
        ptrace attach needs CAP_SYS_PTRACE (Yama 2); at the locked tier
        it is refused to everybody (Yama 3) and no module can be loaded
        (modules_disabled), both until the next boot. Floodlight's confined
        launches read Yama's scope and want 1 or more, so every setting
        here keeps them working.

        A leaf the kernel was built without is not there and the write fails
        quietly: there is no unprivileged_bpf_disabled because the image has
        no bpf(2), and user namespaces stay as the kernel has them, because
        bowls need them. The reference tier (STRICT_REFERENCE) writes
        nothing of these: the kernel's own values are what it is for. The
        desktop's max_map_count is written below, on every tier that is not
        locked, reference and hardened included.
*/
#if MOONWATER_STRICT_FILES >= STRICT_SAFE || MOONWATER_STRICT_HOST >= STRICT_SAFE || MOONWATER_STRICT_NET >= STRICT_SAFE || !defined(SHELL_NO_CANVAS)
typedef struct
{
        string_address path;
        string_address value;
} system_sysctl_entry;

static COLD fn system_sysctl(string_address path, string_address value)
{
        bipolar handle = system_open_at(AT_FDCWD, path, 1 | O_CLOEXEC);

        if (handle < 0)
                return;

        system_write_all((positive)handle, (p8 address_to)value,
                         string_length(value));
        system_close((positive)handle);
}

static COLD fn system_sysctl_apply(const system_sysctl_entry address_to entries,
                                   positive count)
{
        for (positive at = 0; at < count; at++)
                system_sysctl(entries[at].path, entries[at].value);
}
#endif

#if MOONWATER_STRICT_FILES >= STRICT_SAFE || MOONWATER_STRICT_HOST >= STRICT_SAFE

//      The widest address space randomisation the kernel allows: bits are
//      tried from the most any architecture has (33 on arm64 with a 48-bit
//      address space, 32 on x86-64) down to the kernel's own default, and the
//      kernel refuses a number above its limit with EINVAL, so the first that
//      is taken is the limit. Nothing is left running on fewer bits than the
//      machine can do, and no architecture's maximum is written down here.
static COLD fn system_sysctl_widest(string_address path, positive most,
                                    positive least)
{
        bipolar handle = system_open_at(AT_FDCWD, path, 1 | O_CLOEXEC);

        if (handle < 0)
                return;

        for (positive bits = most; bits >= least; bits--)
        {
                p8 text[8];
                positive length = positive_into(text, bits);

                text[length++] = '\n';

                system_write_result done = system_write_all_checked(
                    (positive)handle, text, length);

                if (!done.error && done.bytes == length)
                        break;
        }

        system_close((positive)handle);
}

static COLD fn system_kernel_defaults(void)
{
        static const system_sysctl_entry defaults[] = {
#if MOONWATER_STRICT_FILES >= STRICT_SAFE
            {"/proc/sys/fs/protected_symlinks", "1\n"},
            {"/proc/sys/fs/protected_hardlinks", "1\n"},
            {"/proc/sys/fs/protected_fifos",
             MOONWATER_STRICT_FILES >= STRICT_TIGHT ? "2\n" : "1\n"},
            {"/proc/sys/fs/protected_regular",
             MOONWATER_STRICT_FILES >= STRICT_TIGHT ? "2\n" : "1\n"},
#if MOONWATER_STRICT_FILES >= STRICT_LOCKED
            {"/proc/sys/fs/suid_dumpable", "0\n"},
#endif
#endif
#if MOONWATER_STRICT_HOST >= STRICT_SAFE
            {"/proc/sys/kernel/randomize_va_space", "2\n"},
            {"/proc/sys/kernel/kptr_restrict",
             MOONWATER_STRICT_HOST >= STRICT_TIGHT ? "2\n" : "1\n"},
            {"/proc/sys/kernel/dmesg_restrict", "1\n"},
#if MOONWATER_STRICT_HOST >= STRICT_TIGHT
            {"/proc/sys/kernel/io_uring_disabled", "2\n"},
            {"/proc/sys/kernel/yama/ptrace_scope",
             MOONWATER_STRICT_HOST >= STRICT_LOCKED ? "3\n" : "2\n"},
#endif
#if MOONWATER_STRICT_HOST >= STRICT_LOCKED
            {"/proc/sys/kernel/modules_disabled", "1\n"},
#endif
#endif
            /*  Who may open an ICMP echo socket, which is all ping needs: the
                kernel's range is empty, so a program of a bowl (whose root is a
                user namespace with no CAP_NET_RAW in the machine's) could not
                ping at all. The socket is an echo to a peer, and carries no
                packet the program wrote. */
            {"/proc/sys/net/ipv4/ping_group_range", "0 2147483647\n"},
        };

        system_sysctl_apply(defaults, array_count(defaults));
#if MOONWATER_STRICT_HOST >= STRICT_TIGHT
        system_sysctl_widest("/proc/sys/vm/mmap_rnd_bits", 33, 28);
        system_sysctl_widest("/proc/sys/vm/mmap_rnd_compat_bits", 16, 8);
#endif
}
#endif

/*
        What a desktop image asks of the kernel beyond the above. The
        kernel's vm.max_map_count is 65530, a small machine's count of memory
        mappings a process may hold, and a game's allocator and Proton's
        compatibility layer map more than that; Steam documents 1048576. The
        limit caps a count and reserves nothing, so a process that maps no
        more than before costs nothing. It is written on the desktop image at
        every level below the locked tier, which runs no games and keeps
        the kernel's number. The server and console images have no Canvas
        and keep it too.

        The game controller nodes are not made here: devtmpfs makes
        /dev/uinput and the joystick nodes at its own 0600 default, as it
        makes udmabuf's at boot. The tier lane reads the uinput mode back, so
        a change to it is a red row and not a silent one.
*/
#define SYSTEM_NOFILE_TARGET BOWL_NOFILE_TARGET
#define SYSTEM_MEMLOCK_TARGET BOWL_MEMLOCK_TARGET

static COLD fn system_zram_setup(void)
{
        p8 info[256];
        p8 size_text[32];
        p8 address_to swap_page;
        positive page = system_page_size();
        bipolar fd;
        bipolar got;
        p64 mem_kb = 0, bytes, pages;
        positive at = 0, used;

        got = file_slurp_once_at(AT_FDCWD, "/sys/block/zram0/disksize", size_text, sizeof(size_text));
        if (got <= 0 || size_text[0] != '0')
                return; // already configured

        got = file_slurp_once_at(AT_FDCWD, "/proc/meminfo", info, sizeof(info));
        if (got <= 0)
                return;
        while (at < (positive)got && !byte_is_digit(info[at]))
                at++;
        mem_kb = string_digits_max(info + at, 18, address_of used);
        if (!used || mem_kb < 262144)
                return; // skip tiny <256 MiB VMs
        //      Half of memory, on any size of machine: zram holds only what is
        //      swapped, compressed, so the size is a ceiling, not a cost.
        bytes = (mem_kb * 1024ull) / 2ull;
        bytes -= bytes % page;
        pages = bytes / page;
        if (pages < 16)
                return;

        system_sysctl("/sys/block/zram0/comp_algorithm", "zstd\n");
        used = positive_into_string(size_text, (positive)bytes);
        size_text[used++] = '\n';
        size_text[used] = end;
        system_sysctl("/sys/block/zram0/disksize", (string_address)size_text);

        //      The swap header is a page of the kernel's own size, with its
        //      magic in the page's last ten bytes: a 4 KiB header on a 16 KiB
        //      page kernel (arm64) is refused and the box had no swap.
        swap_page = (p8 address_to)memory_checked(page);
        if (!swap_page)
                return;
        memory_zero(swap_page, page);
        {
                p32 version = 1;
                p32 last_page = (p32)(pages - 1);

                memory_copy(swap_page + 1024, address_of version, 4);
                memory_copy(swap_page + 1028, address_of last_page, 4);
                memory_copy(swap_page + page - 10, "SWAPSPACE2", 10);
        }
        fd = system_open_at(AT_FDCWD, "/dev/zram0", 1 /* O_WRONLY */ | O_CLOEXEC | O_NOFOLLOW);
        got = fd < 0 ? -1 : (bipolar)system_write_all((positive)fd, swap_page, page);
        if (fd >= 0)
                system_close((positive)fd);
        memory_free(swap_page, page);
        if (got != (bipolar)page)
                return;
        if (system_call_2(syscall(swapon), (positive) "/dev/zram0", 0x8000 | 100) == 0)
        {
                static const system_sysctl_entry zram_tuning[] = {
                    {"/sys/module/zswap/parameters/enabled", "N\n"},
                    {"/proc/sys/vm/swappiness", "100\n"},
                };

                system_sysctl_apply(zram_tuning, array_count(zram_tuning));
        }
}

static COLD fn system_resource_limits(void)
{
        bowl_raise_rlimit(BOWL_RLIMIT_NOFILE, BOWL_NOFILE_TARGET);
#if MOONWATER_STRICT_HOST < STRICT_LOCKED
        bowl_raise_rlimit(BOWL_RLIMIT_MEMLOCK, BOWL_MEMLOCK_TARGET);
        bowl_raise_rlimit(BOWL_RLIMIT_NICE, BOWL_NICE_TARGET);
        bowl_raise_rlimit(BOWL_RLIMIT_RTPRIO, BOWL_RTPRIO_TARGET);
#endif
}

/*
        The lifelines: what a machine with no keyboard, no serial port and a
        bootloader nobody here controls (a phone) needs from init so that a
        start that goes wrong can still be seen and reached. Each is a no-op
        on a machine that has none of what it looks for (a PC: no pstore
        records, no device tree, no USB device controller), and none of them
        can stop init or the start: every failure is the next step going on.

        pstore: what the last start left in RAM (the kernel's log, and the
        oops or panic it died of, on a phone through the ramoops region its
        device tree reserves) is copied to /run/moonwater/pstore as the boot
        begins, and shown on the console when the last start crashed or did
        not finish (the loader's count, moonwater.tries=, says so), with the
        reason in its last lines. moonwater boot keeps it on the install
        once the start is good (src/sh/host/disk.c).

        The rest runs in a process of its own, beside the services, for as
        long as it takes the phone's disks and USB controller to appear:

        Firmware: a Qualcomm phone's modem, DSPs, video and GPU zap shader
        run code the phone's maker signed, which lives on the phone's own
        partitions (modem or apnhlos, bluetooth, dsp, persist, vendor) and is
        never in this image. Those partitions are mounted read-only (an ext4
        one without its journal replayed: persist holds the phone's
        calibration, and nothing is ever written to any of them). A phone
        with dynamic partitions keeps vendor inside its super partition, as
        extents super's own metadata lists, so vendor is a read-only
        device-mapper device over those extents. Every file the device tree
        names in a firmware-name (the GPU's zap shader and IPA's firmware are
        in vendor's firmware/, the rest in the others' image/) is linked at
        that name under /run/moonwater/firmware, which is then the kernel's
        first place to look (firmware_class.path). A blob split into a .mdt
        and its .bNN segments is linked as the name asked for with its
        segments beside it, which the kernel's own loader (qcom_mdt_load)
        reads as one, so nothing is copied. The bluetooth partition's files
        go under qca/. A remote processor that had already given up for want
        of its firmware is started again; the modem's only with Wi-Fi on, and
        only after its remote file system and file server are up.

        USB: the port is two serial ports and a network link to whatever
        computer it is plugged into, a configfs gadget made as soon as the
        machine has a USB device controller, however late in the start its
        driver comes up: the wait is for the kernel's uevents, not a clock.
        A controller some other gadget already holds is left to it. A shell
        runs on the first serial port (ttyGS0, which is also the kernel's
        console) for as long as the machine runs, as one runs on the screen,
        with what pstore held said first. The second (ttyGS1) gives the
        machine's logs to the computer that asks for them (Logs, below). The
        tight and locked tiers get neither the shell nor the logs' port: a
        cable is not a keyboard, and anything a phone is charged from can be
        a computer.
*/
#define LIFELINE_PSTORE HOST_PSTORE
#define LIFELINE_KEPT HOST_PSTORE_KEPT
#define LIFELINE_SUMMARY LIFELINE_KEPT "/summary"
#define LIFELINE_FIRMWARE HOST_STATE "/firmware"
#define LIFELINE_PARTS HOST_FIRMWARE_PARTS
#define LIFELINE_SERIAL "/dev/ttyGS0"
#define LIFELINE_LOG_SERIAL "/dev/ttyGS1"
#define LIFELINE_GADGET NET_GADGET // src/sh/net.c, which takes the computer's end of its network by it
#define LIFELINE_TREE "/sys/firmware/devicetree/base"
#define LIFELINE_QCA_DRIVER "/sys/bus/serial/drivers/hci_uart_qca" // hci_qca.c's serdev driver
#define LIFELINE_POLL_NS ((p64)100000000)
//      NETLINK_KOBJECT_UEVENT, and the kernel's group on it.
#define LIFELINE_UEVENT 15
//      Lines of the last start's log shown when the console's size is not known.
#define LIFELINE_LINES 24

/* value into a kernel file (sysfs, configfs), its failure the next step going on. */
static fn lifeline_write(string_address path, string_address value)
{
        bipolar handle = system_open_at(AT_FDCWD, path, 1 | O_CLOEXEC);

        if (handle < 0)
                return;
        system_write_all((positive)handle, (p8 address_to)value, string_length(value));
        system_close((positive)handle);
}

typedef struct
{
        p8 shown[HOST_PATH_ROOM];
        positive shown_number;
        bool crashed;
        positive files;
} lifeline_pstore_look;

static bool lifeline_pstore_visit(string_address directory, string_address name, address_any opaque)
{
        lifeline_pstore_look address_to look = (lifeline_pstore_look address_to)opaque;
        p8 from[HOST_PATH_ROOM];
        p8 to[HOST_PATH_ROOM];
        bool dump = !string_compare_max(name, "dmesg-", 6);
        string_address dash = (string_address)memory_last_of((p8 address_to)name, '-', string_length(name));
        positive used = 0;
        positive number = dash ? string_digits_max(dash + 1, 9, address_of used) : 0;

        if (!host_join(from, sizeof(from), directory, "/", name) ||
            !host_join(to, sizeof(to), LIFELINE_KEPT "/", name) ||
            host_copy_file(from, to))
                return true;
        look->files++;
        //      The newest dump the crash left, else the console's log.
        if ((dump && (!look->crashed || number >= look->shown_number)) ||
            (!dump && !look->crashed && !string_compare_max(name, "console-", 8)))
        {
                string_copy_bounded(look->shown, to, sizeof(look->shown));
                look->shown_number = number;
        }
        look->crashed |= dump;
        return true;
}

/*
        The last lines of the shown file, as many as the console has rows for
        but four, into the summary, and on the console.
*/
static fn lifeline_pstore_say(lifeline_pstore_look address_to look, bipolar tries)
{
        file_facts facts;
        winsize size = {0, 0, 0, 0};
        positive lines = LIFELINE_LINES;
        positive length, start, seen = 0;
        p8 address_to bytes;
        bipolar handle, got;
        p8 head[256];

        if (system_control(1, TIOCGWINSZ, address_of size) >= 0 && size.rows > 8)
                lines = size.rows - 4;
        handle = system_open_at(AT_FDCWD, look->shown, FILE_READ | O_CLOEXEC | O_NOFOLLOW);
        if (handle < 0)
                return;
        if (file_look_code(handle, (string_address) "", AT_EMPTY_PATH, address_of facts) < 0 ||
            !facts.size || !(bytes = memory_checked((positive)facts.size)))
        {
                system_close(handle);
                return;
        }
        got = system_read_once(handle, bytes, (positive)facts.size);
        system_close(handle);
        length = got > 0 ? (positive)got : 0;
        while (length && (bytes[length - 1] == '\n' || !bytes[length - 1]))
                length--;
        for (start = length; start && seen < lines; start--)
                if (bytes[start - 1] == '\n')
                        seen++;
        while (start < length && bytes[start] == '\n')
                start++;

        string_copy_bounded(head, "\n" init_label, sizeof(head));
        string_append_bounded(head, look->crashed ? "the last start crashed" : "the last start did not finish",
                              sizeof(head));
        if (tries > 1)
        {
                p8 count[24];

                positive_into_string(count, (positive)tries);
                string_append_bounded(head, " (", sizeof(head));
                string_append_bounded(head, count, sizeof(head));
                string_append_bounded(head, " in a row)", sizeof(head));
        }
        string_append_bounded(head, "; the end of its log, kept in " LIFELINE_KEPT ":\n\n", sizeof(head));

        handle = system_open_at_mode(AT_FDCWD, LIFELINE_SUMMARY,
                                     FILE_WRITE | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (handle >= 0)
        {
                system_write_all((positive)handle, head, string_length(head));
                system_write_all((positive)handle, bytes + start, length - start);
                system_write_all((positive)handle, "\n\n", 2);
                system_close(handle);
        }
        log_flush();
        system_write_all(1, head, string_length(head));
        system_write_all(1, bytes + start, length - start);
        system_write_all(1, "\n\n", 2);
        memory_free(bytes, (positive)facts.size);
}

static COLD fn lifeline_pstore(void)
{
        lifeline_pstore_look look;
        bipolar tries = host_command_line_number("moonwater.tries=");
        bipolar safe = host_command_line_number("moonwater.safe=");
        bipolar mounted;

        memory_zero(address_of look, sizeof(look));

        if (system_access_at(AT_FDCWD, LIFELINE_PSTORE, 0) < 0)
                return;
        mounted = system_mount("pstore", LIFELINE_PSTORE, "pstore", MS_NOSUID | MS_NODEV | MS_NOEXEC, 0);
        if (mounted < 0 && mounted != -EBUSY)
                return;

        host_state_ready();
        host_state_directory(LIFELINE_KEPT, 0700);
        host_each_entry(LIFELINE_PSTORE, lifeline_pstore_visit, address_of look);
        if (!look.files)
                system_remove_at(AT_FDCWD, LIFELINE_KEPT, AT_REMOVEDIR);
        else if (look.shown[0] && (look.crashed || tries > 0 || safe > 0))
                lifeline_pstore_say(address_of look, tries > 0 ? tries : safe);
}

/*      How this start was picked, said once on the console: a safe start
        or the previous build is not what the person installed, and the
        reason is theirs to know. */
static COLD fn lifeline_start_said(void)
{
        bipolar safe = host_command_line_number("moonwater.safe=");
        bipolar previous = host_command_line_number("moonwater.previous=");

        if (safe > 0)
                string_format(log, init_label "%p starts in a row did not finish, so this one is safe: "
                                              "no display driver, the firmware's screen, and the words "
                                              "in \\EFI\\moonwater\\safe. A start that finishes keeps "
                                              "it this way; an update tries the build as it is again\n",
                              (positive)safe);
        else if (previous > 0)
                string_format(log, init_label "%p starts in a row did not finish, so this is the "
                                              "build before the last update (previous.efi)\n",
                              (positive)previous);
        log_flush();
}

// Firmware -----------------------------------------------------------

//      Each part's label, whether it has a slot's suffix, and the directory
//      in it the firmware files are in.
static const struct
{
        string_address label;
        bool slotted;
        string_address directory;
} lifeline_parts[] = {
    {"apnhlos", false, "image"}, {"modem", true, "image"},   {"bluetooth", true, "image"},
    {"dsp", true, "image"},      {"persist", false, "image"}, {"vendor", true, "firmware"},
};

typedef struct
{
        p8 slot[4];                                 // "_a", "_b" or ""
        bool seen[array_count(lifeline_parts)];     // the disk has a partition of that name
        bool settled[array_count(lifeline_parts)];  // its filesystem type is known
        bool mounted[array_count(lifeline_parts)];
        bool super_read;                            // the super partition's vendor was looked for
        positive linked;
} lifeline_firmware;

/* Whether a partition's label is the part's on this slot: the label with the
   slot's suffix, or the bare label where the partition has no suffix. */
static bool lifeline_part_named(string_address partlabel, positive at, string_address slot)
{
        p8 wanted[STORAGE_PARTLABEL_ROOM];

        if (lifeline_parts[at].slotted && slot[0] &&
            host_join(wanted, sizeof(wanted), lifeline_parts[at].label, slot) &&
            string_compare_folded(partlabel, wanted) == 0)
                return true;
        return string_compare_folded(partlabel, lifeline_parts[at].label) == 0;
}

/* The part at `at` mounted from the device identity names, when its
   filesystem is one the loader reads. */
static fn lifeline_part_mount(lifeline_firmware address_to firmware, positive at,
                              storage_identity address_to identity)
{
        p8 target[HOST_PATH_ROOM];
        p8 number[24];
        bool journal = string_equals(identity->type, "ext4");
        bool plain = journal || string_equals(identity->type, "vfat") || string_equals(identity->type, "erofs");
        bipolar mounted;

        if (firmware->mounted[at] || !plain ||
            !host_join(target, sizeof(target), LIFELINE_PARTS "/", lifeline_parts[at].label))
                return;
        //      The lifeline starts before any service has made the state
        //      directory, and a mkdir makes no parents.
        host_state_ready();
        host_state_directory(LIFELINE_PARTS, 0700);
        (void)host_make_directory(target, 0700, true);
        //      Read-only, and an ext4 one's journal left as it is: a replay
        //      would write the partition.
        mounted = system_mount(identity->path, target, (string_address)identity->type,
                               MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, journal ? "noload" : 0);
        firmware->mounted[at] = mounted >= 0;
        if (mounted >= 0)
                return;
        number[positive_into_string(number, (positive)-mounted)] = end;
        host_kmsg((string_address[]){"firmware part ", lifeline_parts[at].label, " (", identity->path,
                                     ") did not mount: error ", (string_address)number, null});
}

/*
        Super: Android's dynamic partitions (liblp's metadata_format.h). The
        first 4 KiB are reserved; a geometry follows (and its copy), then
        each slot's metadata, metadata_max_size apart, then the same again as
        the backup. A slot's metadata is a header and four tables after it:
        partitions (a name and a run of extents), extents (a length in
        sectors, linear at a sector of a block device, or zeros), groups and
        the block devices extents are on. All little-endian, packed.
*/
#define LIFELINE_LP_RESERVED 4096
#define LIFELINE_LP_GEOMETRY_ROOM 4096
#define LIFELINE_LP_GEOMETRY_MAGIC 0x616c4467u
#define LIFELINE_LP_HEADER_MAGIC 0x414c5030u
#define LIFELINE_LP_MAJOR 10
#define LIFELINE_LP_HEADER_LEAST 128
#define LIFELINE_LP_NAME_ROOM 36
#define LIFELINE_LP_PARTITION_ROOM 52
#define LIFELINE_LP_EXTENT_ROOM 24
#define LIFELINE_LP_DEVICE_ROOM 64
#define LIFELINE_LP_PARTITIONS 0
#define LIFELINE_LP_EXTENTS 1
#define LIFELINE_LP_DEVICES 3
#define LIFELINE_LP_LINEAR 0
#define LIFELINE_LP_ZERO 1

//      Device mapper's control interface (linux/dm-ioctl.h): _IOWR(0xfd, N,
//      struct dm_ioctl), a table's targets after the header, 8-byte aligned.
#define LIFELINE_DM_CONTROL "/dev/mapper/control"
#define LIFELINE_DM_NAME "moonwater-vendor"
#define LIFELINE_DM_CREATE 0xc138fd03u
#define LIFELINE_DM_REMOVE 0xc138fd04u
#define LIFELINE_DM_SUSPEND 0xc138fd06u
#define LIFELINE_DM_TABLE_LOAD 0xc138fd09u
#define LIFELINE_DM_READONLY 1u

typedef struct
{
        p32 version[3];
        p32 data_size;
        p32 data_start;
        p32 target_count;
        b32 open_count;
        p32 flags;
        p32 event_nr;
        p32 padding;
        p64 dev;
        p8 name[128];
        p8 uuid[129];
        p8 data[7];
} lifeline_dm;

typedef struct
{
        p64 sector_start;
        p64 length;
        b32 status;
        p32 next;
        p8 target_type[16];
} lifeline_dm_target;

_Static_assert(sizeof(lifeline_dm) == 312, "struct dm_ioctl is 312 bytes");
_Static_assert(sizeof(lifeline_dm_target) == 40, "struct dm_target_spec is 40 bytes");

/* A 64-bit count in decimal at into, its length returned; positive is 32
   bits on a 32-bit machine and a sector is not. */
static positive lifeline_decimal(p8 address_to into, p64 value)
{
        p8 digits[24];
        positive count = 0;

        do
                digits[count++] = (p8)('0' + value % 10);
        while ((value /= 10));
        for (positive at = 0; at < count; at++)
                into[at] = digits[count - 1 - at];
        into[count] = end;
        return count;
}

/* A device-mapper request with header only: name, flags. */
static bipolar lifeline_dm_call(bipolar control, p32 request, p32 flags)
{
        lifeline_dm header;

        memory_zero(address_of header, sizeof(header));
        header.version[0] = 4;
        header.data_size = sizeof(header);
        header.data_start = sizeof(header);
        header.flags = flags;
        string_copy_bounded(header.name, LIFELINE_DM_NAME, sizeof(header.name));
        return system_control(control, request, address_of header) < 0 ? -1 : (bipolar)header.dev;
}

/* A slot's metadata at offset, read into bytes (size room) and checked:
   the header's magic and version, and the tables inside the slot. */
static bool lifeline_lp_metadata(bipolar handle, p64 offset, p8 address_to bytes, p32 room)
{
        p32 header_size, tables_size;

        if (storage_read(handle, bytes, room, offset) != room ||
            storage_le32(bytes) != LIFELINE_LP_HEADER_MAGIC || storage_le16(bytes + 4) != LIFELINE_LP_MAJOR)
                return false;
        header_size = storage_le32(bytes + 8);
        tables_size = storage_le32(bytes + 44);
        return header_size >= LIFELINE_LP_HEADER_LEAST && header_size <= room && tables_size <= room - header_size;
}

/* Table `index` of a checked header: its first entry, with its count and
   entry size, each entry at least least bytes and all inside the tables. */
static p8 address_to lifeline_lp_table(p8 address_to header, positive index, positive least,
                                         p32 address_to count, p32 address_to size)
{
        p8 address_to descriptor = header + 80 + index * 12;
        p32 tables_size = storage_le32(header + 44);
        p32 offset = storage_le32(descriptor);
        p32 entries = storage_le32(descriptor + 4);
        p32 entry = storage_le32(descriptor + 8);

        if (entry < least || offset > tables_size || entries > (tables_size - offset) / entry)
                return null;
        *count = entries;
        *size = entry;
        return header + storage_le32(header + 8) + offset;
}

/* Whether a table's name field (36 bytes, NUL-padded) is name. */
static bool lifeline_lp_named(p8 address_to field, string_address name)
{
        p8 text[LIFELINE_LP_NAME_ROOM + 1];

        memory_copy(text, field, LIFELINE_LP_NAME_ROOM);
        text[LIFELINE_LP_NAME_ROOM] = end;
        return string_equals(text, name);
}

/*
        Vendor out of the super partition identity names: its extents, all on
        super itself, as one read-only linear (and zero) device-mapper table,
        whose device is then mounted as a vendor partition is. The metadata's
        size, slot count and extent count are its own, bounded by super's
        size and the tables' sizes.
*/
static fn lifeline_super(lifeline_firmware address_to firmware, positive at,
                         storage_identity address_to identity)
{
        p8 geometry[LIFELINE_LP_GEOMETRY_ROOM];
        p8 wanted[LIFELINE_LP_NAME_ROOM + 1];
        p8 device[32];
        storage_identity mapped;
        p64 bytes = 0, slots_end;
        p32 room = 0, slots, index, count, size, extent_count, extent_size, device_count, device_size;
        p32 first = 0, runs = 0;
        p8 address_to metadata = null;
        p8 address_to table = null;
        p8 address_to partitions;
        p8 address_to extents;
        p8 address_to devices;
        positive table_room = 0, used, path_length = string_length(identity->path);
        bipolar handle, control = -1, dev;
        bool found = false;

        handle = system_open_at(AT_FDCWD, identity->path, FILE_READ | O_CLOEXEC);
        if (handle < 0)
                return;
        if (system_control(handle, HOST_BLKGETSIZE64, address_of bytes) < 0 ||
            ((storage_read(handle, geometry, sizeof(geometry), LIFELINE_LP_RESERVED) != sizeof(geometry) ||
              storage_le32(geometry) != LIFELINE_LP_GEOMETRY_MAGIC) &&
             (storage_read(handle, geometry, sizeof(geometry), LIFELINE_LP_RESERVED + LIFELINE_LP_GEOMETRY_ROOM) !=
                  sizeof(geometry) ||
              storage_le32(geometry) != LIFELINE_LP_GEOMETRY_MAGIC)))
                goto done;
        room = storage_le32(geometry + 40);
        slots = storage_le32(geometry + 44);
        slots_end = LIFELINE_LP_RESERVED + 2 * (p64)LIFELINE_LP_GEOMETRY_ROOM + 2 * (p64)slots * room;
        if (room < LIFELINE_LP_HEADER_LEAST || !slots || slots_end > bytes || !(metadata = memory_checked(room)))
                goto done;

        //      The running slot's copy (slot b is the second), its backup when
        //      that is damaged.
        index = firmware->slot[1] == 'b' && slots > 1 ? 1 : 0;
        if (!lifeline_lp_metadata(handle, LIFELINE_LP_RESERVED + 2 * (p64)LIFELINE_LP_GEOMETRY_ROOM + (p64)index * room,
                                  metadata, room) &&
            !lifeline_lp_metadata(handle,
                                  LIFELINE_LP_RESERVED + 2 * (p64)LIFELINE_LP_GEOMETRY_ROOM +
                                      ((p64)slots + index) * room,
                                  metadata, room))
                goto done;
        partitions = lifeline_lp_table(metadata, LIFELINE_LP_PARTITIONS, LIFELINE_LP_PARTITION_ROOM,
                                       address_of count, address_of size);
        extents = lifeline_lp_table(metadata, LIFELINE_LP_EXTENTS, LIFELINE_LP_EXTENT_ROOM,
                                    address_of extent_count, address_of extent_size);
        devices = lifeline_lp_table(metadata, LIFELINE_LP_DEVICES, LIFELINE_LP_DEVICE_ROOM,
                                    address_of device_count, address_of device_size);
        if (!partitions || !extents || !devices)
                goto done;

        //      vendor with the slot's suffix (vendor_a), else vendor.
        for (positive pass = 0; pass < 2 && !found; pass++)
        {
                string_address suffix = pass ? (string_address) "" : (string_address)firmware->slot;

                if (!host_join(wanted, sizeof(wanted), "vendor", suffix))
                        continue;
                for (p32 entry = 0; entry < count && !found; entry++)
                {
                        p8 address_to partition = partitions + (positive)entry * size;

                        if (!lifeline_lp_named(partition, (string_address)wanted))
                                continue;
                        first = storage_le32(partition + 40);
                        runs = storage_le32(partition + 44);
                        found = runs && first <= extent_count && runs <= extent_count - first;
                }
        }
        if (!found)
                goto done;

        //      Each target: its spec, then "PATH SECTOR" and its end, to 8 bytes.
        table_room = sizeof(lifeline_dm) +
                     (positive)runs * (sizeof(lifeline_dm_target) + ((path_length + 30) & ~(positive)7));
        if (!(table = memory_checked(table_room)))
                goto done;
        used = sizeof(lifeline_dm);
        {
                p64 start = 0;

                for (p32 run = 0; run < runs; run++)
                {
                        p8 address_to extent = extents + (positive)(first + run) * extent_size;
                        lifeline_dm_target address_to target = (lifeline_dm_target address_to)(table + used);
                        p8 address_to text = table + used + sizeof(lifeline_dm_target);
                        p32 type = storage_le32(extent + 8);
                        p32 source = storage_le32(extent + 20);
                        positive length = 0;

                        target->sector_start = start;
                        target->length = storage_le64(extent);
                        if (type == LIFELINE_LP_ZERO)
                                string_copy_bounded(target->target_type, "zero", sizeof(target->target_type));
                        else if (type == LIFELINE_LP_LINEAR && source < device_count &&
                                 lifeline_lp_named(devices + (positive)source * device_size + 24,
                                                   (string_address)identity->partlabel))
                        {
                                string_copy_bounded(target->target_type, "linear", sizeof(target->target_type));
                                memory_copy(text, identity->path, path_length);
                                text[path_length] = ' ';
                                length = path_length + 1 +
                                         lifeline_decimal(text + path_length + 1, storage_le64(extent + 12));
                        }
                        else
                                goto done;
                        text[length] = end;
                        target->next = (p32)(sizeof(lifeline_dm_target) + ((length + 8) & ~(positive)7));
                        used += target->next;
                        start += target->length;
                }
        }

        control = system_open_at(AT_FDCWD, LIFELINE_DM_CONTROL, FILE_READ_WRITE | O_CLOEXEC);
        if (control < 0 || lifeline_dm_call(control, LIFELINE_DM_CREATE, 0) < 0)
                goto done;
        {
                lifeline_dm address_to header = (lifeline_dm address_to)table;

                header->version[0] = 4;
                header->data_size = (p32)used;
                header->data_start = sizeof(lifeline_dm);
                header->target_count = runs;
                header->flags = LIFELINE_DM_READONLY;
                string_copy_bounded(header->name, LIFELINE_DM_NAME, sizeof(header->name));
        }
        //      Resumed, the device reads; its node is dm-MINOR (the dev
        //      number's encoding: minor's low byte, then bits 20 up).
        if (system_control(control, LIFELINE_DM_TABLE_LOAD, table) < 0 ||
            (dev = lifeline_dm_call(control, LIFELINE_DM_SUSPEND, 0)) < 0 ||
            !host_join(device, sizeof(device), "/dev/dm-", ""))
        {
                (void)lifeline_dm_call(control, LIFELINE_DM_REMOVE, 0);
                goto done;
        }
        lifeline_decimal(device + sizeof("/dev/dm-") - 1, ((p64)dev & 0xff) | (((p64)dev >> 12) & ~(p64)0xff));
        if (storage_probe_device((string_address)device, address_of mapped))
        {
                firmware->seen[at] = true;
                firmware->settled[at] = true;
                lifeline_part_mount(firmware, at, address_of mapped);
        }
        if (!firmware->mounted[at])
                (void)lifeline_dm_call(control, LIFELINE_DM_REMOVE, 0);

done:
        if (control >= 0)
                system_close(control);
        if (table)
                memory_free(table, table_room);
        if (metadata)
                memory_free(metadata, room);
        system_close(handle);
}

static bool lifeline_part_visit(storage_identity address_to identity, address_any opaque)
{
        lifeline_firmware address_to firmware = (lifeline_firmware address_to)opaque;

        for (positive at = 0; at < array_count(lifeline_parts); at++)
        {
                //      Vendor in super, looked for once: super is there whole
                //      as soon as the disk shows it.
                if (string_equals(lifeline_parts[at].label, "vendor") && !firmware->super_read &&
                    string_compare_folded(identity->partlabel, "super") == 0)
                {
                        firmware->super_read = true;
                        if (!firmware->mounted[at])
                                lifeline_super(firmware, at, identity);
                }
                if (!lifeline_part_named(identity->partlabel, at, (string_address)firmware->slot))
                        continue;
                firmware->seen[at] = true;
                if (identity->type[0])
                        firmware->settled[at] = true;
                lifeline_part_mount(firmware, at, identity);
        }
        return true;
}

static positive lifeline_mounts(lifeline_firmware address_to firmware)
{
        positive count = 0;

        for (positive at = 0; at < array_count(lifeline_parts); at++)
                count += firmware->mounted[at] ? 1 : 0;
        return count;
}

/* A link at LIFELINE_FIRMWARE/name to target, its directories made. */
static bool lifeline_link(string_address name, string_address target)
{
        p8 path[HOST_PATH_ROOM];

        if (!host_join(path, sizeof(path), LIFELINE_FIRMWARE "/", name))
                return false;
        for (p8 address_to slash = path + sizeof(LIFELINE_FIRMWARE); (slash = (p8 address_to)string_find(slash, "/"));
             slash++)
        {
                *slash = end;
                (void)host_make_directory(path, 0755, false);
                *slash = '/';
        }
        return system_symbolic_link_at(target, AT_FDCWD, path) >= 0;
}

/* One segment of an .mdt (STEM.bNN, any number of digits) linked beside
   the name the kernel asked for, with bNN for its last three letters. */
typedef struct
{
        string_address name;
        string_address stem;
} lifeline_segments;

static bool lifeline_segment_visit(string_address directory, string_address name, address_any opaque)
{
        lifeline_segments address_to segments = (lifeline_segments address_to)opaque;
        positive stem = string_length(segments->stem);
        positive cut = string_length(segments->name);
        string_address suffix = name + stem + 1;
        p8 found[HOST_PATH_ROOM];
        p8 linked[HOST_PATH_ROOM];

        if (string_compare_max(name, segments->stem, stem) != 0 || name[stem] != '.' || suffix[0] != 'b' ||
            !suffix[1] || cut < 3)
                return true;
        for (string_address digit = suffix + 1; *digit; digit++)
                if (*digit < '0' || *digit > '9')
                        return true;
        if (!host_join(found, sizeof(found), directory, "/", name) ||
            string_copy_bounded(linked, segments->name, sizeof(linked)) >= sizeof(linked))
                return true;
        linked[cut - 3] = end;
        if (host_join(linked, sizeof(linked), linked, suffix))
                (void)lifeline_link(linked, found);
        return true;
}

/*
        The name the device tree asks for (qcom/sm7150/xiaomi/toco/modem.mbn),
        found by its stem (modem) as .mbn or as .mdt on a mounted partition:
        an .mdt is linked with its segments (modem.b00 ...) beside the name.
*/
static fn lifeline_firmware_name(lifeline_firmware address_to firmware, string_address name)
{
        p8 stem[HOST_PATH_ROOM];
        p8 found[HOST_PATH_ROOM];
        string_address base = (string_address)memory_last_of((p8 address_to)name, '/', string_length(name));
        p8 address_to dot;

        base = base ? base + 1 : name;
        if (name[0] == '/' || string_find(name, "..") || !base[0] ||
            string_copy_bounded(stem, base, sizeof(stem)) >= sizeof(stem))
                return;
        dot = memory_last_of(stem, '.', string_length(stem));
        if (dot)
                *dot = end;

        for (positive at = 0; at < array_count(lifeline_parts); at++)
        {
                static const string_address kinds[] = {".mbn", ".mdt"};

                if (!firmware->mounted[at])
                        continue;
                for (positive kind = 0; kind < array_count(kinds); kind++)
                {
                        if (!host_join(found, sizeof(found), LIFELINE_PARTS "/", lifeline_parts[at].label, "/",
                                       lifeline_parts[at].directory, "/", stem, kinds[kind]) ||
                            system_access_at(AT_FDCWD, found, 0) < 0 || !lifeline_link(name, found))
                                continue;
                        firmware->linked++;
                        //      Segments: the kernel asks for NAME with its last
                        //      three letters made bNN, for each loadable one
                        //      only, so the numbers have gaps (cdsp.b07).
                        if (kind == 1)
                        {
                                lifeline_segments segments = {name, stem};

                                found[string_length(found) - string_length(stem) - sizeof(".mdt")] = end;
                                host_each_entry(found, lifeline_segment_visit, address_of segments);
                        }
                        return;
                }
        }
}

/* Every firmware-name in the device tree, below path. */
static bool lifeline_tree_visit(string_address directory, string_address name, address_any opaque)
{
        p8 path[HOST_PATH_ROOM];
        p8 names[1024];
        bipolar got;

        if (!host_join(path, sizeof(path), directory, "/", name))
                return true;
        if (!string_equals(name, "firmware-name"))
        {
                if (file_is_directory(AT_FDCWD, path))
                        host_each_entry(path, lifeline_tree_visit, opaque);
                return true;
        }
        got = file_slurp_once_at(AT_FDCWD, path, names, sizeof(names) - 1);
        if (got <= 0)
                return true;
        names[got] = end;
        for (positive at = 0; at < (positive)got; at += string_length(names + at) + 1)
                if (names[at])
                        lifeline_firmware_name((lifeline_firmware address_to)opaque, names + at);
        return true;
}

/* The bluetooth partition's files, under qca/ in lower case, as the kernel's
   Qualcomm Bluetooth driver asks for them. */
static bool lifeline_bluetooth_visit(string_address directory, string_address name, address_any opaque)
{
        p8 target[HOST_PATH_ROOM];
        p8 linked[HOST_PATH_ROOM];

        if (!host_join(target, sizeof(target), directory, "/", name) ||
            !host_join(linked, sizeof(linked), "qca/", name))
                return true;
        for (p8 address_to at = linked; *at; at++)
                if (*at >= 'A' && *at <= 'Z')
                        *at += 'a' - 'A';
        if (lifeline_link(linked, target))
                ((lifeline_firmware address_to)opaque)->linked++;
        return true;
}

/* A Qualcomm Bluetooth controller bound again once its firmware is linked.
   hci_qca loads the firmware in the controller's setup, which ran as it
   probed, before the partition was mounted; a setup that failed leaves the
   controller unannounced to the management interface, so no power on
   reaches it. Unbound and bound, it sets up again with its files there. */
static bool lifeline_bluetooth_rebind(string_address directory, string_address name, address_any opaque)
{
        p8 path[HOST_PATH_ROOM];

        (void)opaque;
        //      The driver's directory holds its controls beside its devices:
        //      a device is the entry with a subsystem.
        if (!host_join(path, sizeof(path), directory, "/", name, "/subsystem") ||
            system_access_at(AT_FDCWD, path, 0) < 0 ||
            !host_join(path, sizeof(path), directory, "/unbind"))
                return true;
        lifeline_write(path, name);
        if (host_join(path, sizeof(path), directory, "/bind"))
                lifeline_write(path, name);
        return true;
}

/* A remote processor that gave up for want of its firmware, started again
   now that its firmware is there. The modem's waits for Wi-Fi: it is a
   cellular radio too, and radios stay off until the user turns one on, so
   only a Wi-Fi that is on (radio_switch, src/sh/host/radio.c) starts it,
   after the services it asks for (src/sh/host/qrtr.c) are published. */
static bool lifeline_remoteproc_visit(string_address directory, string_address name, address_any opaque)
{
        p8 path[HOST_PATH_ROOM];
        p8 value[HOST_PATH_ROOM];
        p8 firmware[HOST_PATH_ROOM];

        (void)opaque;
        //      A machine a charger started only charges: its remote processors (the modem, the DSPs) stay off.
        if (machine_charging_only() ||
            !host_join(path, sizeof(path), directory, "/", name, "/state") ||
            host_read_kernel(path, value, sizeof(value)) <= 0 || !string_equals(value, "offline") ||
            !host_join(path, sizeof(path), directory, "/", name, "/firmware") ||
            host_read_kernel(path, value, sizeof(value)) <= 0 ||
            (radio_modem_firmware(value) && radio_kept(NET_WIFI_POWER) == 0) ||
            !host_join(firmware, sizeof(firmware), LIFELINE_FIRMWARE "/", value) ||
            system_access_at(AT_FDCWD, firmware, 0) < 0 ||
            !host_join(path, sizeof(path), directory, "/", name, "/state"))
                return true;
        if (radio_modem_firmware(value) && !qrtr_services_start())
                host_kmsg((string_address[]){"the modem's services did not start; the modem is started without them",
                                             null});
        lifeline_write(path, "start\n");
        return true;
}

/* A GPU that comes up at its first open, opened once its firmware is
   linked. msm reads the GPU's firmware and loads its zap shader at the first
   open of either of its nodes, and an open that found them missing (the
   compositor's, before the partitions were mounted) leaves the GPU down until
   the next open. Opened and closed here, it comes up before any program asks
   for it. */
static bool lifeline_render_visit(string_address directory, string_address name, address_any opaque)
{
        p8 path[HOST_PATH_ROOM];
        bipolar handle;

        (void)opaque;
        if (!string_has_prefix(name, "renderD") || !host_join(path, sizeof(path), directory, "/", name))
                return true;
        handle = system_open_at(AT_FDCWD, path, FILE_READ_WRITE | O_CLOEXEC | O_NOFOLLOW);
        if (handle >= 0)
                system_close((positive)handle);
        return true;
}

/*
        Mounts the partitions as the disk shows them and links their firmware.
        True once every partition the disk shows is settled (its type is known,
        so it is mounted or it is a type the loader does not mount), and at
        least one shows; until then the caller keeps asking, and the settle's
        last moment ends the wait whatever is missing. A pass that mounts
        something links again, since the names in the tree may now resolve.
*/
static bool lifeline_firmware_take(lifeline_firmware address_to firmware)
{
        positive before = lifeline_mounts(firmware);
        bool shown = false;

        storage_each_device(lifeline_part_visit, firmware);
        if (lifeline_mounts(firmware) != before)
        {
                host_state_directory(LIFELINE_FIRMWARE, 0755);
                host_each_entry(LIFELINE_TREE, lifeline_tree_visit, firmware);
                positive linked = firmware->linked;
                bool bluetooth = false;

                for (positive at = 0; at < array_count(lifeline_parts); at++)
                        if (firmware->mounted[at] && string_equals(lifeline_parts[at].label, "bluetooth"))
                        {
                                linked = firmware->linked;
                                host_each_entry(LIFELINE_PARTS "/bluetooth/image", lifeline_bluetooth_visit, firmware);
                                bluetooth = firmware->linked != linked;
                        }
                if (firmware->linked)
                {
                        lifeline_write("/sys/module/firmware_class/parameters/path", LIFELINE_FIRMWARE);
                        host_each_entry("/sys/class/remoteproc", lifeline_remoteproc_visit, null);
                        //      The ADSP's sensors domain reads its files from the phone as it starts.
                        if (!machine_charging_only())
                                dsp_files_start();
                        if (bluetooth)
                                host_each_entry(LIFELINE_QCA_DRIVER, lifeline_bluetooth_rebind, null);
                        host_each_entry("/dev/dri", lifeline_render_visit, null);
                        host_kmsg((string_address[]){"firmware from the phone's own partitions, linked under ",
                                                     LIFELINE_FIRMWARE, null});
                }
        }
        for (positive at = 0; at < array_count(lifeline_parts); at++)
        {
                if (!firmware->seen[at])
                        continue;
                if (!firmware->settled[at])
                        return false;
                shown = true;
        }
        return shown;
}

// USB ----------------------------------------------------------------

typedef struct
{
        p8 name[HOST_NAME_ROOM];
        bool bound;
} lifeline_udc;

static bool lifeline_udc_visit(string_address directory, string_address name, address_any opaque)
{
        lifeline_udc address_to udc = (lifeline_udc address_to)opaque;
        p8 path[HOST_PATH_ROOM];
        p8 function[HOST_NAME_ROOM];

        if (!udc->name[0])
                string_copy_bounded(udc->name, name, sizeof(udc->name));
        if (host_join(path, sizeof(path), directory, "/", name, "/function") &&
            host_read_kernel(path, function, sizeof(function)) > 0)
                udc->bound = true;
        return true;
}

static fn lifeline_put(string_address directory, string_address name, string_address value)
{
        p8 path[HOST_PATH_ROOM];

        if (host_join(path, sizeof(path), directory, "/", name))
                lifeline_write(path, value);
}

/*
        A configfs gadget, two serial ports and network, on the first USB
        device controller, when no gadget holds one yet: false while there is
        no controller, or while the gadget's binding to it does not read back.
        The serial ports are made in order, so the shell's is ttyGS0 (the
        kernel's console=ttyGS0) and the logs' is ttyGS1, and linked into the
        configuration in the same order, so a computer finds the logs' port
        as the second serial interface.
*/
static bool lifeline_gadget(void)
{
        static const string_address directories[] = {
            LIFELINE_GADGET, LIFELINE_GADGET "/strings/0x409", LIFELINE_GADGET "/configs/c.1",
            LIFELINE_GADGET "/configs/c.1/strings/0x409", LIFELINE_GADGET "/functions/acm.usb0",
#if MOONWATER_STRICT_HOST < STRICT_TIGHT
            LIFELINE_GADGET "/functions/acm.logs",
#endif
            NET_GADGET_NETWORK};
        static const string_address functions[] = {"acm.usb0",
#if MOONWATER_STRICT_HOST < STRICT_TIGHT
                                                   "acm.logs",
#endif
                                                   "ncm.usb0"};
        lifeline_udc udc;
        p8 name[HOST_NAME_ROOM];
        p8 bound[HOST_NAME_ROOM];

        memory_zero(address_of udc, sizeof(udc));
        host_each_entry("/sys/class/udc", lifeline_udc_visit, address_of udc);
        if (!udc.name[0])
                return false;
        if (udc.bound)
                return true;

        if (system_access_at(AT_FDCWD, "/sys/kernel/config/usb_gadget", 0) < 0)
                (void)system_mount("configfs", "/sys/kernel/config", "configfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, 0);
        for (positive at = 0; at < array_count(directories); at++)
                (void)host_make_directory(directories[at], 0755, false);
        lifeline_put(LIFELINE_GADGET, "idVendor", "0x" NET_GADGET_VENDOR);   // Linux Foundation
        lifeline_put(LIFELINE_GADGET, "idProduct", "0x" NET_GADGET_PRODUCT); // Multifunction Composite Gadget
        lifeline_put(LIFELINE_GADGET "/strings/0x409", "manufacturer", NET_GADGET_MAKER);
        lifeline_put(LIFELINE_GADGET "/strings/0x409", "product", "Moonwater console and network");
        if (host_read_kernel("/proc/sys/kernel/hostname", name, sizeof(name)) > 0)
                lifeline_put(LIFELINE_GADGET "/strings/0x409", "serialnumber", name);
        lifeline_put(LIFELINE_GADGET "/configs/c.1/strings/0x409", "configuration", "console and network");
        for (positive at = 0; at < array_count(functions); at++)
        {
                p8 from[HOST_PATH_ROOM];
                p8 to[HOST_PATH_ROOM];

                if (host_join(from, sizeof(from), LIFELINE_GADGET "/functions/", functions[at]) &&
                    host_join(to, sizeof(to), LIFELINE_GADGET "/configs/c.1/", functions[at]))
                        (void)system_symbolic_link_at(from, AT_FDCWD, to);
        }
        lifeline_put(LIFELINE_GADGET, "UDC", udc.name);
        return host_read_kernel(LIFELINE_GADGET "/UDC", bound, sizeof(bound)) > 0 && string_equals(bound, udc.name);
}

/*
        Waits for the kernel's next uevent (any: a controller, a partition or a
        tty is one), then takes what else came with it, so a burst is one wake.
        Where no uevent socket could be had it waits pause instead.
*/
static fn lifeline_uevent_wait(bipolar events, p64 pause)
{
        p8 drop[1];

        if (events < 0)
        {
                host_pause(pause);
                return;
        }
        if (descriptor_wait_readable(events, null, null) <= 0)
                return;
        while (socket_receive((b32)events, drop, 0, MSG_DONTWAIT, 0, 0) >= 0)
                ;
}

/* A shell on the USB serial console, what pstore held said first. */
static bipolar lifeline_serial_shell(void)
{
        bipolar child = system_fork();
        bipolar handle;
        p8 summary[4096];
        bipolar got;

        if (child)
                return child;
        system_call(syscall(setsid));
        handle = system_open_at(AT_FDCWD, LIFELINE_SERIAL, FILE_READ_WRITE | O_NOCTTY | O_CLOEXEC);
        if (handle < 0)
                system_call_1(syscall(exit), 126);
        (void)system_control(handle, PTY_TIOCSCTTY, 0);
        for (positive at = 0; at < 3; at++)
                system_call_3(syscall(dup3), (positive)handle, at, 0);
        got = file_slurp_once_at(AT_FDCWD, LIFELINE_SUMMARY, summary, sizeof(summary));
        if (got > 0)
                system_write_all(1, summary, (positive)got);
        system_call_1(syscall(chdir), (positive)(string_address) "/root");
        (void)shell_exec_file(init_program, init_argv, 1, init_envp);
        system_call_1(syscall(exit), 127);
        return -1;
}

// Logs ---------------------------------------------------------------

/*
        The machine's logs, kept where a new install over the disk does not
        write, and given to the computer on the other end of the cable when
        it asks for them.

        What is kept: the kernel's log, every record /dev/kmsg holds from the
        first one on; what anything writes on the console (PID 1 and every
        service it starts), caught by redirecting the console (TIOCCONS) to a
        pseudoterminal whose other end copies it on to the screen; and what
        pstore held from the start before. It goes into the moonwater-logs
        partition (HOST_LOGS_NAME) that an install inside a phone's userdata
        has after its data partition, which build phonedisk never writes, so
        the logs of every start survive the next install over userdata until
        the ring comes round to them. Until that partition turns up (settle
        finds the install), what comes is held in memory, as much as a
        thousandth of the machine's memory, the oldest going first, and it
        goes into the partition when it does.

        The partition is blocks of LIFELINE_LOG_BLOCK bytes. The first is the
        header: its magic, and how far the computer has said it has read (a
        start, a record number within it, and a length). The rest are a ring
        of records, one block each: a magic, the start it belongs to, its
        number within that start, the length of the text it carries, and a
        CRC-32 over all of that and the text. The record being filled is
        written again whenever text has come and nothing more is waiting,
        and synced at most once a second (lifeline_log_sync), so a start that
        dies loses only what came in its last moments, and pstore has those. The ring is in time order from the
        block after the newest record, and the next start begins there.

        The second serial port of the USB gadget (ttyGS1) is the way out. The
        computer sends one line:

            logs                         every record past what it has read
            all                          every record the ring holds
            ack START NUMBER LENGTH      it has read up to there

        and the answer to logs and all is "moonwater-logs START" (this start's
        number) and a newline, then a frame for each record, "R START NUMBER
        FROM LENGTH" and a newline followed by LENGTH bytes of that record's
        text from FROM on, and then "E" and a newline. A process of its own
        sends it, so a computer that stops reading holds up nothing here.
*/
#define LIFELINE_LOG_BLOCK 4096u
#define LIFELINE_LOG_HEAD 32u
#define LIFELINE_LOG_TEXT (LIFELINE_LOG_BLOCK - LIFELINE_LOG_HEAD)
#define LIFELINE_LOG_RECORD "MWLOGREC"
#define LIFELINE_LOG_HEADER "MWLOGHDR"
#define LIFELINE_LOG_SYNC_NS ((p64)1000000000)
//      TIOCCONS, and BLKGETSIZE64 (_IOR(0x12, 114, size_t)).
#define LIFELINE_TIOCCONS 0x541du
#define LIFELINE_BLKGETSIZE64 0x80081272u
//      What one read of /dev/kmsg can be: a record of the kernel's longest
//      line, its prefix and its dictionary.
#define LIFELINE_KMSG_ROOM 8192u

typedef struct
{
        bipolar area;             // the partition, or -1 while it is not found
        p64 slots;                // records the ring holds
        p64 slot;                 // the one being filled
        p64 start;                // this start's number
        p64 number;               // the record's number within this start
        p32 length;               // text in it so far
        bool dirty;               // text not yet written
        bool unsynced;            // written, not yet synced to the disk
        p64 synced;               // the boot clock of the last sync
        p8 block[LIFELINE_LOG_BLOCK];
        p64 ack_start, ack_number;
        p32 ack_length;
        bool acked;
        p8 address_to held;       // text from before the partition was found
        positive held_room, held_used;
        bipolar serial;           // ttyGS1, or -1
        p64 serial_retry;         // the boot clock a closed one is tried again at
        p64 serial_backoff;
        p8 line[128];
        positive line_used;
        bipolar sender;           // the process sending the logs, or 0
} lifeline_log;

static fn lifeline_log_seal(p8 address_to block, p64 start, p64 number, p32 length)
{
        p32 sum;

        memory_copy(block, LIFELINE_LOG_RECORD, 8);
        storage_put64(block + 8, start);
        storage_put64(block + 16, number);
        storage_put32(block + 24, length);
        sum = hash_crc32(~(p32)0, block, 28);
        sum = hash_crc32(sum, block + LIFELINE_LOG_HEAD, length);
        storage_put32(block + 28, ~sum);
}

/* Whether a block is a record whole: its magic, a length that fits, and its sum. */
static bool lifeline_log_record_good(p8 address_to block)
{
        p32 length = storage_le32(block + 24);
        p32 sum;

        if (memory_compare(block, LIFELINE_LOG_RECORD, 8) || length > LIFELINE_LOG_TEXT)
                return false;
        sum = hash_crc32(~(p32)0, block, 28);
        sum = hash_crc32(sum, block + LIFELINE_LOG_HEAD, length);
        return ~sum == storage_le32(block + 28);
}

/* The record being filled, written where it goes, and synced. */
static fn lifeline_log_flush(lifeline_log address_to log)
{
        if (log->area < 0 || !log->dirty)
                return;
        lifeline_log_seal(log->block, log->start, log->number, log->length);
        (void)system_call_4(syscall(pwrite64), (positive)log->area, (positive)log->block, LIFELINE_LOG_BLOCK,
                            (positive)((log->slot + 1) * LIFELINE_LOG_BLOCK));
        log->dirty = false;
        log->unsynced = true;
}

/*
        What was written goes to the disk at most once a LIFELINE_LOG_SYNC_NS:
        a sync is a cache flush of the whole disk under it, tens of
        milliseconds on a phone's, and one for every kernel record kept the
        keeper in the disk's queue rather than at the port. A start that dies
        loses at most that last span, and pstore has its end. Nanoseconds
        until the next one is due, 0 when there is none to make.
*/
static p64 lifeline_log_sync(lifeline_log address_to log)
{
        p64 now;

        if (log->area < 0 || !log->unsynced)
                return 0;
        now = system_clock_ns(HOST_CLOCK_BOOTTIME);
        if (now - log->synced < LIFELINE_LOG_SYNC_NS)
                return log->synced + LIFELINE_LOG_SYNC_NS - now;
        (void)system_call_1(syscall(fdatasync), (positive)log->area);
        log->unsynced = false;
        log->synced = now;
        return 0;
}

static fn lifeline_log_header_write(lifeline_log address_to log)
{
        p8 header[LIFELINE_LOG_BLOCK];

        memory_zero(header, sizeof(header));
        memory_copy(header, LIFELINE_LOG_HEADER, 8);
        storage_put64(header + 8, log->ack_start);
        storage_put64(header + 16, log->ack_number);
        storage_put32(header + 24, log->ack_length);
        storage_put32(header + 28, ~hash_crc32(~(p32)0, header, 28));
        (void)system_call_4(syscall(pwrite64), (positive)log->area, (positive)header, sizeof(header), 0);
        (void)system_call_1(syscall(fdatasync), (positive)log->area);
}

/* Text into the logs: the partition's ring once there is one, memory until then. */
static fn lifeline_log_put(lifeline_log address_to log, const p8 address_to text, positive length)
{
        if (log->area < 0)
        {
                if (!log->held || !log->held_room)
                        return;
                if (length > log->held_room)
                {
                        text += length - log->held_room;
                        length = log->held_room;
                }
                if (log->held_used + length > log->held_room)
                {
                        positive drop = log->held_used + length - log->held_room;

                        memory_copy(log->held, log->held + drop, log->held_used - drop);
                        log->held_used -= drop;
                }
                memory_copy(log->held + log->held_used, text, length);
                log->held_used += length;
                return;
        }
        while (length)
        {
                positive room = LIFELINE_LOG_TEXT - log->length;
                positive take = length < room ? length : room;

                memory_copy(log->block + LIFELINE_LOG_HEAD + log->length, text, take);
                log->length += (p32)take;
                log->dirty = true;
                text += take;
                length -= take;
                if (log->length == LIFELINE_LOG_TEXT)
                {
                        lifeline_log_flush(log);
                        log->slot = (log->slot + 1) % log->slots;
                        log->number++;
                        log->length = 0;
                        memory_zero(log->block, sizeof(log->block));
                }
        }
}

static fn lifeline_log_say(lifeline_log address_to log, string_address text)
{
        lifeline_log_put(log, text, string_length(text));
}

typedef struct
{
        p8 device[HOST_NAME_ROOM];
        p8 name[HOST_NAME_ROOM];
} lifeline_log_find;

/* The partition named HOST_LOGS_NAME, by its uevent's PARTNAME and DEVNAME. */
static bool lifeline_log_visit(string_address directory, string_address name, address_any opaque)
{
        lifeline_log_find address_to find = (lifeline_log_find address_to)opaque;
        p8 path[HOST_PATH_ROOM];
        p8 text[1024];
        bipolar got;
        p8 address_to line;

        if (!host_join(path, sizeof(path), directory, "/", name, "/uevent") ||
            (got = file_slurp_once_at(AT_FDCWD, path, text, sizeof(text) - 1)) <= 0)
                return true;
        text[got] = end;
        if (!memory_search(text, (positive)got, "\nPARTNAME=" HOST_LOGS_NAME "\n",
                               sizeof("\nPARTNAME=" HOST_LOGS_NAME "\n") - 1))
                return true;
        line = memory_search(text, (positive)got, "DEVNAME=", 8);
        if (!line)
                return true;
        line += 8;
        for (positive at = 0; at + 1 < sizeof(find->device) && line[at] && line[at] != '\n'; at++)
        {
                find->device[at] = line[at];
                find->device[at + 1] = end;
        }
        string_copy_bounded(find->name, name, sizeof(find->name));
        return false;
}

/*
        The partition, found, opened and read through once: the header's
        acknowledgement, and the newest record, after which this start
        begins. It is read in pieces of the size its queue takes in one
        request. False while there is none.
*/
static bool lifeline_log_open(lifeline_log address_to log)
{
        lifeline_log_find find;
        p8 path[HOST_PATH_ROOM];
        p8 text[32];
        p64 bytes = 0;
        positive piece = LIFELINE_LOG_BLOCK;
        p8 address_to buffer;
        bipolar area;
        bool any = false;
        p64 newest_start = 0, newest_number = 0, newest_slot = 0;

        memory_zero(address_of find, sizeof(find));
        host_each_entry("/sys/class/block", lifeline_log_visit, address_of find);
        if (!find.device[0] || !host_join(path, sizeof(path), "/dev/", find.device))
                return false;
        area = system_open_at(AT_FDCWD, path, FILE_READ_WRITE | O_CLOEXEC | O_NOFOLLOW);
        if (area < 0)
                return false;
        if (system_control(area, LIFELINE_BLKGETSIZE64, address_of bytes) < 0 ||
            bytes / LIFELINE_LOG_BLOCK < 2)
        {
                system_close(area);
                return false;
        }
        if (host_join(path, sizeof(path), "/sys/class/block/", find.name, "/../queue/max_sectors_kb") &&
            host_read_kernel(path, text, sizeof(text)) > 0)
        {
                positive used = 0;
                positive kilobytes = string_digits_max(text, 1u << 30, address_of used);

                if (used && kilobytes * 1024 >= LIFELINE_LOG_BLOCK)
                        piece = kilobytes * 1024 / LIFELINE_LOG_BLOCK * LIFELINE_LOG_BLOCK;
        }
        buffer = memory_checked(piece);
        if (!buffer)
        {
                system_close(area);
                return false;
        }

        log->area = area;
        log->slots = bytes / LIFELINE_LOG_BLOCK - 1;
        if (system_call_4(syscall(pread64), (positive)area, (positive)buffer, LIFELINE_LOG_BLOCK, 0) ==
                LIFELINE_LOG_BLOCK &&
            !memory_compare(buffer, LIFELINE_LOG_HEADER, 8) &&
            ~hash_crc32(~(p32)0, buffer, 28) == storage_le32(buffer + 28))
        {
                log->ack_start = storage_le64(buffer + 8);
                log->ack_number = storage_le64(buffer + 16);
                log->ack_length = storage_le32(buffer + 24);
                log->acked = true;
        }
        for (p64 at = 0; at < log->slots;)
        {
                p64 count = (p64)(piece / LIFELINE_LOG_BLOCK);
                bipolar got;

                if (count > log->slots - at)
                        count = log->slots - at;
                got = system_call_4(syscall(pread64), (positive)area, (positive)buffer,
                                    (positive)(count * LIFELINE_LOG_BLOCK), (positive)((at + 1) * LIFELINE_LOG_BLOCK));
                if (got < (bipolar)LIFELINE_LOG_BLOCK)
                        break;
                count = (p64)got / LIFELINE_LOG_BLOCK;
                for (p64 one = 0; one < count; one++)
                {
                        p8 address_to block = buffer + one * LIFELINE_LOG_BLOCK;
                        p64 start, number;

                        if (!lifeline_log_record_good(block))
                                continue;
                        start = storage_le64(block + 8);
                        number = storage_le64(block + 16);
                        if (!any || start > newest_start || (start == newest_start && number >= newest_number))
                        {
                                newest_start = start;
                                newest_number = number;
                                newest_slot = at + one;
                                any = true;
                        }
                }
                at += count;
        }
        memory_free(buffer, piece);

        log->start = any ? newest_start + 1 : 1;
        log->slot = any ? (newest_slot + 1) % log->slots : 0;
        log->number = 0;
        log->length = 0;
        memory_zero(log->block, sizeof(log->block));
        if (!log->acked)
                lifeline_log_header_write(log);
        if (log->held)
        {
                p8 address_to held = log->held;
                positive used = log->held_used;

                log->held = null;
                lifeline_log_put(log, held, used);
                memory_free(held, log->held_room);
                log->held_used = 0;
        }
        lifeline_log_flush(log);
        return true;
}

static positive lifeline_log_number(p8 address_to at, p64 value)
{
        return positive_into_string(at, (positive)value);
}

/*
        One frame: "R START NUMBER FROM LENGTH", a newline, and the text. False
        once the computer is gone.
*/
static bool lifeline_log_frame(bipolar serial, p64 start, p64 number, p32 from, p8 address_to text, p32 length)
{
        p8 head[128];
        positive used = 0;

        head[used++] = 'R';
        head[used++] = ' ';
        used += lifeline_log_number(head + used, start);
        head[used++] = ' ';
        used += lifeline_log_number(head + used, number);
        head[used++] = ' ';
        used += lifeline_log_number(head + used, from);
        head[used++] = ' ';
        used += lifeline_log_number(head + used, length);
        head[used++] = '\n';
        return system_write_all((positive)serial, head, used) == used &&
               system_write_all((positive)serial, text, length) == length;
}

/*
        The sending process: the records past the acknowledgement (or all of
        them), oldest first, from the block after the one being filled round
        to it, then the end. What was held in memory, where no partition was
        found, goes as start 0.
*/
static DEAD_END fn lifeline_log_send(lifeline_log address_to log, bool all)
{
        bipolar serial = system_open_at(AT_FDCWD, LIFELINE_LOG_SERIAL, FILE_WRITE | O_NOCTTY | O_CLOEXEC);
        p8 head[64];
        positive used;
        p8 block[LIFELINE_LOG_BLOCK];

        if (serial < 0)
                system_call_1(syscall(exit), 1);
        used = sizeof("moonwater-logs ") - 1;
        memory_copy(head, "moonwater-logs ", used);
        used += lifeline_log_number(head + used, log->area < 0 ? 0 : log->start);
        head[used++] = '\n';
        if (system_write_all((positive)serial, head, used) != used)
                system_call_1(syscall(exit), 1);
        if (log->area < 0)
        {
                if (log->held && log->held_used)
                        for (positive at = 0; at < log->held_used; at += LIFELINE_LOG_TEXT)
                        {
                                positive length = log->held_used - at < LIFELINE_LOG_TEXT ? log->held_used - at
                                                                                       : LIFELINE_LOG_TEXT;

                                if (!lifeline_log_frame(serial, 0, at / LIFELINE_LOG_TEXT, 0, log->held + at,
                                                        (p32)length))
                                        system_call_1(syscall(exit), 1);
                        }
        }
        else
                for (p64 step = 1; step <= log->slots; step++)
                {
                        p64 slot = (log->slot + step) % log->slots;
                        p64 start, number;
                        p32 length, from = 0;

                        if (system_call_4(syscall(pread64), (positive)log->area, (positive)block, sizeof(block),
                                          (positive)((slot + 1) * LIFELINE_LOG_BLOCK)) != (bipolar)sizeof(block) ||
                            !lifeline_log_record_good(block))
                                continue;
                        start = storage_le64(block + 8);
                        number = storage_le64(block + 16);
                        length = storage_le32(block + 24);
                        if (!all && log->acked)
                        {
                                if (start < log->ack_start || (start == log->ack_start && number < log->ack_number))
                                        continue;
                                if (start == log->ack_start && number == log->ack_number)
                                        from = log->ack_length;
                        }
                        if (from >= length)
                                continue;
                        if (!lifeline_log_frame(serial, start, number, from, block + LIFELINE_LOG_HEAD + from,
                                                length - from))
                                system_call_1(syscall(exit), 1);
                }
        (void)system_write_all((positive)serial, "E\n", 2);
        system_call_1(syscall(exit), 0);
        for (;;)
                ;
}

/* A number of a command line, and where the next word starts. */
static bool lifeline_log_word(p8 address_to address_to at, p64 address_to value)
{
        positive used = 0;

        while (**at == ' ')
                (*at)++;
        *value = (p64)string_digits_max(*at, (positive)-1, address_of used);
        *at += used;
        return used > 0;
}

/* A line from the computer. */
static fn lifeline_log_command(lifeline_log address_to log)
{
        p8 address_to line = log->line;
        p64 start, number, length;

        if (string_equals(line, "logs") || string_equals(line, "all"))
        {
                bipolar child;

                //      A sender still there is one whose computer stopped reading
                //      (or one that has just ended and is not yet reaped): the
                //      computer has asked again, so it goes.
                if (log->sender > 0)
                {
                        if (system_call_4(syscall(wait4), (positive)log->sender, 0, WNOHANG, 0) == 0)
                        {
                                (void)system_call_2(syscall(kill), (positive)log->sender, SIGKILL);
                                (void)system_call_4(syscall(wait4), (positive)log->sender, 0, 0, 0);
                        }
                        log->sender = 0;
                }
                lifeline_log_flush(log);
                child = system_fork();
                if (child == 0)
                        lifeline_log_send(log, string_equals(line, "all"));
                if (child > 0)
                        log->sender = child;
                return;
        }
        if (string_compare_max(line, "ack ", 4) || log->area < 0)
                return;
        line += 4;
        if (!lifeline_log_word(address_of line, address_of start) ||
            !lifeline_log_word(address_of line, address_of number) ||
            !lifeline_log_word(address_of line, address_of length) || length > LIFELINE_LOG_TEXT)
                return;
        log->ack_start = start;
        log->ack_number = number;
        log->ack_length = (p32)length;
        log->acked = true;
        lifeline_log_header_write(log);
}

/* What the computer sent, a line at a time; a port that hung up is closed, and tried again later. */
static fn lifeline_log_listen(lifeline_log address_to log)
{
        p8 bytes[256];

        for (;;)
        {
                bipolar got = system_read_once(log->serial, bytes, sizeof(bytes));

                if (got == -EAGAIN || got == -EINTR)
                        return;
                if (got <= 0)
                {
                        system_close(log->serial);
                        log->serial = -1;
                        log->serial_backoff = log->serial_backoff ? log->serial_backoff * 2 : RESTART_BACKOFF_NS;
                        if (log->serial_backoff > RESTART_BACKOFF_MAX_NS)
                                log->serial_backoff = RESTART_BACKOFF_MAX_NS;
                        log->serial_retry = system_clock_ns(HOST_CLOCK_BOOTTIME) + log->serial_backoff;
                        return;
                }
                log->serial_backoff = 0;
                for (bipolar at = 0; at < got; at++)
                {
                        p8 c = bytes[at];

                        if (c == '\r' || c == '\n')
                        {
                                log->line[log->line_used] = end;
                                if (log->line_used)
                                        lifeline_log_command(log);
                                log->line_used = 0;
                        }
                        else if (log->line_used + 1 < sizeof(log->line))
                                log->line[log->line_used++] = c;
                }
        }
}

/* The logs' serial port, raw both ways, once it is there. */
static fn lifeline_log_serial_open(lifeline_log address_to log)
{
        terminal_modes modes;
        bipolar serial;

        if (log->serial >= 0 || system_clock_ns(HOST_CLOCK_BOOTTIME) < log->serial_retry)
                return;
        serial = system_open_at(AT_FDCWD, LIFELINE_LOG_SERIAL, FILE_READ_WRITE | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (serial < 0)
                return;
        if (system_control(serial, PTY_TCGETS, address_of modes) >= 0)
        {
                modes.arriving = 0;
                modes.leaving = 0;
                modes.behaviour = 0;
                modes.controls[6] = 1;          // VMIN: a read waits for a byte (or says EAGAIN)
                modes.controls[5] = 0;          // VTIME
                (void)system_control(serial, PTY_TCSETS, address_of modes);
        }
        log->serial = serial;
        log->line_used = 0;
}

/*
        One /dev/kmsg record as a line: "[SECONDS.MICROSECONDS] text". The
        record is "level,sequence,microseconds,flags;text", a newline, and
        dictionary lines after it, which are left out.
*/
static fn lifeline_log_kernel(lifeline_log address_to log, p8 address_to record, positive length)
{
        p8 head[48];
        positive at = 0, used = 0, field = 0;
        p64 microseconds = 0;
        positive text, stop;

        while (at < length && record[at] != ';')
        {
                if (record[at] == ',')
                        field++;
                else if (field == 2 && record[at] >= '0' && record[at] <= '9')
                        microseconds = microseconds * 10 + (p64)(record[at] - '0');
                at++;
        }
        if (at >= length)
                return;
        text = at + 1;
        for (stop = text; stop < length && record[stop] != '\n'; stop++)
                ;
        head[used++] = '[';
        {
                p8 digits[24];
                positive count = positive_into_string(digits, (positive)(microseconds / 1000000));

                for (positive pad = count; pad < 5; pad++)
                        head[used++] = ' ';
                memory_copy(head + used, digits, count);
                used += count;
                head[used++] = '.';
                count = positive_into_string(digits, (positive)(microseconds % 1000000));
                for (positive pad = count; pad < 6; pad++)
                        head[used++] = '0';
                memory_copy(head + used, digits, count);
                used += count;
        }
        head[used++] = ']';
        head[used++] = ' ';
        lifeline_log_put(log, head, used);
        lifeline_log_put(log, record + text, stop - text);
        lifeline_log_put(log, "\n", 1);
}

/*
        The console's copier: the console is redirected to a pseudoterminal,
        whose other end this reads and writes on to the console's own device
        (the last of /sys/class/tty/console/active, which is the one
        /dev/console is) and into the pipe to the keeper. Both writes are
        nonblocking and a full one drops: nothing that writes on the console
        ever waits on the logs. When this process ends, its end of the
        pseudoterminal closes, and the kernel takes the redirection back.
*/
static DEAD_END fn lifeline_log_copier(bipolar into)
{
        b32 master = -1, slave = -1;
        terminal_modes modes;
        p8 active[256];
        p8 vt[32];
        p8 path[HOST_PATH_ROOM];
        string_address name = "tty0";
        bipolar screen, got;
        p8 bytes[4096];

        if (process_pty_open(address_of master, address_of slave, false) < 0)
                system_call_1(syscall(exit), 1);
        if (system_control(slave, PTY_TCGETS, address_of modes) >= 0)
        {
                modes.leaving &= ~1u;           // OPOST: the bytes as written
                (void)system_control(slave, PTY_TCSETS, address_of modes);
        }
        got = file_slurp_once_at(AT_FDCWD, "/sys/class/tty/console/active", active, sizeof(active) - 1);
        if (got > 0)
        {
                positive last = 0;

                active[got] = end;
                for (positive at = 0; at < (positive)got; at++)
                        if (active[at] == ' ' || active[at] == '\n')
                                active[at] = end;
                        else if (!at || !active[at - 1])
                                last = at;
                if (active[last])
                        name = active + last;
        }
        //      tty0 is the foreground virtual terminal by way of the console's
        //      own driver, whose writes TIOCCONS redirects like /dev/console's:
        //      a copy written there comes straight back to this pseudoterminal,
        //      and round again, as fast as the logs take it. The terminal it is
        //      now (tty0's active, tty1 as a rule) takes the copy instead.
        if (string_equals(name, "tty0"))
        {
                got = file_slurp_once_at(AT_FDCWD, "/sys/class/tty/tty0/active", vt, sizeof(vt) - 1);
                while (got > 0 && (vt[got - 1] == '\n' || vt[got - 1] == ' '))
                        got--;
                vt[got > 0 ? got : 0] = end;
                name = got > 0 && !string_equals(vt, "tty0") ? vt : null;
        }
        else if (string_equals(name, "console"))
                name = null;
        screen = name && host_join(path, sizeof(path), "/dev/", name)
                     ? system_open_at(AT_FDCWD, path, FILE_WRITE | O_NOCTTY | O_NONBLOCK | O_CLOEXEC)
                     : -1;
        if (system_control(slave, LIFELINE_TIOCCONS, 0) < 0)
                system_call_1(syscall(exit), 1);
        system_close(slave);
        for (;;)
        {
                got = system_read_once(master, bytes, sizeof(bytes));
                if (got == -EINTR)
                        continue;
                if (got <= 0)
                        break;
                if (screen >= 0)
                        (void)system_write_once(screen, bytes, got);
                if (system_write_once(into, bytes, got) == -EPIPE)
                        break;
        }
        system_call_1(syscall(exit), 0);
        for (;;)
                ;
}

/* What pstore held from the start before (kept by lifeline_pstore), into the logs first. */
static bool lifeline_log_pstore_visit(string_address directory, string_address name, address_any opaque)
{
        lifeline_log address_to log = (lifeline_log address_to)opaque;
        p8 path[HOST_PATH_ROOM];
        p8 bytes[4096];
        bipolar handle, got;

        if (string_equals(name, "summary") || !host_join(path, sizeof(path), directory, "/", name))
                return true;
        handle = system_open_at(AT_FDCWD, path, FILE_READ | O_CLOEXEC | O_NOFOLLOW);
        if (handle < 0)
                return true;
        lifeline_log_say(log, "--- what pstore held from the start before: ");
        lifeline_log_say(log, name);
        lifeline_log_say(log, " ---\n");
        while ((got = system_read_once(handle, bytes, sizeof(bytes))) > 0)
                lifeline_log_put(log, bytes, (positive)got);
        lifeline_log_say(log, "\n--- end of ");
        lifeline_log_say(log, name);
        lifeline_log_say(log, " ---\n");
        system_close(handle);
        return true;
}

/*
        The keeper: a process of its own for as long as the machine runs,
        reading the kernel's log and the console's copy as they come, finding
        the partition and the serial port when the kernel's uevents say
        something new is there, and answering the computer.
*/
static DEAD_END fn lifeline_log_keep(void)
{
        static lifeline_log log;
        b32 ends[2] = {-1, -1};
        bipolar kmsg, events, copier = 0;
        p8 record[LIFELINE_KMSG_ROOM];
        p64 sysinfo[16];

        log.area = -1;
        log.serial = -1;
        memory_zero(sysinfo, sizeof(sysinfo));
        //      struct sysinfo: totalram is its fifth word, mem_unit the 32 bits at byte 104.
        if (system_call_1(syscall(sysinfo), (positive)sysinfo) >= 0)
        {
                p64 unit = storage_le32((p8 address_to)sysinfo + 104);

                log.held_room = (positive)(sysinfo[4] * (unit ? unit : 1) / 1024);
                log.held_room = (log.held_room + LIFELINE_LOG_BLOCK - 1) / LIFELINE_LOG_BLOCK * LIFELINE_LOG_BLOCK;
        }
        if (log.held_room)
                log.held = memory_checked(log.held_room);

        if (system_call_2(syscall(pipe2), (positive)ends, O_CLOEXEC | O_NONBLOCK) >= 0)
        {
                copier = system_fork();
                if (copier == 0)
                {
                        system_close(ends[0]);
                        lifeline_log_copier(ends[1]);
                }
                system_close(ends[1]);
                if (copier < 0)
                {
                        system_close(ends[0]);
                        ends[0] = -1;
                }
        }
        kmsg = system_open_at(AT_FDCWD, "/dev/kmsg", FILE_READ | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        events = netlink_open_protocol(LIFELINE_UEVENT, 1);
        host_each_entry(LIFELINE_KEPT, lifeline_log_pstore_visit, address_of log);

        for (;;)
        {
                system_poll_descriptor watched[4];
                positive count = 0;
                timespec span = {0, 0};
                bool timed = false;
                bipolar got;
                p64 due;

                if (log.area < 0)
                        (void)lifeline_log_open(address_of log);
#if MOONWATER_STRICT_HOST < STRICT_TIGHT
                lifeline_log_serial_open(address_of log);
#endif
                while (kmsg >= 0 && (got = system_read_once(kmsg, record, sizeof(record))) != -EAGAIN)
                {
                        if (got == -EPIPE || got == -EINTR)
                                continue;
                        if (got <= 0)
                        {
                                system_close(kmsg);
                                kmsg = -1;
                                break;
                        }
                        lifeline_log_kernel(address_of log, record, (positive)got);
                }
                while (ends[0] >= 0 && (got = system_read_once(ends[0], record, sizeof(record))) != -EAGAIN)
                {
                        if (got == -EINTR)
                                continue;
                        if (got <= 0)
                        {
                                system_close(ends[0]);
                                ends[0] = -1;
                                break;
                        }
                        lifeline_log_put(address_of log, record, (positive)got);
                }
                if (log.serial >= 0)
                        lifeline_log_listen(address_of log);
                lifeline_log_flush(address_of log);
                due = lifeline_log_sync(address_of log);
                while ((got = system_call_4(syscall(wait4), (positive)-1, 0, WNOHANG, 0)) > 0)
                        if (got == log.sender)
                                log.sender = 0;

                if (kmsg >= 0)
                        watched[count++] = (system_poll_descriptor){(b32)kmsg, SYSTEM_POLL_READ, 0};
                if (ends[0] >= 0)
                        watched[count++] = (system_poll_descriptor){(b32)ends[0], SYSTEM_POLL_READ, 0};
                if (log.serial >= 0)
                        watched[count++] = (system_poll_descriptor){(b32)log.serial, SYSTEM_POLL_READ, 0};
                if (events >= 0)
                        watched[count++] = (system_poll_descriptor){(b32)events, SYSTEM_POLL_READ, 0};
                //      A clock only where something is waited for that no uevent
                //      announces: a closed serial port's next try, the partition or
                //      the port where there is no uevent socket, and a sender to reap.
#if MOONWATER_STRICT_HOST < STRICT_TIGHT
                if (log.serial < 0)
                {
                        p64 now = system_clock_ns(HOST_CLOCK_BOOTTIME);

                        if (log.serial_retry > now)
                        {
                                span.tv_sec = (log.serial_retry - now) / 1000000000;
                                span.tv_nsec = (log.serial_retry - now) % 1000000000;
                                timed = true;
                        }
                        else if (events < 0)
                        {
                                span.tv_nsec = LIFELINE_POLL_NS;
                                timed = true;
                        }
                }
#endif
                if ((log.area < 0 && events < 0) || log.sender > 0)
                {
                        span.tv_sec = 0;
                        span.tv_nsec = LIFELINE_POLL_NS;
                        timed = true;
                }
                if (due && (!timed || due < (p64)span.tv_sec * 1000000000 + (p64)span.tv_nsec))
                {
                        span.tv_sec = due / 1000000000;
                        span.tv_nsec = due % 1000000000;
                        timed = true;
                }
                if (!count)
                {
                        host_pause(LIFELINE_POLL_NS);
                        continue;
                }
                got = system_poll_wait(watched, count, timed ? address_of span : null, null);
                if (got > 0 && events >= 0)
                        for (positive at = 0; at < count; at++)
                                if (watched[at].descriptor == (b32)events && watched[at].returned)
                                {
                                        p8 drop[1];

                                        while (socket_receive((b32)events, drop, 0, MSG_DONTWAIT, 0, 0) >= 0)
                                                ;
                                }
        }
}

static COLD fn lifeline_log_start(void)
{
        bipolar child = system_fork();

        if (child == 0)
        {
                system_call(syscall(setsid));
                lifeline_log_keep();
        }
}

static DEAD_END fn lifeline_run(void)
{
        lifeline_firmware firmware;
        bool firmware_done = false;
        bool usb_done = false;
        positive backoff = 0;
        bipolar events;

        memory_zero(address_of firmware, sizeof(firmware));
        system_call(syscall(setsid));
        host_slot_suffix(firmware.slot, sizeof(firmware.slot));

        //      A machine with no device tree and no USB device controller
        //      support (a PC) has nothing here to wait for.
        if (system_access_at(AT_FDCWD, LIFELINE_TREE, 0) < 0 &&
            system_access_at(AT_FDCWD, "/sys/class/udc", 0) < 0)
                system_call_1(syscall(exit), 0);

        lifeline_log_start();

        //      The firmware is looked for until the settle's last moment, as
        //      the disks it is on come up. The USB controller is waited for as
        //      long as it takes its driver to come up, a wake for each uevent
        //      once the firmware is done: a kernel with no device controller
        //      support at all (no udc class) has none to wait for.
        events = netlink_open_protocol(LIFELINE_UEVENT, 1);
        for (;;)
        {
                if (!firmware_done)
                        firmware_done = lifeline_firmware_take(address_of firmware) ||
                                        system_clock_ns(HOST_CLOCK_BOOTTIME) >= HOST_SETTLE_MOST_NS;
                usb_done = usb_done || system_access_at(AT_FDCWD, "/sys/class/udc", 0) < 0 || lifeline_gadget();
                if (firmware_done && usb_done)
                        break;
                if (!firmware_done)
                        host_pause(LIFELINE_POLL_NS);
                else
                        lifeline_uevent_wait(events, LIFELINE_POLL_NS);
        }
        if (events >= 0)
                socket_close((b32)events);
        if (system_access_at(AT_FDCWD, "/sys/class/udc", 0) < 0)
                system_call_1(syscall(exit), 0);

        //      A tight or locked machine gives nobody with a cable a shell: a
        //      charger at an airport is a computer too. Its screen still has one.
#if MOONWATER_STRICT_HOST >= STRICT_TIGHT
        system_call_1(syscall(exit), 0);
#endif
        //      The serial console, for as long as there is one: the shell is
        //      started again when it ends (a computer unplugged hangs it up),
        //      at the console shell's pace when it keeps ending at once, and
        //      a port that is not there (a gadget that did not take) is
        //      looked for again at that pace too.
        for (;;)
        {
                positive started = clock_monotonic_nanoseconds();
                positive status = 0;
                bipolar shell;

                //      A role switch to host unbinds the gadget from its
                //      controller, and the controller comes back as a device
                //      when the cable is a host's no longer: the gadget is
                //      bound again here, so the serial ports return with it.
                if (system_access_at(AT_FDCWD, "/sys/class/udc", 0) >= 0)
                        (void)lifeline_gadget();
                if (system_access_at(AT_FDCWD, LIFELINE_SERIAL, 0) >= 0)
                {
                        shell = lifeline_serial_shell();
                        if (shell > 0)
                                (void)system_wait4_retry(shell, address_of status, 0, null);
                }
                if (clock_monotonic_nanoseconds() - started >= SHELL_SETTLED_NS)
                        backoff = 0;
                else
                        backoff = backoff ? backoff * 2 : RESTART_BACKOFF_NS;
                if (backoff > RESTART_BACKOFF_MAX_NS)
                        backoff = RESTART_BACKOFF_MAX_NS;
                if (backoff)
                        host_pause(backoff);
        }
}

static COLD bipolar lifeline_start(void)
{
        bipolar child = system_fork();

        if (child == 0)
                lifeline_run();
        return child;
}

static DEAD_END b32 system_init()
{
        system_call(syscall(setsid));
        system_resource_limits();
#if MOONWATER_STRICT_FILES >= STRICT_SAFE || MOONWATER_STRICT_HOST >= STRICT_SAFE
        system_kernel_defaults();
#endif
#if !defined(SHELL_NO_CANVAS) && MOONWATER_STRICT_HOST < STRICT_LOCKED
        /*  Desktop memory, compaction, mTHP and network latency tuning:
            fixed dirty byte caps prevent multi-GiB writeback stalls on high-RAM
            machines; zero watermark_boost and compaction_proactiveness avoid
            periodic kswapd/kcompactd frame-time spikes; 64K/128K mTHP cuts
            dTLB misses on advised arenas without 2 MiB compaction cost; and
            tcp_slow_start_after_idle=0 keeps bursty game/web flows warm. */
        {
                static const system_sysctl_entry desktop_tuning[] = {
                    {"/proc/sys/vm/max_map_count", "1048576\n"},
                    {"/proc/sys/kernel/split_lock_mitigate", "0\n"},
                    {"/proc/sys/vm/dirty_background_bytes", "67108864\n"},
                    {"/proc/sys/vm/dirty_bytes", "268435456\n"},
                    {"/proc/sys/vm/watermark_boost_factor", "0\n"},
                    {"/proc/sys/vm/watermark_scale_factor", "125\n"},
                    {"/proc/sys/vm/compaction_proactiveness", "0\n"},
                    {"/proc/sys/vm/page-cluster", "0\n"},
                    {"/sys/kernel/mm/transparent_hugepage/hugepages-64kB/enabled", "madvise\n"},
                    {"/sys/kernel/mm/transparent_hugepage/hugepages-128kB/enabled", "madvise\n"},
                    {"/proc/sys/net/ipv4/tcp_slow_start_after_idle", "0\n"},
                    {"/proc/sys/net/ipv4/tcp_mtu_probing", "1\n"},
                    {"/proc/sys/net/ipv4/tcp_fastopen", "3\n"},
                    {"/proc/sys/net/ipv4/tcp_notsent_lowat", "16384\n"},
                    {"/proc/sys/net/core/rmem_max", "16777216\n"},
                    {"/proc/sys/net/core/wmem_max", "16777216\n"},
                    {"/proc/sys/net/ipv4/tcp_rmem", "4096 131072 16777216\n"},
                    {"/proc/sys/net/ipv4/tcp_wmem", "4096 131072 16777216\n"},
                    {"/proc/sys/net/core/netdev_max_backlog", "4096\n"},
                    {"/proc/sys/fs/inotify/max_user_watches", "524288\n"},
                    {"/proc/sys/fs/inotify/max_user_instances", "1024\n"},
                    {"/proc/sys/vm/vfs_cache_pressure", "50\n"},
                    {"/proc/sys/vm/stat_interval", "10\n"},
                    {"/sys/kernel/mm/transparent_hugepage/defrag", "defer\n"},
                };

                system_sysctl_apply(desktop_tuning, array_count(desktop_tuning));
        }
        system_zram_setup();
#endif
        mount_devpts();
        mount_shm();
#if MOONWATER_STRICT_HOST < STRICT_LOCKED
        if (system_make_directory_at(AT_FDCWD, "/dev/mqueue", 01777) >= 0 ||
            system_access_at(AT_FDCWD, "/dev/mqueue", 0) >= 0)
                (void)system_mount("mqueue", "/dev/mqueue", "mqueue",
                                   MS_NOSUID | MS_NOEXEC | MS_NODEV, 0);
#endif
        link_dev_fd();
        system_ensure_directory("/root", 0700);
        system_ensure_directory("/tmp", 01777);
#ifndef SHELL_NO_INPUT_GROUP
        system_input_group();
#endif
#ifndef SHELL_NO_CANVAS
        system_render_group();
        system_x11_directory();
#endif
        //      Before any service: what the last start left, and how this one
        //      was picked, on the console first.
        lifeline_pstore();
        lifeline_start_said();
        (void)lifeline_start();

        bipolar settling = init_service_start(log, start_service, address_of init_settle);
        positive quick_exits = 0;
        positive backoff = 0;
        positive started = clock_monotonic_nanoseconds();
        bipolar wait_error = 0;

#ifndef SHELL_NO_UTILITIES
        bipolar network = init_service_start(log, start_service, address_of init_network);
        positive network_started = clock_monotonic_nanoseconds();
        positive network_failures = 0;
#endif

        bipolar machine = init_service_start(log, start_service, address_of init_machine);
        positive machine_started = clock_monotonic_nanoseconds();
        positive machine_failures = 0;

        wait_for_settling(settling);
#if !defined(SHELL_NO_CANVAS) && MOONWATER_STRICT_HOST < STRICT_LOCKED
        {
                static const system_sysctl_entry nvme_tuning[] = {
                    {"/sys/block/nvme0n1/queue/rq_affinity", "2\n"},
                    {"/sys/block/nvme0n1/queue/read_ahead_kb", "512\n"},
                    {"/sys/block/nvme1n1/queue/rq_affinity", "2\n"},
                    {"/sys/block/nvme1n1/queue/read_ahead_kb", "512\n"},
                    {"/sys/block/nvme2n1/queue/rq_affinity", "2\n"},
                    {"/sys/block/nvme2n1/queue/read_ahead_kb", "512\n"},
                    {"/sys/block/nvme3n1/queue/rq_affinity", "2\n"},
                    {"/sys/block/nvme3n1/queue/read_ahead_kb", "512\n"},
                };

                system_sysctl_apply(nvme_tuning, array_count(nvme_tuning));
        }
#endif
        started = clock_monotonic_nanoseconds();

        // Returning from PID 1 panics the kernel, which on a machine with no
        // serial console says nothing at all. Retrying at a bounded rate keeps
        // the reason on screen instead.
        bipolar shell = start_shell_until_ready(address_of started);

        while (1)
        {
                positive status = 0;

                // -1 reaps any child, not just the shell: as PID 1 every
                // orphan on the system is eventually ours to collect, and
                // lib.c's retry absorbs the interruptions.
                bipolar reaped = system_wait4_retry(-1, address_of status, 0,
                                                    null);

                // Retrying a failing wait as fast as the CPU allows is the one
                // way PID 1 can spin with nothing to show for it. Say it once
                // per run of the same error, then slow down.
                if (reaped < 0 && reaped != ERROR_NO_CHILDREN)
                {
                        if (reaped != wait_error)
                        {
                                wait_error = reaped;
                                string_format(log, init_label "wait failed: %b\n", reaped);
                                log_flush();
                        }

                        host_pause(RESTART_BACKOFF_NS);
                        continue;
                }

                if (reaped > 0)
                {
                        wait_error = 0;

#ifndef SHELL_NO_UTILITIES
                        if (reaped == network)
                        {
                                if (clock_monotonic_nanoseconds() - network_started >=
                                    NETWORK_SETTLED_NS)
                                        network_failures = 0;
                                else
                                        network_failures++;

                                if (network_failures >= NETWORK_GIVE_UP)
                                {
                                        string_format(log, init_label
                                                      "%s keeps exiting; leaving the "
                                                      "network alone\n", network_program);
                                        log_flush();
                                        network = -1;
                                        continue;
                                }

                                network_started = clock_monotonic_nanoseconds();
                                network = init_service_start(log, start_service,
                                                             address_of init_network);
                                continue;
                        }
#endif

                        if (reaped == machine)
                        {
                                positive code = (positive)wait_status_code(status);
                                positive pause_ns;

                                if (code == 0 || code == 1)
                                {
                                        machine = -1;
                                        continue;
                                }

                                //      Having run for a while is what tells a
                                //      transient apart from a machine that was
                                //      never going to work -- for a death by
                                //      signal, or a /shell that could not exec.
                                //      HOST_MACHINE_FAILED is neither: the
                                //      process got as far as its own code and
                                //      said it could not start or could not keep
                                //      going, and the verdict wait alone puts
                                //      fifteen seconds in front of the two ways
                                //      that happens late. Letting that clear the
                                //      count is a script nobody can source
                                //      restarting for the rest of the boot.
                                if (code != HOST_MACHINE_FAILED &&
                                    clock_monotonic_nanoseconds() - machine_started >=
                                        MACHINE_SETTLED_NS)
                                        machine_failures = 0;
                                else
                                        machine_failures++;

                                if (machine_failures >= MACHINE_GIVE_UP)
                                {
                                        string_format(log, init_label
                                                      "the machine script keeps exiting; "
                                                      "leaving it alone\n");
                                        log_flush();
                                        machine = -1;
                                        continue;
                                }

                                pause_ns = machine_restart_wait(machine_failures);
                                if (pause_ns)
                                        host_pause(pause_ns);
                                machine_started = clock_monotonic_nanoseconds();
                                machine = init_service_start(log, start_service,
                                                             address_of init_machine);
                                continue;
                        }

                        if (reaped != shell)
                                continue;
                }

                // ECHILD means there is nothing left to wait for at all, so
                // the shell is gone whether or not anyone reported it.
                if (reaped == ERROR_NO_CHILDREN)
                {
                        string_format(log, init_label "nothing left to wait for, restarting %s\n",
                                      init_program);
                        log_flush();
                }
                else
                {
                        positive code = (positive)wait_status_code_base((p32)status, 256);

                        string_format(log, code >= 256
                            ? init_label "%s killed by signal %p, restarting\n"
                            : init_label "%s exited (%p), restarting\n", init_program,
                            code >= 256 ? code & 0xff : code);
                        log_flush();
                }

                if (clock_monotonic_nanoseconds() - started >= SHELL_SETTLED_NS)
                {
                        quick_exits = 0;
                        backoff = 0;
                }
                else if (++quick_exits > RESTART_BACKOFF_AFTER)
                {
                        backoff = backoff ? backoff * 2 : RESTART_BACKOFF_NS;

                        if (backoff > RESTART_BACKOFF_MAX_NS)
                                backoff = RESTART_BACKOFF_MAX_NS;

                        string_format(log, init_label "%p restarts in a row, waiting %p ms\n",
                                      quick_exits, backoff / 1000000);
                        log_flush();

                        host_pause(backoff);
                }

                started = clock_monotonic_nanoseconds();
                // Retried here rather than by falling back into wait4,
                // which would have no children to wait for and would report
                // the shell as having died when it never started.
                shell = start_shell_until_ready(address_of started);
        }
}
