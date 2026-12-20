/*
        The editor: multi-tab code and hex editor window on the compositor.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/
#ifndef MOONWATER_CANVAS_EDITOR
#define MOONWATER_CANVAS_EDITOR

#define EDITOR_TABS 16
#define EDITOR_MAP_FROM (8u << 20)
#define EDITOR_READ_MOST (64u << 20)
#define EDITOR_PATH 512

#define EDITOR_EXP_MAX 512

struct editor_exp_item
{
        char name[128];
        b32 is_dir;
        p64 size;
};

struct editor_tab
{
        int kind; // UI_DOCK_TAB_EDITOR, UI_DOCK_TAB_TERMINAL, UI_DOCK_TAB_FILES
        struct ui_text view;
        char path[EDITOR_PATH];
        p8 address_to bytes;
        positive length, mapped, room;
        p64 size, mtime, mtime_nsec;
        unsigned int mode;
        p32 owner, group;
        int folder;
        b32 changed_on_disk;
        // Docked Terminal tab (UI_DOCK_TAB_TERMINAL): a tab of the terminal's own engine (terminal_host_*), and the pane it was drawn in
        struct terminal_tab_slot address_to shell;
        positive shell_mapped;
        int pane[4];
        // Docked File Explorer tab (UI_DOCK_TAB_FILES)
        char exp_dir[EDITOR_PATH];
        struct editor_exp_item exp_items[EDITOR_EXP_MAX];
        int exp_count, exp_sel, exp_hover;
        struct ui_scroll exp_scroll;
        int exp_rx, exp_ry, exp_rw, exp_rh;
        int exp_btn_up[4], exp_btn_ref[4];
        p64 exp_click_at;
        int exp_click_row;
};

static struct
{
        struct window_row own;
        struct ui ui;
        struct editor_tab tabs[EDITOR_TABS];
        int tab, count;
        b32 dirty, focused;
        unsigned int ground;
        int width, height, shown;
        struct ui_findbar find;
        struct ui_view view;
        struct ui_rect find_box, text_box, status_box;
        int pill_box[4];
        bipolar picker;
        int picker_out;
        char picked[EDITOR_PATH];
        positive picked_used;
        struct ui_control chips[2]; // the kit controls the pill places: [0] the Text | Hex switch, [1] the Wrap chip, one array so one kit call routes a press
        b32 wrap_shown, mode_shown;
        b32 pill_down;
        char bar_text[256], status[160];
        struct ui_popup menu;
        int tab_menu_at;
        struct ui_confirm confirm;
        struct ui_drop drop;
        b32 leaving;
        string_address start_files[EDITOR_TABS];
        int start_count;
        // Shared unified docking workspace (ui_dock_ws in ui.c, backed by 3-ISA ASM ui_dock_* in ui.asm.c)
        struct ui_dock_ws dock;
        // Blank welcome screen buttons ([0]=New File, [1]=Open File, [2]=Terminal, [3]=Explorer)
        int blank_btn[4][4];
        // Unsaved changes close warning dialog
        struct {
                int open;           // 0=closed, 1=close tab, 2=close window
                int target_tab;
                b32 check_always;
                int box_save[4], box_discard[4], box_cancel[4], box_check[4];
        } close_dlg;
        b32 always_discard;
} editor;

static struct editor_tab address_to editor_now(void)
{
        return editor.count > 0 ? &editor.tabs[editor.tab >= 0 && editor.tab < editor.count ? editor.tab : 0] : null;
}

static fn editor_keys(void)
{
        if (editor.count > 0 && editor_now()->kind == UI_DOCK_TAB_EDITOR)
                ui_findbar_keys(&editor.find, &editor_now()->view, editor.focused);
        else
                editor.find.field.focused = editor.focused && editor.find.mode != UI_FINDBAR_CLOSED;
}

/* ---- persistent "always discard" preference ---- */

static fn editor_discard_pref_path(char out[EDITOR_PATH])
{
        const char address_to home = (const char address_to)getenv((string_address) "HOME");
        if (home && home[0] == '/')
                string_join((p8 *)out, EDITOR_PATH, (string_address)home, "/.editor_always_discard", "");
        else
                string_copy_bounded((p8 *)out, (string_address) "/root/.editor_always_discard", EDITOR_PATH);
}

static b32 editor_discard_pref_load(void)
{
        char path[EDITOR_PATH];
        p8 buf[8];
        editor_discard_pref_path(path);
        bipolar fd = system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_CLOEXEC);
        if (fd < 0)
                return false;
        bipolar got = system_call_3(syscall(read), (positive)fd, (positive)buf, sizeof(buf));
        system_close(fd);
        return got > 0 && buf[0] == '1';
}

static fn editor_discard_pref_save(void)
{
        char path[EDITOR_PATH];
        editor_discard_pref_path(path);
        bipolar fd = system_open_at_mode(AT_FDCWD, (string_address)path, FILE_WRITE | FILE_CREATE | FILE_TRUNCATE | O_CLOEXEC, 0600);
        if (fd >= 0)
        {
                (void)system_call_3(syscall(write), (positive)fd, (positive) "1\n", 2);
                system_close(fd);
        }
}

/* ---- dock workspace thin wrappers over shared ui_dock_ws ---- */

static fn editor_status_set(const char address_to text)
{
        string_copy_bounded((string_address)editor.status, (string_address)text, sizeof(editor.status));
}

static positive editor_dir_len(const char address_to path)
{
        string_address slash = string_last_of((string_address)path, '/');

        return slash ? (positive)(slash - (string_address)path) + 1 : 0;
}

static const char address_to editor_basename(const char address_to path)
{
        return path ? path + editor_dir_len(path) : null;
}

// SIGBUS handler for mapped files truncated underneath: maps anonymous zeros over the remainder.
static signal_action editor_bus_was;

static void editor_bus(int number, void address_to info, void address_to context)
{
        positive where = *(positive address_to)((p8 address_to)info + 16);

        (void)context;
        for (int at = 0; at <= editor.count && at < EDITOR_TABS; at++)
        {
                struct editor_tab address_to tab = &editor.tabs[at];

                if (tab->mapped && where - (positive)tab->bytes < tab->mapped)
                {
                        positive page = where & ~(positive)4095, past = ((positive)tab->bytes + tab->mapped + 4095) & ~(positive)4095;
                        long zeroed = (long)system_call_6(syscall(mmap), page, past - page, 1, 0x32, (positive)-1, 0);

                        // A refused remap leaves the access to fault again: the previous disposition goes back below, so that fault ends the process.
                        if (zeroed < 0 && zeroed > -4096)
                                break;
                        tab->changed_on_disk = true;
                        return;
                }
        }
        signal_action_change(number, &editor_bus_was, null);
}

static fn editor_bus_catch(void)
{
        static b32 caught;
        signal_action wanted;

        if (caught)
                return;
        memory_zero(&wanted, sizeof(wanted));
        wanted.handler = (signal_handler)(address_any)editor_bus;
        wanted.flags = SA_SIGINFO | SA_NODEFER;
        caught = signal_action_change(7, &wanted, &editor_bus_was) == 0;
}

// Pins path's parent directory via O_PATH so saves never follow a later directory swap.
static int editor_folder(const char address_to path, const error_stat address_to facts)
{
        char directory[EDITOR_PATH];
        positive slash = editor_dir_len(path);
        bipolar folder;
        error_stat there;

        if (!path[slash] || slash >= EDITOR_PATH || file_is_dot((string_address)(path + slash)))
                return -1;
        memory_copy(directory, slash ? path : ".", slash ? slash : 1);
        directory[slash ? slash : 1] = 0;
        if ((folder = system_open_at(AT_FDCWD, (string_address)directory, O_PATH | O_DIRECTORY | O_CLOEXEC)) < 0)
                return -1;
        if (facts && (fstatat((b32)folder, (string_address)path + slash, address_of there, AT_SYMLINK_NOFOLLOW) != 0 ||
                      there.st_dev != facts->st_dev || there.st_ino != facts->st_ino))
        {
                system_close(folder);
                return -1;
        }
        return (int)folder;
}

/* Shell children of closed or ended terminal tabs, until they have exited and been waited for. */
static bipolar address_to editor_reap;
static positive editor_reap_room, editor_reap_count;

static fn editor_reap_add(bipolar pid)
{
        if (pid > 0 && array_store_reserve(editor_reap, editor_reap_room, editor_reap_count, editor_reap_count + 1, 8))
                editor_reap[editor_reap_count++] = pid;
}

static fn editor_reap_children(void)
{
        positive kept = 0;

        for (positive at = 0; at < editor_reap_count; at++)
        {
                int status = 0;

                if (system_call_4(syscall(wait4), (positive)editor_reap[at], (positive)address_of status, 1, 0) == 0)
                        editor_reap[kept++] = editor_reap[at];
        }
        editor_reap_count = kept;
}

static fn editor_tab_release(struct editor_tab address_to tab, b32 close_view)
{
        if (tab->kind == UI_DOCK_TAB_TERMINAL)
        {
                if (tab->shell)
                {
                        bipolar child = terminal_slot_close(tab->shell, false);
                        if (child > 0)
                                editor_reap_add(child);
                        (void)system_call_2(syscall(munmap), (positive)tab->shell, tab->shell_mapped);
                }
                tab->shell = null, tab->shell_mapped = 0;
                return;
        }
        if (tab->kind == UI_DOCK_TAB_FILES)
                return;
        if (close_view)
                ui_text_close(&tab->view);
        if (tab->mapped)
                system_call_2(syscall(munmap), (positive)tab->bytes, tab->mapped);
        else if (tab->bytes)
                array_store_release(tab->bytes, tab->room, tab->length);
        if (tab->folder >= 0)
                system_close(tab->folder);
        tab->bytes = null, tab->mapped = tab->room = 0, tab->folder = -1;
}

static fn editor_tab_language(struct editor_tab address_to tab, const char address_to path, const p8 address_to bytes, positive length)
{
        tab->view.doc.language = doc_language_of(editor_basename(path), bytes, length < 256 ? length : 256);
        tab->view.comment = doc_languages[tab->view.doc.language].comment;
}

// Loads a regular file safely via O_PATH pinning (mmap >= 8 MiB, read up to 64 MiB).
static b32 editor_load(struct editor_tab address_to tab, string_address path)
{
        bipolar handle = system_open_at(AT_FDCWD, path, O_PATH | O_CLOEXEC), pinned, got;
        error_stat facts;
        char link[64], resolved[EDITOR_PATH];

        tab->bytes = null, tab->length = tab->mapped = 0;
        if (handle < 0)
        {
                string_copy_bounded((string_address)tab->path, path, EDITOR_PATH);
                if (handle == -2)
                {
                        char named[EDITOR_PATH];
                        long named_length = (long)system_call_4(syscall(readlinkat), (positive)AT_FDCWD, (positive)path, (positive)named, sizeof(named) - 1);
                        positive directory = editor_dir_len((const char address_to)path);

                        named[named_length > 0 ? named_length : 0] = 0;
                        if (string_length(path) >= EDITOR_PATH || named_length >= (long)sizeof(named) - 1 ||
                            (named_length > 0 && (named[0] == '/' ? named_length : (long)directory + named_length) >= EDITOR_PATH))
                                return editor_status_set(WORDS(editor_read_failed)), false;
                        if (named_length > 0 && named[0] == '/')
                                string_copy_bounded((string_address)tab->path, (string_address)named, EDITOR_PATH);
                        else if (named_length > 0 && directory + (positive)named_length < EDITOR_PATH)
                                memory_copy(tab->path + directory, named, (positive)named_length), tab->path[directory + (positive)named_length] = 0;
                        tab->mode = 0644, tab->owner = tab->group = (p32)-1;
                        tab->folder = editor_folder(tab->path, null);
                        return true;
                }
                return editor_status_set(WORDS(editor_read_failed)), false;
        }
        if (fstat((b32)handle, address_of facts) < 0 || (facts.st_mode & 0170000) != 0100000)
                return system_close(handle), editor_status_set(WORDS(editor_not_regular)), false;
        string_copy((string_address)link, (string_address) "/proc/self/fd/");
        link[14 + positive_into_string((string_address)link + 14, (positive)handle)] = 0;
        got = system_call_4(syscall(readlinkat), (positive)AT_FDCWD, (positive)link, (positive)resolved, sizeof(resolved) - 1);
        resolved[got > 0 ? got : 0] = 0;
        string_copy_bounded((string_address)tab->path, got > 0 ? (string_address)resolved : path, EDITOR_PATH);
        tab->size = (p64)facts.st_size, tab->mtime = (p64)facts.st_mtime, tab->mtime_nsec = (p64)facts.st_mtime_nsec;
        tab->mode = facts.st_mode & 07777, tab->owner = facts.st_uid, tab->group = facts.st_gid;
        tab->folder = got >= (bipolar)sizeof(resolved) - 1 ? -1 : editor_folder(tab->path, &facts);
        pinned = handle;
        handle = system_open_at(AT_FDCWD, (string_address)link, FILE_READ | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
        system_close(pinned);
        if (handle < 0)
                return editor_tab_release(tab, false), editor_status_set(WORDS(editor_read_failed)), false;
        if (facts.st_size >= EDITOR_MAP_FROM)
        {
                long mapped = (long)system_call_6(syscall(mmap), 0, (positive)facts.st_size, 1, 2, (positive)handle, 0);

                if (!(mapped < 0 && mapped > -4096))
                {
                        tab->bytes = (p8 address_to)mapped, tab->length = tab->mapped = (positive)facts.st_size;
                        editor_bus_catch();
                        system_close(handle);
                        return true;
                }
        }
        {
                b32 failed = (p64)facts.st_size > EDITOR_READ_MOST;

                while (!failed && tab->length < EDITOR_READ_MOST)
                {
                        if (!array_store_reserve(tab->bytes, tab->room, tab->length, tab->length + 65536, 65536) ||
                            (got = system_read_retry((positive)handle, tab->bytes + tab->length, tab->room - tab->length)) < 0)
                        {
                                failed = true;
                                break;
                        }
                        if (got == 0)
                                break;
                        tab->length += (positive)got;
                }
                system_close(handle);
                if (failed)
                        return editor_status_set(WORDS(editor_read_failed)), editor_tab_release(tab, false), false;
        }
        return true;
}

static struct ui_app editor_app;

static fn editor_title_sync(void)
{
        struct windows address_to table = editor.own.table;
        char title[WINDOWS_TITLE];
        const char address_to name;

        if (!table || !editor.count)
                return;
        name = editor_basename(editor.tabs[editor.tab].path);
        if (!name[0] && !doc_dirty(&editor.tabs[editor.tab].view.doc))
                string_copy_bounded((string_address)title, (string_address)language_of("Editor"), sizeof(title));
        else
        {
                positive at = 0;

                if (doc_dirty(&editor.tabs[editor.tab].view.doc))
                        at += string_copy_bounded((string_address)title, (string_address) "\xe2\x97\x8f ", sizeof(title));
                at += string_copy_bounded((string_address)title + at, (string_address)(name[0] ? name : WORDS(editor_untitled)), sizeof(title) - at);
                at += string_copy_bounded((string_address)title + at, (string_address) " \xe2\x80\x94 ", sizeof(title) - at);
                string_copy_bounded((string_address)title + at, (string_address)language_of("Editor"), sizeof(title) - at);
        }
        string_copy_bounded((string_address)table->title[editor.own.row], (string_address)title, WINDOWS_TITLE);
}

static fn editor_new_window(const char address_to path)
{
        string_address words[7];
        positive count = 0;

        words[count++] = (string_address) "/editor";
        if (editor_app.font)
                words[count++] = (string_address) "-f", words[count++] = editor_app.font;
        if (path && path[0])
                words[count++] = (string_address) "--", words[count++] = (string_address)path;
        words[count] = null;
        (void)ui_start_apart(words, count);
}

static b32 editor_ext_is(const char address_to name, const char address_to ext)
{
        positive nlen = string_length((string_address)name), elen = string_length((string_address)ext);

        return nlen > elen && name[nlen - elen - 1] == '.' && !memory_compare_ascii_case(name + nlen - elen, ext, elen);
}

static b32 editor_is_binary(const char address_to path, const p8 address_to bytes, positive length)
{
        static const char address_to const exts[] = {
            "bin", "o", "a", "so", "elf", "exe", "dll", "wasm", "png", "jpg", "jpeg", "gif", "webp", "bmp", "ico",
            "pdf", "zip", "gz", "xz", "zst", "bz2", "tar", "7z", "rar", "mp3", "mp4", "mkv", "webm", "ogg", "opus",
            "flac", "wav", "ttf", "otf", "woff", "woff2", "pyc", "class", "db", "sqlite", "img", "iso", "rom", "pak"};
        const char address_to base = path ? editor_basename(path) : null;
        positive probe = length < 8192 ? length : 8192;

        if (bytes && probe > 0)
        {
                if (memory_first_of((address_any)bytes, 0, probe))
                        return true;
                // Binary file magic headers (covers formats without a NUL in the first 8 KiB).
                if ((length >= 4 && !memory_compare(bytes, "\x7f" "ELF", 4)) ||
                    (length >= 4 && !memory_compare(bytes, "\x89PNG", 4)) ||
                    (length >= 3 && bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff) ||
                    (length >= 4 && !memory_compare(bytes, "GIF8", 4)) ||
                    (length >= 5 && !memory_compare(bytes, "%PDF-", 5)) ||
                    (length >= 4 && !memory_compare(bytes, "PK\x03\x04", 4)) ||
                    (length >= 2 && bytes[0] == 0x1f && bytes[1] == 0x8b) ||
                    (length >= 4 && bytes[0] == 0x28 && bytes[1] == 0xb5 && bytes[2] == 0x2f && bytes[3] == 0xfd) ||
                    (length >= 6 && !memory_compare(bytes, "\xfd" "7zXZ\0", 6)) ||
                    (length >= 3 && !memory_compare(bytes, "BZh", 3)) ||
                    (length >= 4 && !memory_compare(bytes, "OggS", 4)) ||
                    (length >= 4 && !memory_compare(bytes, "fLaC", 4)) ||
                    (length >= 4 && !memory_compare(bytes, "RIFF", 4)))
                        return true;
        }
        if (base && base[0])
        {
                for (positive i = 0; i < sizeof(exts) / sizeof(exts[0]); i++)
                        if (editor_ext_is(base, exts[i]))
                                return true;
        }
        if (bytes && length > 0)
        {
                positive check = length < 4096 ? length : 4096, bad = 0;

                for (positive i = 0; i < check; i++)
                {
                        p8 c = bytes[i];

                        if (c < 9 || (c >= 14 && c < 32 && c != 27))
                                bad++;
                }
                if (bad * 10 > check)
                        return true;
        }
        return false;
}

static b32 editor_open(string_address path)
{
        struct editor_tab address_to tab;

        if (editor.count == EDITOR_TABS)
        {
                language_format((char address_to)editor.status, sizeof(editor.status), WORDS(editor_tabs_full), (long)EDITOR_TABS);
                return false;
        }
        tab = &editor.tabs[editor.count];
        memory_zero(tab, sizeof(*tab));
        tab->folder = -1;
        if (path && !editor_load(tab, path))
                return false;
        if (!ui_text_open(&tab->view, UI_TEXT_CODE, tab->bytes ? tab->bytes : (const p8 address_to) "", tab->length, ui_text_keymap()))
                return editor_tab_release(tab, false), false;
        tab->view.own = &editor.own;
        tab->view.wrap = true;
        editor_tab_language(tab, (const char address_to)path, tab->bytes, tab->length);
        if (editor_is_binary((const char address_to)path, tab->bytes, tab->length))
                tab->view.hex = true;
        editor.tab = editor.count++;
        ui_dock_ws_add_tab(&editor.dock, editor.tab);
        editor_title_sync();
        return true;
}

static b32 editor_open_or_switch(string_address path)
{
        b32 replace_blank;

        if (!path || !path[0])
                return false;
        for (int at = 0; at < editor.count; at++)
                if (editor.tabs[at].path[0] && string_equals((string_address)editor.tabs[at].path, path))
                        return editor.tab = at, editor_keys(), editor_title_sync(), true;
        replace_blank = editor.count == 1 && !editor.tabs[0].path[0] && !doc_length(&editor.tabs[0].view.doc) && !doc_dirty(&editor.tabs[0].view.doc);
        if (!editor_open(path))
                return false;
        if (replace_blank && editor.count == 2)
        {
                ui_dock_ws_remove_tab(&editor.dock, 0, true);
                editor_tab_release(&editor.tabs[0], true);
                editor.tabs[0] = editor.tabs[1], editor.count = 1, editor.tab = 0;
                ui_dock_ws_focus_tab(&editor.dock, 0);
                editor_keys(), editor_title_sync();
        }
        return true;
}

// Atomic save beside the original in its pinned directory, preserving owner/mode/BOM.
static b32 editor_save(struct editor_tab address_to tab)
{
        char temporary[EDITOR_PATH + 32];
        positive length = string_length((string_address)tab->path), at = 0, slash = editor_dir_len(tab->path);
        bipolar handle;
        error_stat facts, made;
        static p8 chunk[65536];
        unsigned int mode = tab->mode;
        b32 ok = true;

        if (!length)
                return editor_status_set(WORDS(editor_no_file_name)), false;
        string_copy((string_address)temporary, (string_address) ".");
        string_copy_bounded((string_address)temporary + 1, (string_address)tab->path + slash, EDITOR_PATH - 1);
        string_copy((string_address)temporary + string_length((string_address)temporary), (string_address) ".editing");
        handle = tab->folder < 0 ? -1 : system_open_at_mode(tab->folder, (string_address)temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (handle < 0)
        {
                if (handle == -EEXIST)
                        language_format((char address_to)editor.status, sizeof(editor.status), WORDS(editor_lock_stale), (const char address_to)temporary);
                else
                        editor_status_set(WORDS(editor_write_beside));
                return false;
        }
        if (tab->view.doc.bom)
        {
                system_write_result wrote = system_write_all_checked((b32)handle, "\xef\xbb\xbf", 3);
                ok &= wrote.error == 0 && wrote.bytes == 3;
        }
        while (ok && at < doc_length(&tab->view.doc))
        {
                positive got = doc_read(&tab->view.doc, at, chunk, sizeof(chunk));
                system_write_result wrote = system_write_all_checked((b32)handle, chunk, got);

                ok &= got > 0 && wrote.error == 0 && wrote.bytes == got;
                at += got;
        }
        if (fstat((b32)handle, address_of made) == 0 &&
            ((tab->owner != (p32)-1 && made.st_uid != tab->owner) || (tab->group != (p32)-1 && made.st_gid != tab->group)) &&
            system_call_3(syscall(fchown), (positive)handle, (positive)tab->owner, (positive)tab->group) != 0)
                mode &= ~06000u;
        ok &= system_call_2(syscall(fchmod), (positive)handle, (positive)mode) == 0;
        ok &= system_call_1(syscall(fsync), (positive)handle) == 0;
        ok &= fstat((b32)handle, address_of facts) == 0;
        system_close(handle);
        if (!ok || system_call_5(syscall(renameat2), (positive)tab->folder, (positive)temporary, (positive)tab->folder, (positive)tab->path + slash, 0) < 0)
        {
                system_call_3(syscall(unlinkat), (positive)tab->folder, (positive)temporary, 0);
                return editor_status_set(WORDS(editor_save_failed)), false;
        }
        tab->size = (p64)facts.st_size, tab->mtime = (p64)facts.st_mtime, tab->mtime_nsec = (p64)facts.st_mtime_nsec;
        doc_mark_saved(&tab->view.doc);
        tab->changed_on_disk = false;
        editor_status_set(WORDS(editor_saved));
        return true;
}

static fn editor_check_disk(struct editor_tab address_to tab)
{
        error_stat facts;
        bipolar res;

        if (!tab->path[0])
                return;
        res = tab->folder >= 0
                  ? (bipolar)system_call_4(syscall(newfstatat), (positive)tab->folder,
                                           (positive)(tab->path + editor_dir_len(tab->path)),
                                           (positive)address_of facts, AT_SYMLINK_NOFOLLOW)
                  : (bipolar)system_call_4(syscall(newfstatat), (positive)AT_FDCWD,
                                           (positive)tab->path, (positive)address_of facts, AT_SYMLINK_NOFOLLOW);
        if (res == 0)
        {
                if ((p64)facts.st_size != tab->size || (p64)facts.st_mtime != tab->mtime || (p64)facts.st_mtime_nsec != tab->mtime_nsec)
                        tab->changed_on_disk = true;
        }
        else if (res == -2 && (tab->size || tab->mtime))
                tab->changed_on_disk = true;
}

static fn editor_reload(void)
{
        struct editor_tab address_to tab = editor_now();
        char path[EDITOR_PATH];
        int at = editor.tab, count = editor.count;

        string_copy_bounded((string_address)path, (string_address)tab->path, EDITOR_PATH);
        editor_tab_release(tab, true);
        editor.count--;
        memory_copy(&editor.tabs[at], &editor.tabs[at + 1], (positive)(editor.count - at) * sizeof(editor.tabs[0]));
        if (!editor_open((string_address)path))
        {
                if (!editor.count)
                        editor_open(null);
                editor.tab = at < editor.count ? at : editor.count - 1;
                return;
        }
        if (editor.count == count && at + 1 < count)
        {
                struct editor_tab again = editor.tabs[count - 1];

                memory_copy(&editor.tabs[at + 1], &editor.tabs[at], (positive)(count - 1 - at) * sizeof(editor.tabs[0]));
                editor.tabs[at] = again, editor.tab = at;
        }
}

static b32 editor_confirm_check(p32 what, b32 guard, const char address_to msg);

static b32 editor_save_as(struct editor_tab address_to tab, const char address_to path)
{
        int folder, old_folder;
        char old_path[EDITOR_PATH];
        unsigned int old_mode;
        p32 old_owner, old_group;
        positive slash;
        error_stat existing;
        bipolar existed;

        if (!path || !path[0] || string_length((string_address)path) >= EDITOR_PATH)
                return editor_status_set(WORDS(editor_save_failed)), false;
        slash = editor_dir_len(path);
        if (!path[slash])
                return editor_status_set(WORDS(editor_save_failed)), false;
        if ((folder = editor_folder(path, null)) < 0)
                return editor_status_set(WORDS(editor_write_beside)), false;
        existed = (bipolar)system_call_4(syscall(newfstatat), (positive)folder, (positive)(path + slash),
                                         (positive)address_of existing, AT_SYMLINK_NOFOLLOW);
        if (existed == 0)
        {
                if ((existing.st_mode & 0170000) == 0040000)
                        return system_close(folder), editor_status_set(WORDS(editor_save_failed)), false;
                if (!editor_confirm_check(DOC_CMD_SAVE_AS, true,
                                          !(existing.st_mode & 0222) ? WORDS(editor_writes_over_readonly) : WORDS(editor_writes_over_changed)))
                        return system_close(folder), false;
        }
        old_folder = tab->folder;
        string_copy_bounded((string_address)old_path, (string_address)tab->path, EDITOR_PATH);
        old_mode = tab->mode, old_owner = tab->owner, old_group = tab->group;
        tab->folder = folder;
        string_copy_bounded((string_address)tab->path, (string_address)path, EDITOR_PATH);
        if (!tab->mode)
                tab->mode = 0644;
        tab->owner = tab->group = (p32)-1;
        if (!editor_save(tab))
        {
                system_close(folder);
                tab->folder = old_folder;
                string_copy_bounded((string_address)tab->path, (string_address)old_path, EDITOR_PATH);
                tab->mode = old_mode, tab->owner = old_owner, tab->group = old_group;
                return false;
        }
        if (old_folder >= 0)
                system_close(old_folder);
        editor_tab_language(tab, path, null, 0);
        editor_title_sync();
        return true;
}

static b32 editor_confirm_check(p32 what, b32 guard, const char address_to msg)
{
        char line[UI_CONFIRM_TEXT];

        if (ui_confirm_gate(&editor.confirm, what, guard, msg, line, sizeof(line)))
                return true;
        editor_status_set(line);
        return false;
}

static fn editor_close_tab_at(int at)
{
        if (at < 0 || at >= editor.count)
                return;
        ui_dock_ws_remove_tab(&editor.dock, at, true);
        editor_tab_release(&editor.tabs[at], true);
        editor.count--;
        memory_copy(&editor.tabs[at], &editor.tabs[at + 1], (positive)(editor.count - at) * sizeof(editor.tabs[0]));
        if (editor.tab > at)
                editor.tab--;
        if (editor.tab >= editor.count)
                editor.tab = editor.count - 1;
        if (editor.tab >= 0)
                ui_dock_ws_focus_tab(&editor.dock, editor.tab);
        editor_keys(), editor_title_sync();
}

static fn editor_close_tab(void)
{
        editor_close_tab_at(editor.tab);
}

static b32 editor_tab_dirty(int at)
{
        if (at < 0 || at >= editor.count || editor.tabs[at].kind != UI_DOCK_TAB_EDITOR)
                return false;
        return doc_dirty(&editor.tabs[at].view.doc);
}

static fn editor_close_tab_asked_at(int at)
{
        if (at < 0 || at >= editor.count)
                return;
        if (!editor_tab_dirty(at) || editor.always_discard)
        {
                editor_close_tab_at(at);
                return;
        }
        if (at != editor.tab)
                editor.tab = at, ui_dock_ws_focus_tab(&editor.dock, at), editor_keys(), editor_title_sync();
        editor.close_dlg.open = 1, editor.close_dlg.target_tab = at, editor.close_dlg.check_always = false;
        editor.dirty = true;
}

static fn editor_close_others(int keep)
{
        if (keep < 0 || keep >= editor.count)
                return;
        editor.tab = keep;
        for (int at = editor.count - 1; at >= 0; at--)
                if (at != editor.tab && !editor_tab_dirty(at))
                        editor_close_tab_at(at);
        editor_title_sync();
}

static fn editor_open_path_bar(int mode, b32 include_file)
{
        const char address_to path = editor.count > 0 ? editor_now()->path : "", address_to home;
        char seed[EDITOR_PATH] = {0};

        if (path[0])
        {
                positive n = include_file ? string_length((string_address)path) : editor_dir_len(path);

                if (n && n < sizeof(seed))
                        memory_copy(seed, path, n), seed[n] = 0;
        }
        if (!seed[0] && (home = (const char address_to)getenv((string_address) "HOME")) && home[0])
        {
                positive n = string_copy_bounded((string_address)seed, (string_address)home, sizeof(seed) - 1);

                if (n > 0 && seed[n - 1] != '/' && n + 1 < sizeof(seed))
                        seed[n++] = '/', seed[n] = 0;
        }
        ui_findbar_open_path(&editor.own, &editor.find, editor.count > 0 ? &editor_now()->view : null, mode, seed, editor.focused);
}

static fn editor_save_asked(void)
{
        if (editor.count <= 0)
                return;
        struct editor_tab address_to tab = editor_now();

        if (!tab->path[0])
                return editor_open_path_bar(UI_FINDBAR_SAVE_AS, false);
        editor_check_disk(tab);
        if (editor_confirm_check(DOC_CMD_SAVE, tab->changed_on_disk || !(tab->mode & 0222),
                                 tab->changed_on_disk ? WORDS(editor_writes_over_changed) : WORDS(editor_writes_over_readonly)))
                editor_save(tab), editor_title_sync();
}

static void editor_closing(void)
{
        if (!editor.always_discard)
                for (int at = 0; at < editor.count; at++)
                        if (doc_dirty(&editor.tabs[at].view.doc))
                        {
                                editor.close_dlg.open = 2, editor.close_dlg.target_tab = at, editor.close_dlg.check_always = false;
                                editor.dirty = true;
                                return;
                        }
        editor.leaving = true;
}

static b32 editor_done(void)
{
        return editor.leaving;
}

static fn editor_said(int said, positive count)
{
        switch (said)
        {
        case UI_FINDBAR_SAID_CLEAR:       editor.status[0] = 0; break;
        case UI_FINDBAR_SAID_NO_MATCH:    editor_status_set(WORDS(editor_no_match)); break;
        case UI_FINDBAR_SAID_BAD_PATTERN: editor_status_set(WORDS(editor_pattern_bad)); break;
        case UI_FINDBAR_SAID_REPLACED:    language_format((char address_to)editor.status, sizeof(editor.status), WORDS(editor_replaced), (long)count); break;
        case UI_FINDBAR_SAID_USAGE:       editor_status_set(WORDS(editor_replace_usage)); break;
        case UI_FINDBAR_SAID_REFUSED:     editor_status_set(editor.find.field.refused); break;
        case UI_FINDBAR_SAID_OPEN:
        case UI_FINDBAR_SAID_SAVE_AS:
        {
                p8 path[EDITOR_PATH];
                if (ui_text_string(&editor.find.field, path, sizeof(path)) > 0)
                {
                        if (said == UI_FINDBAR_SAID_OPEN)
                                editor_open_or_switch((string_address)path);
                        else
                                editor_save_as(editor_now(), (const char address_to)path);
                }
                break;
        }
        }
}

static fn editor_bar(p32 command)
{
        positive count = 0;

        editor_said(ui_findbar_command(&editor.ui, &editor.own, &editor.find, &editor_now()->view, command, editor.focused, &count), count);
}

/* ---- context menus ---- */

enum
{
        EDITOR_MENU_FIND = 8,
        EDITOR_MENU_LINE,
        EDITOR_MENU_COMMENT,
        EDITOR_MENU_WRAP,
        EDITOR_MENU_HEX,
        EDITOR_MENU_OPEN,
        EDITOR_MENU_SAVE_AS,
        EDITOR_MENU_NEW_TAB,
        EDITOR_MENU_NEW_WINDOW,
        EDITOR_MENU_TAB_CLOSE,
        EDITOR_MENU_TAB_OTHERS,
        EDITOR_MENU_TAB_WINDOW,
        EDITOR_MENU_NEW_TERMINAL,
        EDITOR_MENU_NEW_EXPLORER,
};

static fn editor_command(p32 command);

static fn editor_menu_open(int x, int y)
{
        struct ui_popmenu address_to m = &editor.menu.menu;
        struct ui_text address_to view = &editor_now()->view;
        const struct ui_menu_spec specs[] = {
            {null, null, UI_MENU_SEPARATOR, 0, false},
            {WORDS(menu_find), "Ctrl+F", 0, EDITOR_MENU_FIND, false},
            {WORDS(menu_go_to_line), "Ctrl+G", 0, EDITOR_MENU_LINE, false},
            {WORDS(menu_toggle_comment), "Ctrl+/", 0, EDITOR_MENU_COMMENT, view->hex},
            {null, null, UI_MENU_SEPARATOR, 0, false},
            {WORDS(menu_word_wrap), "Alt+Z", UI_MENU_CHECK | (view->wrap ? UI_MENU_ON : 0), EDITOR_MENU_WRAP, view->hex},
            {WORDS(menu_hex_mode), "Ctrl+Shift+H", UI_MENU_CHECK | (view->hex ? UI_MENU_ON : 0), EDITOR_MENU_HEX, false},
            {null, null, UI_MENU_SEPARATOR, 0, false},
            {WORDS(menu_open_file), "Ctrl+O", 0, EDITOR_MENU_OPEN, false},
            {WORDS(menu_save_as), "Ctrl+Shift+S", 0, EDITOR_MENU_SAVE_AS, false},
            {WORDS(menu_new_tab), "Ctrl+N", 0, EDITOR_MENU_NEW_TAB, false},
            {WORDS(menu_new_window), "Ctrl+Shift+N", 0, EDITOR_MENU_NEW_WINDOW, false},
        };

        m->count = 0, editor.tab_menu_at = -1, editor.menu.field = view;
        ui_text_menu_items(m, view, false);
        ui_popmenu_build(m, specs, (int)(sizeof(specs) / sizeof(specs[0])));
        ui_popmenu_open(&editor.menu, &editor.own, &editor.ui, x, y, 0, 0, WINDOW_POPUP_POINT, false);
}

static fn editor_tab_menu_open(int at, int x, int y)
{
        const struct ui_menu_spec specs[] = {
            {WORDS(menu_close_tab), null, 0, EDITOR_MENU_TAB_CLOSE, false},
            {WORDS(menu_close_others), null, editor.count <= 1 ? UI_MENU_DISABLED : 0, EDITOR_MENU_TAB_OTHERS, false},
            {null, null, UI_MENU_SEPARATOR, 0, false},
            {"New File", "Ctrl+N", 0, EDITOR_MENU_NEW_TAB, false},
            {"New Terminal", "Ctrl+Shift+T", 0, EDITOR_MENU_NEW_TERMINAL, false},
            {"New File Explorer", "Ctrl+Shift+E", 0, EDITOR_MENU_NEW_EXPLORER, false},
            {null, null, UI_MENU_SEPARATOR, 0, false},
            {WORDS(menu_new_window), "Ctrl+Shift+N", 0, EDITOR_MENU_TAB_WINDOW, false},
        };

        editor.menu.menu.count = 0, editor.tab_menu_at = at, editor.menu.field = null;
        ui_popmenu_build(&editor.menu.menu, specs, (int)(sizeof(specs) / sizeof(specs[0])));
        ui_popmenu_open(&editor.menu, &editor.own, &editor.ui, x, y, 0, 0, WINDOW_POPUP_POINT, false);
}

static b32 editor_open_terminal(void);
static b32 editor_open_explorer(const char address_to dir);
static fn editor_term_adopt(void);
static fn editor_add_menu_open(int x, int y)
{
        const struct ui_menu_spec specs[] = {
            {"New File", "Ctrl+N", 0, EDITOR_MENU_NEW_TAB, false},
            {"New Terminal", "Ctrl+Shift+T", 0, EDITOR_MENU_NEW_TERMINAL, false},
            {"New File Explorer", "Ctrl+Shift+E", 0, EDITOR_MENU_NEW_EXPLORER, false},
        };
        editor.menu.menu.count = 0, editor.tab_menu_at = -1, editor.menu.field = null;
        ui_popmenu_build(&editor.menu.menu, specs, (int)(sizeof(specs) / sizeof(specs[0])));
        ui_popmenu_open(&editor.menu, &editor.own, &editor.ui, x, y, 0, 0, WINDOW_POPUP_POINT, false);
}

static fn editor_chose(int id)
{
        struct editor_tab address_to cur = editor_now();
        struct ui_text address_to view = cur && cur->kind == UI_DOCK_TAB_EDITOR ? &cur->view : null, address_to field = editor.menu.field;

        if (terminal_menu_id(id)) // the terminal tab's own menu, opened in the editor's popup
        {
                if (cur && cur->kind == UI_DOCK_TAB_TERMINAL && cur->shell)
                        editor_term_adopt(), terminal_host_chose(cur->shell, id);
                editor.dirty = true;
                return;
        }
        switch (id)
        {
        case EDITOR_MENU_FIND:       editor_bar(DOC_CMD_FIND); break;
        case EDITOR_MENU_LINE:       editor_bar(DOC_CMD_GOTO_LINE); break;
        case EDITOR_MENU_COMMENT:    ui_text_command(&editor.ui, view, DOC_CMD_COMMENT); break;
        case EDITOR_MENU_WRAP:       ui_text_command(&editor.ui, view, DOC_CMD_WRAP); break;
        case EDITOR_MENU_HEX:        ui_text_command(&editor.ui, view, DOC_CMD_HEX); break;
        case EDITOR_MENU_OPEN:       editor_command(DOC_CMD_OPEN); break;
        case EDITOR_MENU_SAVE_AS:    editor_command(DOC_CMD_SAVE_AS); break;
        case EDITOR_MENU_NEW_TAB:    editor_command(DOC_CMD_NEW); break;
        case EDITOR_MENU_NEW_WINDOW: editor_command(DOC_CMD_NEW_WINDOW); break;
        case EDITOR_MENU_TAB_CLOSE:  if (editor.tab_menu_at >= 0) editor_close_tab_asked_at(editor.tab_menu_at); break;
        case EDITOR_MENU_TAB_OTHERS: if (editor.tab_menu_at >= 0) editor_close_others(editor.tab_menu_at); break;
        case EDITOR_MENU_TAB_WINDOW: if (editor.tab_menu_at >= 0 && editor.tab_menu_at < editor.count) editor_new_window(editor.tabs[editor.tab_menu_at].path); break;
        case EDITOR_MENU_NEW_TERMINAL: editor_open_terminal(); break;
        case EDITOR_MENU_NEW_EXPLORER: editor_open_explorer(null); break;
        default:                     if (field == &editor.find.field || (view && field == view)) ui_text_menu_do(&editor.ui, field, id); break;
        }
        editor_title_sync();
        editor.dirty = true;
}

/* ---- tabs, status, layout, and draw ---- */

static const char address_to editor_tab_name(int at)
{
        if (at < 0 || at >= editor.count)
                return "";
        if (editor.tabs[at].kind == UI_DOCK_TAB_TERMINAL)
                return editor.tabs[at].shell ? terminal_slot_name(editor.tabs[at].shell) : "Terminal";
        if (editor.tabs[at].kind == UI_DOCK_TAB_FILES)
        {
                const char address_to base = editor_basename(editor.tabs[at].exp_dir);
                return base[0] ? base : "/";
        }
        const char address_to name = editor_basename(editor.tabs[at].path);

        return name[0] ? name : WORDS(editor_untitled);
}

static fn editor_show_tab(int at)
{
        if (at < 0 || at >= editor.count)
                return;
        editor.tab = at, ui_dock_ws_focus_tab(&editor.dock, at), editor_keys(), editor_title_sync(), editor.dirty = true;
}

static b32 editor_toggle(int cmd)
{
        ui_text_command(&editor.ui, &editor_now()->view, (p32)cmd);
        editor.dirty = true;
        return true;
}

static positive editor_status_put(char address_to text, positive room, positive at, const char address_to words)
{
        positive length = string_length((string_address)words);

        string_copy_bounded((string_address)text + at, (string_address)words, room - at);
        return at + length < room ? at + length : room - 1;
}

static fn editor_hex_word(char address_to out, p64 value)
{
        static const char hex[] = "0123456789ABCDEF";

        out[0] = '0', out[1] = 'x';
        for (int d = 7; d >= 0; d--)
                out[2 + (7 - d)] = hex[(value >> (d * 4)) & 15];
        out[10] = 0;
}

static fn editor_hex_status_text(char address_to text, positive room, struct ui_text address_to view)
{
        const struct doc_selection address_to sel = &view->doc.selections[view->doc.primary];
        positive selected = (positive)(doc_sel_end(sel) - doc_sel_start(sel)), at = 0;
        char off_s[16], len_s[16];

        editor_hex_word(off_s, sel->active);
        editor_hex_word(len_s, doc_length(&view->doc));
        at += language_format(text, room, WORDS(editor_hex_status), off_s, len_s);
        if (selected)
                at = editor_status_put(text, room, at, "  "),
                at += language_format(text + at, room - at, WORDS(editor_selected), (long)selected);
        // The pane the caret edits, when it is the ASCII one: the hex pane is what the switch beside the status already says.
        if (view->hex_ascii)
                at = editor_status_put(text, room, at, "    "), at = editor_status_put(text, room, at, "ASCII");
        text[at] = 0;
}

static positive editor_status_text(char address_to text, positive room, struct doc address_to doc)
{
        p64 caret = doc->selections[doc->primary].active, line = doc_line_of(doc, caret);
        positive at = 0, selected = 0;
        const char address_to parts[3] = {
            doc->bom ? WORDS(editor_encoding_bom) : "UTF-8",
            doc->eol == DOC_EOL_CRLF ? "CRLF" : doc->eol == DOC_EOL_CR ? "CR" : "LF",
            language_of(doc_languages[doc->language].name),
        };

        for (positive s = 0; s < doc->selection_count; s++)
                selected += doc_sel_end(&doc->selections[s]) - doc_sel_start(&doc->selections[s]);
        at += language_format(text, room, WORDS(editor_position), (long)(line + 1), (long)(doc_column(doc, caret) + 1));
        if (selected)
                at = editor_status_put(text, room, at, "  "),
                at += language_format(text + at, room - at, doc->selection_count > 1 ? WORDS(editor_selected_carets) : WORDS(editor_selected), (long)selected);
        for (int k = 0; k < 3; k++)
                at = editor_status_put(text, room, at, "    "), at = editor_status_put(text, room, at, parts[k]);
        at = editor_status_put(text, room, at, "    ");
        at += language_format(text + at, room - at, doc->insert_spaces ? WORDS(editor_indent_spaces) : WORDS(editor_indent_tab), (long)doc->tab_size);
        text[at] = 0;
        return at;
}

static fn editor_file_picker_open(void)
{
        if (editor.picker > 0)
                return;
        string_address words[6] = {(string_address) "/files", (string_address) "-pick", (string_address) "open", (string_address) "-title",
                                   (string_address)WORDS(editor_open_hint), null};
        editor.picked_used = 0, editor.picked[0] = 0;
        if (!ui_start_piped(words, 5, null, &editor.picker, &editor.picker_out))
                editor.picker = 0, editor.picker_out = -1;
}

static b32 editor_file_picker_poll(void)
{
        if (editor.picker <= 0 || editor.picker_out < 0)
                return false;
        p8 chunk[256];
        b32 done = false;
        for (int iter = 0; iter < 8; iter++)
        {
                bipolar n = system_call_3(syscall(read), (positive)editor.picker_out, (positive)chunk, sizeof(chunk));
                if (n > 0)
                {
                        for (bipolar i = 0; i < n; i++)
                                if (editor.picked_used + 1 < sizeof(editor.picked))
                                        editor.picked[editor.picked_used++] = (char)chunk[i];
                        editor.picked[editor.picked_used] = 0;
                }
                else
                {
                        if (n == 0 || (n < 0 && n != -11 && n != -4))
                                done = true;
                        break;
                }
        }
        if (!done)
                return false;
        system_close(editor.picker_out), editor.picker_out = -1;
        (void)system_call_4(syscall(wait4), (positive)editor.picker, 0, 1, 0);
        editor.picker = 0;
        positive len = 0;
        while (len < editor.picked_used && editor.picked[len] && editor.picked[len] != '\n')
                len++;
        editor.picked[len] = 0;
        if (len > 0 && editor.picked[0] == '/')
                return editor_open_or_switch((string_address)editor.picked), true;
        return false;
}

static fn editor_layout(void)
{
        struct editor_tab address_to tab = editor_now();

        if (tab && tab->kind == UI_DOCK_TAB_EDITOR)
        {
                if (tab->view.hex)
                        editor_hex_status_text(editor.bar_text, sizeof(editor.bar_text), &tab->view);
                else
                        editor_status_text(editor.bar_text, sizeof(editor.bar_text), &tab->view.doc);
        }
        else
                editor.bar_text[0] = 0;
        ui_view_begin(&editor.view, &editor.ui, editor.width, -editor.height);
        ui_host(&editor.find_box, .h = UI_FINDBAR_H, .hidden = editor.find.mode == UI_FINDBAR_CLOSED);
        ui_host(&editor.text_box, .grow = 1);
        ui_host(&editor.status_box, .h = 28, .hidden = editor.count <= 0);
        ui_view_end(&editor.view);
}

static const char address_to editor_mode_name(int at)
{
        return at ? WORDS(editor_mode_hex) : WORDS(editor_mode_text);
}

static b32 editor_mode_marked(int at)
{
        (void)at;
        return false;
}

static b32 editor_pill_in(const int r[4], int x, int y)
{
        return r[2] > 0 && r[3] > 0 && x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3];
}

// Dedicated full-width bottom status bar when tabs are active (never overlaps or renders under tabs).
static fn editor_pill_draw(struct ui address_to ui, struct editor_tab address_to tab)
{
        int bx = editor.status_box.x, by = editor.status_box.y, bw = editor.status_box.w, bh = editor.status_box.h;
        int pad_x = ui_dev(ui, 10), gap = ui_dev(ui, 8), chip_px = ui_dev(ui, 8), chip_h = ui_dev(ui, 20);
        int seg_pad = ui_dev(ui, 2), seg_h = chip_h + 2 * seg_pad;
        unsigned int bar_bg = ui_role(UI_SURFACE_CONTAINER) | 0xff000000u;
        unsigned int rim = ui_tone(ui_role(UI_OUTLINE_VARIANT) & 0xffffffu, 110);
        const char address_to wrap_lbl = WORDS(editor_wrap_on);
        const char address_to extra = tab && tab->kind == UI_DOCK_TAB_EDITOR && tab->changed_on_disk ? WORDS(editor_changed_on_disk)
                                      : editor.status[0] ? editor.status : null;
        struct ui_control address_to s = &editor.chips[0];

        memory_zero(editor.pill_box, sizeof(editor.pill_box));
        editor.wrap_shown = editor.mode_shown = false;
        if (bw <= 0 || bh <= 0)
                return;
        editor.pill_box[0] = bx, editor.pill_box[1] = by, editor.pill_box[2] = bw, editor.pill_box[3] = bh;
        ui_fill(ui, bx, by, bw, bh, bar_bg);
        ui_fill(ui, bx, by, bw, 1, rim);

        int baseline = ui_kit_baseline(ui, by + (bh - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2, UI_LABEL_MEDIUM);
        int right_x = bx + bw - pad_x;
        if (tab && tab->kind == UI_DOCK_TAB_EDITOR)
        {
                if (s->kind != UI_TABS)
                        s->kind = UI_TABS, s->variant = UI_TABS_COMPACT, ui_control_start(s);
                ui_tabs_fill(s, 2, tab->view.hex, editor_mode_name, editor_mode_marked);
                int seg_w = ui_dev(ui, ui_tabs_length(ui, s));
                int wrap_w = tab->view.hex ? 0 : ui_kit_measure(ui, (string_address)wrap_lbl, UI_LABEL_MEDIUM) + 2 * chip_px;
                if (right_x - seg_w > bx + pad_x)
                {
                        right_x -= seg_w;
                        int sy = by + (bh - seg_h) / 2;
                        s->x = right_x * 100 / ui->scale, s->y = sy * 100 / ui->scale;
                        s->w = ui_tabs_length(ui, s), s->h = seg_h * 100 / ui->scale;
                        editor.mode_shown = true;
                        ui_control_draw(ui, s);
                        right_x -= gap;
                }
                if (wrap_w > 0 && right_x - wrap_w > bx + pad_x)
                {
                        struct ui_control address_to c = &editor.chips[1];
                        right_x -= wrap_w;
                        if (c->kind != UI_BUTTON)
                                c->kind = UI_BUTTON, c->variant = UI_BUTTON_CHIP, ui_control_start(c);
                        int cy = by + (bh - chip_h) / 2;
                        c->label = wrap_lbl, c->on = tab->view.wrap;
                        c->x = right_x * 100 / ui->scale, c->y = cy * 100 / ui->scale;
                        c->w = wrap_w * 100 / ui->scale, c->h = 20;
                        editor.wrap_shown = true;
                        ui_control_draw(ui, c);
                        right_x -= gap;
                }
        }
        int cx = bx + pad_x, max_left = right_x - cx;
        if (extra && max_left > 16)
        {
                int ew = ui_kit_measure(ui, (string_address)extra, UI_LABEL_MEDIUM);
                if (ew <= max_left)
                {
                        unsigned int eink = ui_text_colour(ui, tab && tab->changed_on_disk ? UI_WARNING : UI_ON_SURFACE_VARIANT);
                        ui_kit_text(ui, cx, baseline, (string_address)extra, UI_LABEL_MEDIUM, eink, 0);
                        cx += ew + gap, max_left -= ew + gap;
                }
        }
        if (max_left > 16 && editor.bar_text[0])
        {
                char cut[256];
                string_address info = ui_fit(ui, (string_address)editor.bar_text, UI_LABEL_MEDIUM, max_left, cut, sizeof(cut));
                ui_kit_text(ui, cx, baseline, info, UI_LABEL_MEDIUM, ui_text_colour(ui, UI_ON_SURFACE_VARIANT), 0);
        }
}

static fn editor_pill_hover_clear(void)
{
        if (editor.chips[0].hover || editor.chips[1].hover)
                editor.chips[0].hover = editor.chips[1].hover = false, editor.dirty = true;
}

static b32 editor_pill_event(struct editor_tab address_to tab, const struct window_event address_to event)
{
        if (tab->view.sel.dragging || tab->view.gutter_drag || tab->view.drag.armed || tab->view.bar.held)
                return false;
        // The pill's kit controls are routed as one array: a press holds one control, and a second call's press would let it go.
        if (event->type == WINDOW_EVENT_MOTION)
        {
                if (event->a < -1000 || event->b < -1000)
                        return editor_pill_hover_clear(), false;
                if (editor.mode_shown)
                        ui_kit_pointer(&editor.ui, editor.chips, editor.wrap_shown ? 2 : 1, WINDOW_EVENT_MOTION, event->a, event->b, false, event->flags);
                if (editor_pill_in(editor.pill_box, event->a, event->b))
                        return editor.dirty = true, true;
                return false;
        }
        if (event->type == WINDOW_EVENT_BUTTON && (p32)event->a == UI_POINTER_LEFT)
        {
                // The kit reports a click on the release: the chip's or the switch's control, whichever it is, comes back from the press's call.
                struct ui_control address_to hit = editor.mode_shown
                                                       ? ui_kit_pointer(&editor.ui, editor.chips, editor.wrap_shown ? 2 : 1, WINDOW_EVENT_BUTTON,
                                                                        ui_kit.pointer_x, ui_kit.pointer_y, (event->flags & WINDOW_KEY_DOWN) != 0,
                                                                        event->flags)
                                                       : null;

                if (hit == &editor.chips[1])
                        return editor.pill_down = false, editor_toggle((int)DOC_CMD_WRAP);
                if (hit == &editor.chips[0])
                {
                        // The kit has set the item on the release: switch when it is not the mode already shown.
                        editor.pill_down = false;
                        if ((editor.chips[0].at == 1) != tab->view.hex)
                                editor_toggle((int)DOC_CMD_HEX);
                        return true;
                }
                if (event->flags & WINDOW_KEY_DOWN)
                {
                        if (!editor_pill_in(editor.pill_box, ui_kit.pointer_x, ui_kit.pointer_y))
                                return false;
                        editor.pill_down = true;
                        return true;
                }
                if (editor.pill_down)
                {
                        editor.pill_down = false;
                        return true;
                }
        }
        return false;
}

static fn editor_blank_draw(struct ui address_to ui)
{
        unsigned int surf = ui_role(UI_SURFACE) | 0xff000000u;
        unsigned int ink = ui_role(UI_ON_SURFACE) | 0xff000000u;
        unsigned int sub = ui_role(UI_ON_SURFACE_VARIANT) | 0xff000000u;
        unsigned int accent = ui_role(UI_ACCENT_BRIGHT) | 0xff000000u;
        unsigned int card = ui_role(UI_SURFACE_CONTAINER) | 0xff000000u;
        unsigned int rim = ui_tone(ui_role(UI_OUTLINE_VARIANT) & 0xffffffu, 140);
        int bx = editor.text_box.x, by = editor.text_box.y, bw = editor.text_box.w, bh = editor.text_box.h;
        int icon_sz = ui_dev(ui, 44), btn_w = ui_dev(ui, 136), btn_h = ui_dev(ui, 36), gap = ui_dev(ui, 14);
        int cx = bx + bw / 2, cy = by + bh / 2;

        ui_fill(ui, bx, by, bw, bh, surf);
        ui_icon(ui, UI_ICON_EDITOR, cx - icon_sz / 2, cy - ui_dev(ui, 74), icon_sz, 0, sub);
        const char address_to title = language_of("Editor");
        int tw = ui_kit_measure(ui, (string_address)title, UI_TITLE_MEDIUM);
        ui_kit_text(ui, cx - tw / 2, ui_kit_baseline(ui, cy - ui_dev(ui, 22), UI_TITLE_MEDIUM), (string_address)title, UI_TITLE_MEDIUM, ink, 0);

        const char address_to labels[4] = {"New File", "Open File", "Terminal", "Explorer"};
        int avail_w = bw - ui_dev(ui, 32), min_btn_w = ui_dev(ui, 96);
        for (int k = 0; k < 4; k++)
        {
                int need = ui_kit_measure(ui, (string_address)labels[k], UI_LABEL_MEDIUM) + ui_dev(ui, 24);
                if (need > min_btn_w)
                        min_btn_w = need;
        }
        int cols = 4 * min_btn_w + 3 * gap <= avail_w ? 4 : 2;
        int row_w = cols * btn_w + (cols - 1) * gap;
        if (row_w > avail_w)
        {
                btn_w = (avail_w - (cols - 1) * gap) / cols;
                if (btn_w < ui_dev(ui, 64))
                        btn_w = ui_dev(ui, 64);
                row_w = cols * btn_w + (cols - 1) * gap;
        }
        int x0 = cx - row_w / 2, y0 = cy + ui_dev(ui, 14);
        for (int k = 0; k < 4; k++)
        {
                int col = k % cols, row = k / cols;
                int px = x0 + col * (btn_w + gap), py = y0 + row * (btn_h + gap);
                editor.blank_btn[k][0] = px, editor.blank_btn[k][1] = py, editor.blank_btn[k][2] = btn_w, editor.blank_btn[k][3] = btn_h;
                struct ui_box box = ui_box_px(px, py, btn_w, btn_h, ui_dev(ui, UI_RADIUS) * 256);
                ui_kit_fill(ui, &box, k == 0 ? accent : card, null);
                if (k > 0)
                        ui_kit_ring(ui, &box, ui_q8(ui, 1), rim);
                char cut[64];
                string_address lbl = ui_fit(ui, (string_address)labels[k], UI_LABEL_MEDIUM, btn_w - ui_dev(ui, 12), cut, sizeof(cut));
                int lw = ui_kit_measure(ui, lbl, UI_LABEL_MEDIUM);
                int ty = py + (btn_h - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2;
                unsigned int tink = k == 0 ? (0xff000000u | window_contrast(accent & 0xffffffu)) : ink;
                ui_kit_text(ui, px + (btn_w - lw) / 2, ui_kit_baseline(ui, ty, UI_LABEL_MEDIUM), lbl, UI_LABEL_MEDIUM, tink, 0);
        }
}

static fn editor_close_dlg_draw(struct ui address_to ui)
{
        if (!editor.close_dlg.open)
                return;
        int w = editor.width, h = editor.height;
        struct ui_box scrim = {0, 0, w * 256, h * 256, 0, 0};
        ui_kit_fill(ui, &scrim, 0x80000000u, null);

        int dw = ui_dev(ui, 380), dh = ui_dev(ui, 184), pad = ui_dev(ui, 20);
        if (dw > w - ui_dev(ui, 32)) dw = w - ui_dev(ui, 32);
        int dx = (w - dw) / 2, dy = (h - dh) / 2;
        struct ui_box card = ui_box_px(dx, dy, dw, dh, ui_dev(ui, UI_RADIUS + 4) * 256);
        unsigned int ink = ui_role(UI_ON_SURFACE) | 0xff000000u;
        unsigned int sub = ui_role(UI_ON_SURFACE_VARIANT) | 0xff000000u;
        unsigned int accent = ui_role(UI_ACCENT_BRIGHT) | 0xff000000u;
        unsigned int surf = ui_role(UI_SURFACE_CONTAINER) | 0xff000000u;
        unsigned int rim = ui_tone(ui_role(UI_OUTLINE_VARIANT) & 0xffffffu, 160);
        ui_kit_fill(ui, &card, surf, null);
        ui_kit_ring(ui, &card, ui_q8(ui, 1), rim);

        ui_kit_text(ui, dx + pad, ui_kit_baseline(ui, dy + pad, UI_TITLE_MEDIUM), (string_address) "Unsaved changes", UI_TITLE_MEDIUM, ink, 0);
        const char address_to msg = editor.close_dlg.open == 2 ? "Save changes before closing Editor?" : "Save changes before closing this file?";
        ui_kit_text(ui, dx + pad, ui_kit_baseline(ui, dy + pad + ui_dev(ui, 28), UI_LABEL_MEDIUM), (string_address)msg, UI_LABEL_MEDIUM, sub, 0);

        // Checkbox: "Always discard and never show this warning"
        int chk_sz = ui_dev(ui, 16), chk_x = dx + pad, chk_y = dy + pad + ui_dev(ui, 62);
        ui_cell_check_draw(ui, chk_x, chk_y, chk_sz, editor.close_dlg.check_always, false, false, false, ink, ui_role(UI_OUTLINE_VARIANT));
        const char address_to chk_lbl = "Always discard and never show this warning";
        ui_kit_text(ui, chk_x + chk_sz + ui_dev(ui, 8), ui_kit_baseline(ui, chk_y - ui_dev(ui, 1), UI_LABEL_MEDIUM), (string_address)chk_lbl, UI_LABEL_MEDIUM, ink, 0);
        editor.close_dlg.box_check[0] = chk_x, editor.close_dlg.box_check[1] = chk_y - ui_dev(ui, 4);
        editor.close_dlg.box_check[2] = dw - 2 * pad, editor.close_dlg.box_check[3] = chk_sz + ui_dev(ui, 8);

        // Buttons: Cancel | Discard | Save
        int btn_h = ui_dev(ui, 32), btn_w = ui_dev(ui, 86), gap = ui_dev(ui, 10);
        int by = dy + dh - pad - btn_h, bx_save = dx + dw - pad - btn_w;
        int bx_disc = bx_save - btn_w - gap, bx_canc = bx_disc - btn_w - gap;
        int xs[3] = {bx_canc, bx_disc, bx_save};
        const char address_to bl[3] = {"Cancel", "Discard", "Save"};
        int *boxes[3] = {editor.close_dlg.box_cancel, editor.close_dlg.box_discard, editor.close_dlg.box_save};
        for (int k = 0; k < 3; k++)
        {
                boxes[k][0] = xs[k], boxes[k][1] = by, boxes[k][2] = btn_w, boxes[k][3] = btn_h;
                struct ui_box b = ui_box_px(xs[k], by, btn_w, btn_h, ui_dev(ui, UI_RADIUS) * 256);
                unsigned int bg = k == 2 ? accent : k == 1 ? (ui_role(UI_ERROR) | 0xff000000u) : (ui_role(UI_SURFACE) | 0xff000000u);
                unsigned int fg = k == 2 ? (0xff000000u | window_contrast(accent & 0xffffffu)) : k == 1 ? (ui_role(UI_ON_ERROR) | 0xff000000u) : ink;
                ui_kit_fill(ui, &b, bg, null);
                if (k == 0)
                        ui_kit_ring(ui, &b, ui_q8(ui, 1), rim);
                int lw = ui_kit_measure(ui, (string_address)bl[k], UI_LABEL_MEDIUM);
                int ty = by + (btn_h - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2;
                ui_kit_text(ui, xs[k] + (btn_w - lw) / 2, ui_kit_baseline(ui, ty, UI_LABEL_MEDIUM), (string_address)bl[k], UI_LABEL_MEDIUM, fg, 0);
        }
}

/* ---- docked Terminal tab (UI_DOCK_TAB_TERMINAL) & docked File Explorer tab (UI_DOCK_TAB_FILES) ---- */

/* A terminal tab is the terminal's own engine (term.c's cells, terminal.c's drawing and input) on a shell of its own, opened, drawn and
   driven as the terminal window's tabs are (terminal_host_*). */
static fn editor_term_adopt(void) { terminal_adopt(&editor.ui, &editor.own, &editor.menu, editor.focused); }

static b32 editor_open_terminal(void)
{
        positive bytes = (sizeof(struct terminal_tab_slot) + 4095) & ~4095ul;
        struct editor_tab address_to tab;
        long mapped;

        if (editor.count == EDITOR_TABS)
                return false;
        tab = &editor.tabs[editor.count];
        mapped = (long)system_call_6(syscall(mmap), 0, bytes, 3, 0x22, -1, 0);
        if (mapped < 0 && mapped > -4096)
                return false;
        editor_term_adopt();
        if (!terminal_host_open((struct terminal_tab_slot address_to)mapped))
                return (void)system_call_2(syscall(munmap), (positive)mapped, bytes), false;
        memory_zero(tab, sizeof(*tab));
        tab->kind = UI_DOCK_TAB_TERMINAL, tab->folder = -1;
        tab->shell = (struct terminal_tab_slot address_to)mapped, tab->shell_mapped = bytes;
        editor.tab = editor.count++;
        ui_dock_ws_add_tab(&editor.dock, editor.tab);
        terminal_front_reset();
        editor_keys(), editor_title_sync(), editor.dirty = true;
        return true;
}

static fn editor_term_draw(struct ui address_to ui, struct editor_tab address_to tab, int x, int y, int w, int h)
{
        if (!tab->shell)
                return;
        tab->pane[0] = x, tab->pane[1] = y, tab->pane[2] = w, tab->pane[3] = h;
        editor_term_adopt();
        terminal_host_paint(tab->shell, ui, x, y, w, h, tab == editor_now());
}

/* An event for the terminal tabs: a pointer's for the pane under the pointer (the front one while a drag begun in it lasts), the rest
   for the front tab, when it is a terminal. False when it is not theirs. */
static b32 editor_term_event(const struct window_event address_to event)
{
        struct editor_tab address_to front = editor_now();
        b32 front_term = front && front->kind == UI_DOCK_TAB_TERMINAL;
        int rect[4];
        int tid = ui_dock_ws_target(&editor.ui, &editor.dock, editor.text_box.x, editor.text_box.y, editor.text_box.w, editor.text_box.h, event,
                                    front_term && terminal_held(), editor.tab, rect);

        if (tid < 0 || tid >= editor.count || editor.tabs[tid].kind != UI_DOCK_TAB_TERMINAL || !editor.tabs[tid].shell)
                return front_term; // a terminal in front takes nothing else: the rest is the dock's
        editor_term_adopt();
        terminal_host_event(editor.tabs[tid].shell, event, rect, &editor.dirty);
        return true;
}

static fn editor_exp_load(struct editor_tab address_to tab, const char address_to dir)
{
        string_copy_bounded((p8 *)tab->exp_dir, (string_address)(dir && dir[0] ? dir : "/root"), sizeof(tab->exp_dir));
        tab->exp_count = 0, tab->exp_sel = 0, tab->exp_hover = -1;
        ui_scroll_set(&tab->exp_scroll, 0);
        if (!string_equals((string_address)tab->exp_dir, (string_address) "/"))
        {
                string_copy_bounded((p8 *)tab->exp_items[tab->exp_count].name, (string_address) "..", 128);
                tab->exp_items[tab->exp_count].is_dir = true, tab->exp_items[tab->exp_count].size = 0;
                tab->exp_count++;
        }
        bipolar fd = system_open_at(AT_FDCWD, (string_address)tab->exp_dir, FILE_READ | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0)
                return;
        p8 block[4096];
        bipolar got;
        while ((got = system_call_3(syscall(getdents64), (positive)fd, (positive)block, sizeof(block))) > 0)
        {
                for (bipolar at = 0; at < got && tab->exp_count < EDITOR_EXP_MAX;)
                {
                        const struct linux_dirent64 *rec = (const struct linux_dirent64 *)(block + at);
                        const char *nm = (const char *)rec->d_name;
                        at += rec->d_reclen ? rec->d_reclen : got;
                        if (nm[0] == '.')
                                continue;
                        b32 is_dir = rec->d_type == 4;
                        p64 fsz = 0;
                        error_stat st;
                        if (fstatat((b32)fd, (string_address)nm, address_of st, 0) == 0)
                        {
                                if (rec->d_type == 0)
                                        is_dir = (st.st_mode & 0170000u) == 0040000u;
                                fsz = (p64)st.st_size;
                        }
                        string_copy_bounded((p8 *)tab->exp_items[tab->exp_count].name, (string_address)nm, 128);
                        tab->exp_items[tab->exp_count].is_dir = is_dir, tab->exp_items[tab->exp_count].size = fsz;
                        tab->exp_count++;
                }
        }
        system_close(fd);
        // Sort folders first (keeping ".." at index 0)
        int start = (tab->exp_count > 0 && string_equals((string_address)tab->exp_items[0].name, (string_address) "..")) ? 1 : 0;
        for (int i = start; i < tab->exp_count; i++)
                for (int j = i + 1; j < tab->exp_count; j++)
                {
                        b32 swap = (!tab->exp_items[i].is_dir && tab->exp_items[j].is_dir) ||
                                   (tab->exp_items[i].is_dir == tab->exp_items[j].is_dir &&
                                    string_compare((string_address)tab->exp_items[i].name, (string_address)tab->exp_items[j].name) > 0);
                        if (swap)
                        {
                                struct editor_exp_item tmp = tab->exp_items[i];
                                tab->exp_items[i] = tab->exp_items[j], tab->exp_items[j] = tmp;
                        }
                }
}

static b32 editor_open_explorer(const char address_to dir)
{
        if (editor.count == EDITOR_TABS)
                return false;
        struct editor_tab address_to tab = &editor.tabs[editor.count];
        memory_zero(tab, sizeof(*tab));
        tab->kind = UI_DOCK_TAB_FILES, tab->folder = -1, tab->exp_click_row = -1, tab->exp_hover = -1;
        const char address_to home = (const char address_to)getenv((string_address) "HOME");
        editor_exp_load(tab, dir && dir[0] ? dir : (home && home[0] ? home : "/root"));
        editor.tab = editor.count++;
        ui_dock_ws_add_tab(&editor.dock, editor.tab);
        editor_keys(), editor_title_sync(), editor.dirty = true;
        return true;
}

static fn editor_exp_activate(struct editor_tab address_to tab, int row)
{
        if (row < 0 || row >= tab->exp_count)
                return;
        char next[EDITOR_PATH];
        const char address_to nm = tab->exp_items[row].name;
        if (string_equals((string_address)nm, (string_address) ".."))
        {
                positive len = string_length((string_address)tab->exp_dir);
                while (len > 1 && tab->exp_dir[len - 1] == '/') len--;
                while (len > 1 && tab->exp_dir[len - 1] != '/') len--;
                if (len > 1 && tab->exp_dir[len - 1] == '/') len--;
                memory_copy(next, tab->exp_dir, len), next[len] = 0;
                editor_exp_load(tab, next[0] ? next : "/");
                editor.dirty = true;
                return;
        }
        if (string_equals((string_address)tab->exp_dir, (string_address) "/"))
                string_join((p8 *)next, sizeof(next), (string_address) "/", (string_address)nm, "");
        else
                string_join((p8 *)next, sizeof(next), (string_address)tab->exp_dir, "/", (string_address)nm);
        if (tab->exp_items[row].is_dir)
                editor_exp_load(tab, next), editor.dirty = true;
        else
                editor_open_or_switch((string_address)next), editor.dirty = true;
}

static fn editor_exp_scroll_into_view(struct editor_tab address_to tab, int row_h)
{
        int top = tab->exp_sel * row_h, bot = top + row_h;
        if (top < tab->exp_scroll.scroll)
                ui_scroll_set(&tab->exp_scroll, top);
        else if (bot > tab->exp_scroll.scroll + tab->exp_scroll.view)
                ui_scroll_set(&tab->exp_scroll, bot - tab->exp_scroll.view);
}

static fn editor_exp_draw(struct ui address_to ui, struct editor_tab address_to tab, int x, int y, int w, int h)
{
        unsigned int bg = ui_role(UI_SURFACE) | 0xff000000u;
        unsigned int bar = ui_role(UI_SURFACE_CONTAINER) | 0xff000000u;
        unsigned int ink = ui_role(UI_ON_SURFACE) | 0xff000000u;
        unsigned int sub = ui_role(UI_ON_SURFACE_VARIANT) | 0xff000000u;
        unsigned int accent = ui_role(UI_ACCENT_BRIGHT) | 0xff000000u;
        unsigned int rim = ui_tone(ui_role(UI_OUTLINE_VARIANT) & 0xffffffu, 110);
        int pad = ui_dev(ui, 10), hdr_h = ui_dev(ui, 34), row_h = ui_dev(ui, 30), icon_sz = ui_dev(ui, 16);
        int btn_sz = ui_dev(ui, 24), sbw = ui_scroll_width(ui);
        tab->exp_rx = x, tab->exp_ry = y, tab->exp_rw = w, tab->exp_rh = h;
        ui_fill(ui, x, y, w, h, bg);
        ui_fill(ui, x, y, w, hdr_h, bar);

        // Header: Up button, Refresh button, path label
        int bx = x + ui_dev(ui, 6), by = y + (hdr_h - btn_sz) / 2;
        tab->exp_btn_up[0] = bx, tab->exp_btn_up[1] = by, tab->exp_btn_up[2] = btn_sz, tab->exp_btn_up[3] = btn_sz;
        ui_icon(ui, UI_ICON_UP, bx + (btn_sz - ui_dev(ui, 14)) / 2, by + (btn_sz - ui_dev(ui, 14)) / 2, ui_dev(ui, 14), 0, sub);
        bx += btn_sz + ui_dev(ui, 2);
        tab->exp_btn_ref[0] = bx, tab->exp_btn_ref[1] = by, tab->exp_btn_ref[2] = btn_sz, tab->exp_btn_ref[3] = btn_sz;
        ui_icon(ui, UI_ICON_REFRESH, bx + (btn_sz - ui_dev(ui, 14)) / 2, by + (btn_sz - ui_dev(ui, 14)) / 2, ui_dev(ui, 14), 0, sub);
        bx += btn_sz + ui_dev(ui, 6);

        char fitted[256];
        int path_w = x + w - pad - bx;
        if (path_w > 16)
        {
                string_address dpath = ui_fit(ui, (string_address)tab->exp_dir, UI_LABEL_MEDIUM, path_w, fitted, sizeof(fitted));
                ui_kit_text(ui, bx, ui_kit_baseline(ui, y + (hdr_h - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2, UI_LABEL_MEDIUM), dpath, UI_LABEL_MEDIUM, ink, 0);
        }
        ui_fill(ui, x, y + hdr_h - 1, w, 1, rim);

        // Real ui_scroll + overscroll stretch
        int list_y = y + hdr_h, list_h = h - hdr_h, list_w = w - sbw;
        if (list_h <= 0 || list_w <= 0)
                return;
        tab->exp_scroll.x = x + list_w, tab->exp_scroll.y = list_y, tab->exp_scroll.height = tab->exp_scroll.view = list_h;
        tab->exp_scroll.content = tab->exp_count * row_h + ui_dev(ui, 8);
        tab->exp_scroll.scale = ui->scale > 0 ? ui->scale : 100;
        ui_scroll_frame(ui, &tab->exp_scroll);
        ui_scroll_clamp(&tab->exp_scroll);

        int prev_top = ui->top, prev_bot = ui->bottom;
        ui->top = list_y > prev_top ? list_y : prev_top;
        ui->bottom = y + h < prev_bot ? y + h : prev_bot;

        int pad_top = ui_dev(ui, 4);
        int scroll_px = tab->exp_scroll.scroll;
        int first = (scroll_px - pad_top) / row_h;
        if (first < 0) first = 0;
        b32 show_size = list_w >= ui_dev(ui, 220);
        int size_col = show_size ? ui_dev(ui, 68) : 0;

        for (int i = first; i < tab->exp_count; i++)
        {
                int dy = list_y + pad_top + i * row_h - scroll_px;
                if (dy >= y + h) break;
                if (dy + row_h <= list_y) continue;
                if (i == tab->exp_sel)
                {
                        struct ui_box sel = ui_box_px(x + ui_dev(ui, 4), dy + ui_dev(ui, 1), list_w - ui_dev(ui, 8), row_h - ui_dev(ui, 2), ui_dev(ui, 6) * 256);
                        ui_kit_layer_fill(ui, &sel, accent & 0xffffffu, 42);
                }
                else if (i == tab->exp_hover)
                {
                        struct ui_box hov = ui_box_px(x + ui_dev(ui, 4), dy + ui_dev(ui, 1), list_w - ui_dev(ui, 8), row_h - ui_dev(ui, 2), ui_dev(ui, 6) * 256);
                        ui_kit_layer_fill(ui, &hov, ink & 0xffffffu, 18);
                }
                char ext[8];
                int fkind = tab->exp_items[i].is_dir ? UI_FILE_FOLDER : ui_file_kind(tab->exp_items[i].name, 0100644u);
                const char address_to fext = tab->exp_items[i].is_dir ? null : ui_file_extension(tab->exp_items[i].name, ext, sizeof(ext));
                ui_file_icon(ui, fkind, fext, x + pad, dy + (row_h - icon_sz) / 2, icon_sz, ink);
                int name_w = list_w - 2 * pad - icon_sz - ui_dev(ui, 8) - size_col;
                if (name_w > 8)
                {
                        string_address lbl = ui_fit(ui, (string_address)tab->exp_items[i].name, UI_LABEL_MEDIUM, name_w, fitted, sizeof(fitted));
                        ui_kit_text(ui, x + pad + icon_sz + ui_dev(ui, 8), ui_kit_baseline(ui, dy + (row_h - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2, UI_LABEL_MEDIUM),
                                    lbl, UI_LABEL_MEDIUM, ink, 0);
                }
                if (show_size && !tab->exp_items[i].is_dir)
                {
                        char sbuf[24];
                        ui_size_decimal(tab->exp_items[i].size, sbuf, sizeof(sbuf));
                        int sw = ui_kit_measure(ui, (string_address)sbuf, UI_LABEL_MEDIUM);
                        ui_kit_text(ui, x + list_w - pad - sw, ui_kit_baseline(ui, dy + (row_h - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2, UI_LABEL_MEDIUM),
                                    (string_address)sbuf, UI_LABEL_MEDIUM, sub, 0);
                }
        }
        ui_scroll_pull(ui, &tab->exp_scroll, ui_body_px(&tab->exp_scroll.body), x, list_y, list_w, list_h);
        ui_scroll_draw(ui, &tab->exp_scroll);
        ui->top = prev_top, ui->bottom = prev_bot;
}

static fn editor_exp_event(struct editor_tab address_to tab, const struct window_event address_to event)
{
        int hdr_h = ui_dev(&editor.ui, 34), row_h = ui_dev(&editor.ui, 30), sbw = ui_scroll_width(&editor.ui);
        if (event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_DOWN))
        {
                if (event->a == 103 && tab->exp_sel > 0) tab->exp_sel--, editor_exp_scroll_into_view(tab, row_h), editor.dirty = true;
                else if (event->a == 108 && tab->exp_sel + 1 < tab->exp_count) tab->exp_sel++, editor_exp_scroll_into_view(tab, row_h), editor.dirty = true;
                else if (event->a == 102) tab->exp_sel = 0, editor_exp_scroll_into_view(tab, row_h), editor.dirty = true;
                else if (event->a == 107 && tab->exp_count > 0) tab->exp_sel = tab->exp_count - 1, editor_exp_scroll_into_view(tab, row_h), editor.dirty = true;
                else if (event->a == 104) { tab->exp_sel = tab->exp_sel > 10 ? tab->exp_sel - 10 : 0; editor_exp_scroll_into_view(tab, row_h); editor.dirty = true; }
                else if (event->a == 109 && tab->exp_count > 0) { tab->exp_sel = tab->exp_sel + 10 < tab->exp_count ? tab->exp_sel + 10 : tab->exp_count - 1; editor_exp_scroll_into_view(tab, row_h); editor.dirty = true; }
                else if (event->a == 28 || event->a == 96) editor_exp_activate(tab, tab->exp_sel);
                else if (event->a == 14 && tab->exp_count > 0 && string_equals((string_address)tab->exp_items[0].name, (string_address) ".."))
                        editor_exp_activate(tab, 0);
                return;
        }
        if (event->type == WINDOW_EVENT_WHEEL)
        {
                if (ui_wheel_turn(&editor.ui, &tab->exp_scroll, event))
                        editor.dirty = true;
                return;
        }
        if (event->type == WINDOW_EVENT_MOTION || event->type == WINDOW_EVENT_BUTTON)
        {
                int px = event->type == WINDOW_EVENT_MOTION ? (int)event->a : ui_kit.pointer_x;
                int py = event->type == WINDOW_EVENT_MOTION ? (int)event->b : ui_kit.pointer_y;
                b32 down = (event->flags & WINDOW_KEY_DOWN) != 0;
                if (ui_scroll_bar(&editor.ui, &tab->exp_scroll, event->type, px, py, down))
                        return (void)(editor.dirty = true);
                if (event->type == WINDOW_EVENT_MOTION)
                {
                        int hov = -1;
                        if (px >= tab->exp_rx && px < tab->exp_rx + tab->exp_rw - sbw && py >= tab->exp_ry + hdr_h && py < tab->exp_ry + tab->exp_rh)
                        {
                                int r = (py - (tab->exp_ry + hdr_h + ui_dev(&editor.ui, 4)) + tab->exp_scroll.scroll) / row_h;
                                if (r >= 0 && r < tab->exp_count) hov = r;
                        }
                        if (editor_pill_in(tab->exp_btn_up, px, py) || editor_pill_in(tab->exp_btn_ref, px, py))
                                ui_kit_shape = WINDOW_POINTER_HAND;
                        if (hov != tab->exp_hover)
                                tab->exp_hover = hov, editor.dirty = true;
                        return;
                }
                if ((p32)event->a == UI_POINTER_LEFT && down)
                {
                        if (editor_pill_in(tab->exp_btn_up, px, py))
                        {
                                if (tab->exp_count > 0 && string_equals((string_address)tab->exp_items[0].name, (string_address) ".."))
                                        editor_exp_activate(tab, 0);
                                return;
                        }
                        if (editor_pill_in(tab->exp_btn_ref, px, py))
                        {
                                char cur[EDITOR_PATH];
                                string_copy_bounded((p8 *)cur, (string_address)tab->exp_dir, sizeof(cur));
                                editor_exp_load(tab, cur), editor.dirty = true;
                                return;
                        }
                        if (px >= tab->exp_rx && px < tab->exp_rx + tab->exp_rw - sbw && py >= tab->exp_ry + hdr_h && py < tab->exp_ry + tab->exp_rh)
                        {
                                int row = (py - (tab->exp_ry + hdr_h + ui_dev(&editor.ui, 4)) + tab->exp_scroll.scroll) / row_h;
                                if (row >= 0 && row < tab->exp_count)
                                {
                                        p64 now = (p64)ui_kit.now;
                                        b32 dbl = (row == tab->exp_click_row && now - tab->exp_click_at < (p64)ui_click_ns);
                                        tab->exp_sel = row, tab->exp_click_row = row, tab->exp_click_at = now;
                                        if (dbl) editor_exp_activate(tab, row);
                                        editor.dirty = true;
                                }
                        }
                }
        }
}

static unsigned int editor_tab_status(int tid)
{
        if (tid < 0 || tid >= editor.count)
                return UI_TAB_STATUS_NONE;
        if (editor.tabs[tid].kind == UI_DOCK_TAB_TERMINAL)
                return !editor.tabs[tid].shell || editor.tabs[tid].shell->gone ? UI_TAB_STATUS_ERROR : UI_TAB_STATUS_SUCCESS;
        if (editor.tabs[tid].kind == UI_DOCK_TAB_FILES)
                return UI_TAB_STATUS_NONE;
        if (editor.tabs[tid].changed_on_disk)
                return UI_TAB_STATUS_WARNING;
        if (editor_tab_dirty(tid))
                return UI_TAB_STATUS_DIRTY;
        if (editor.tabs[tid].view.hex)
                return UI_TAB_STATUS_INFO;
        return UI_TAB_STATUS_NONE;
}

static int editor_tab_kind_cb(int tid) { return tid >= 0 && tid < editor.count ? editor.tabs[tid].kind : UI_DOCK_TAB_EDITOR; }

static void editor_tab_icon_cb(struct ui address_to ui, int tid, int x, int y, int sz, unsigned int ink)
{
        if (tid < 0 || tid >= editor.count)
                return;
        if (editor.tabs[tid].kind == UI_DOCK_TAB_TERMINAL)
                return (void)ui_icon(ui, UI_ICON_TERMINAL, x, y, sz, 0, ink);
        if (editor.tabs[tid].kind == UI_DOCK_TAB_FILES)
                return (void)ui_file_icon(ui, UI_FILE_FOLDER, null, x, y, sz, ink);
        char ext[8];
        const char address_to nm = editor_tab_name(tid);
        int fkind = editor.tabs[tid].path[0] ? ui_file_kind(nm, 0100644u) : UI_FILE_TEXT;
        const char address_to fext = editor.tabs[tid].path[0] ? ui_file_extension(nm, ext, sizeof(ext)) : null;
        ui_file_icon(ui, fkind, fext, x, y, sz, ink);
}

static void editor_tab_draw_cb(struct ui address_to ui, int tid, int x, int y, int w, int h)
{
        if (tid < 0 || tid >= editor.count)
                return;
        if (editor.tabs[tid].kind == UI_DOCK_TAB_TERMINAL)
                return (void)editor_term_draw(ui, &editor.tabs[tid], x, y, w, h);
        if (editor.tabs[tid].kind == UI_DOCK_TAB_FILES)
                return (void)editor_exp_draw(ui, &editor.tabs[tid], x, y, w, h);
        ui_text_draw(ui, &editor.tabs[tid].view, x, y, w, h, ui_role(UI_SURFACE) & 0xffffffu);
}

static void editor_dock_focus_cb(int tid, int leaf)
{
        (void)leaf;
        if (tid >= 0 && tid < editor.count && tid != editor.tab)
                terminal_front_reset(); // a terminal's selection is its front tab's alone
        if (tid >= 0 && tid < editor.count)
                editor.tab = tid, editor_keys(), editor_title_sync(), editor.dirty = true;
}

static void editor_dock_close_cb(int tid) { editor_close_tab_asked_at(tid), editor.dirty = true; }

static void editor_dock_add_cb(int leaf, b32 menu_req, int px, int py)
{
        (void)leaf;
        if (menu_req)
                editor_add_menu_open(px, py);
        else if (px < 0) // Ctrl+Shift+T, no pointer: a terminal tab, as the menus name it (Ctrl+N opens a file)
                editor_open_terminal();
        else
                editor_open(null), editor_keys(), editor.dirty = true;
}

static void editor_dock_menu_cb(int tid, int px, int py) { editor_tab_menu_open(tid, px, py); }

static void editor_dock_tear_off_cb(int tid, int held_x, int held_y)
{
        if (tid < 0 || tid >= editor.count)
                return;
        if (editor.tabs[tid].kind == UI_DOCK_TAB_TERMINAL)
        {
                /* the shell goes on in a terminal window of its own, handed its far end and its screen (ui_start_handing), as a terminal
                   window's tab does; an ended one has nothing to hand */
                struct terminal_tab_slot address_to t = editor.tabs[tid].shell;
                bipolar screen;
                if (!t || t->gone || t->child <= 0 || (bipolar)t->master < 0)
                        return;
                editor_term_adopt();
                screen = terminal_host_screen(t);
                ui_start_held(held_x, held_y, editor.width, editor.height);
                if (ui_start_handing((bipolar)t->master, t->child, screen))
                {
                        system_close((bipolar)t->master), t->master = -1;
                        editor_reap_add(t->child), t->child = 0; // the shell runs on in the new window: not hung up, only waited for
                        editor_close_tab_at(tid);
                }
                if (screen >= 0)
                        system_close((b32)screen);
                return;
        }
        if (editor.tabs[tid].kind == UI_DOCK_TAB_FILES)
        {
                string_address argv[3] = {(string_address) "/files", (string_address)editor.tabs[tid].exp_dir, null};
                ui_start_held(held_x, held_y, editor.width, editor.height);
                ui_start_apart(argv, 2);
                if (editor.count > 1) editor_close_tab_at(tid);
                return;
        }
        ui_start_held(held_x, held_y, editor.width, editor.height); // the new window under the pointer, held as the tab was
        editor_new_window(editor.tabs[tid].path);
        ui_start_place[0] = 0;
        if (!editor_tab_dirty(tid) && editor.count > 1)
                editor_close_tab_at(tid);
}

static void editor_dock_dirty_cb(void) { editor.dirty = true; }

static struct ui_dock_ws_ops editor_dock_ops(void)
{
        return (struct ui_dock_ws_ops){
            .tab_count = editor.count,
            .tab_title = editor_tab_name,
            .tab_kind = editor_tab_kind_cb,
            .tab_status = editor_tab_status,
            .tab_icon = editor_tab_icon_cb,
            .tab_draw = editor_tab_draw_cb,
            .on_focus = editor_dock_focus_cb,
            .on_close = editor_dock_close_cb,
            .on_add = editor_dock_add_cb,
            .on_menu = editor_dock_menu_cb,
            .on_tear_off = editor_dock_tear_off_cb,
            .on_dirty = editor_dock_dirty_cb,
        };
}

static fn editor_grab_skip(struct ui address_to ui)
{
        if (!editor.own.table)
                return;
        int reach = 0;
        if (editor.count > 0 && editor.text_box.y == 0)
        {
                struct ui_dock_ws_ops ops = editor_dock_ops();
                reach = ui_dock_ws_reach(ui, &editor.dock, &ops, editor.text_box.w, editor.text_box.h);
                if (reach > 0)
                        reach += editor.text_box.x;
        }
        __atomic_store_n(&editor.own.table->grab_skip[editor.own.row], (unsigned int)(reach > 0 ? reach : 0), __ATOMIC_RELEASE);
}

static fn editor_dock_draw(struct ui address_to ui)
{
        struct ui_dock_ws_ops ops = editor_dock_ops();
        ui_dock_ws_draw(ui, &editor.dock, editor.text_box.x, editor.text_box.y, editor.text_box.w, editor.text_box.h, &ops);
}

static fn editor_draw(unsigned int address_to pixels)
{
        struct ui address_to ui = &editor.ui;
        struct editor_tab address_to tab = editor_now();

        ui_begin(ui, pixels, editor.own.stride, editor.width, editor.height);
        editor_layout();
        editor_grab_skip(ui);
        if (editor.find.mode != UI_FINDBAR_CLOSED)
        {
                const char address_to hints[6] = {"", WORDS(editor_find_hint), WORDS(editor_find_replace_hint),
                                                  WORDS(editor_line_hint), WORDS(editor_open_hint), WORDS(editor_save_as_hint)};
                ui_findbar_draw(ui, &editor.find, editor.find_box.y, editor.width,
                                editor.find.mode >= 0 && editor.find.mode < 6 ? hints[editor.find.mode] : "");
        }
        if (editor.count <= 0)
                editor_blank_draw(ui);
        else
        {
                editor_dock_draw(ui);
                editor_pill_draw(ui, tab);
                if (tab && tab->kind == UI_DOCK_TAB_EDITOR)
                        ui_text_overlay(ui, &tab->view);
        }
        ui_findbar_overlay(ui, &editor.find);
        editor_close_dlg_draw(ui);
}

/* ---- commands and events ---- */

static fn editor_command(p32 command)
{
        if (command == DOC_CMD_SAVE)
                editor_save_asked();
        else if (command == DOC_CMD_OPEN)
                editor_file_picker_open();
        else if (command == DOC_CMD_SAVE_AS)
                editor_open_path_bar(UI_FINDBAR_SAVE_AS, true);
        else if (editor.count > 0 && ui_findbar_is_command(command))
                editor_bar(command);
        else if (command == DOC_CMD_NEW)
                editor_open(null), editor_keys();
        else if (command == DOC_CMD_NEW_WINDOW)
                editor_new_window(null);
        else if (command == DOC_CMD_CLOSE)
                return; // Ctrl+W disabled: Ctrl+Shift+W closes a tab, in every dock (ui_dock_ws_key)
}

#ifndef UI_KEY_F5
#define UI_KEY_F5 63
#endif
#define EDITOR_RELOAD DOC_CMDS

static b32 editor_reload_key(const struct window_event address_to event)
{
        unsigned int flags = event->flags;
        return event->type == WINDOW_EVENT_KEY && !(flags & (WINDOW_KEY_ALT | WINDOW_KEY_SHIFT)) &&
               (((flags & WINDOW_KEY_CONTROL) && ui_key_letter(event) == 'r') || event->a == UI_KEY_F5);
}

static fn editor_close_dlg_confirm_discard(void)
{
        int mode = editor.close_dlg.open, victim = editor.close_dlg.target_tab;
        if (editor.close_dlg.check_always)
                editor.always_discard = true, editor_discard_pref_save();
        editor.close_dlg.open = 0;
        if (mode == 2)
                editor.leaving = true;
        else if (mode == 1)
                editor_close_tab_at(victim);
        editor.dirty = true;
}

static fn editor_close_dlg_confirm_save(void)
{
        int mode = editor.close_dlg.open, victim = editor.close_dlg.target_tab;
        editor.close_dlg.open = 0;
        if (mode == 1 && victim >= 0 && victim < editor.count)
        {
                editor.tab = victim;
                if (!editor.tabs[victim].path[0])
                        editor_open_path_bar(UI_FINDBAR_SAVE_AS, false);
                else if (editor_save(&editor.tabs[victim]))
                        editor_close_tab_at(victim);
        }
        else if (mode == 2)
        {
                b32 all_ok = true;
                for (int at = 0; at < editor.count; at++)
                        if (doc_dirty(&editor.tabs[at].view.doc))
                        {
                                if (!editor.tabs[at].path[0])
                                {
                                        editor.tab = at, ui_dock_ws_focus_tab(&editor.dock, at), editor_open_path_bar(UI_FINDBAR_SAVE_AS, false);
                                        all_ok = false;
                                        break;
                                }
                                if (!editor_save(&editor.tabs[at]))
                                        all_ok = false;
                        }
                if (all_ok)
                        editor.leaving = true;
        }
        editor.dirty = true;
}

static b32 editor_close_dlg_event(const struct window_event address_to event)
{
        if (!editor.close_dlg.open)
                return false;
        if (event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_DOWN))
        {
                if (event->a == UI_KEY_ESCAPE)
                        editor.close_dlg.open = 0, editor.dirty = true;
                else if (event->a == UI_KEY_ENTER || event->a == UI_KEY_ENTER_PAD)
                        editor_close_dlg_confirm_save();
                return true;
        }
        if (event->type == WINDOW_EVENT_MOTION)
        {
                int px = (int)event->a, py = (int)event->b;
                if (editor_pill_in(editor.close_dlg.box_check, px, py) || editor_pill_in(editor.close_dlg.box_cancel, px, py) ||
                    editor_pill_in(editor.close_dlg.box_discard, px, py) || editor_pill_in(editor.close_dlg.box_save, px, py))
                        ui_kit_shape = WINDOW_POINTER_HAND;
                return true;
        }
        if (event->type == WINDOW_EVENT_BUTTON && (p32)event->a == UI_POINTER_LEFT &&
            (event->flags & WINDOW_KEY_DOWN) && !(event->flags & WINDOW_KEY_CANCEL))
        {
                int px = ui_kit.pointer_x, py = ui_kit.pointer_y;
                if (editor_pill_in(editor.close_dlg.box_check, px, py))
                        editor.close_dlg.check_always = !editor.close_dlg.check_always, editor.dirty = true;
                else if (editor_pill_in(editor.close_dlg.box_cancel, px, py))
                        editor.close_dlg.open = 0, editor.dirty = true;
                else if (editor_pill_in(editor.close_dlg.box_discard, px, py))
                        editor_close_dlg_confirm_discard();
                else if (editor_pill_in(editor.close_dlg.box_save, px, py))
                        editor_close_dlg_confirm_save();
                return true;
        }
        return true;
}

static b32 editor_dock_event(const struct window_event address_to event)
{
        struct ui_dock_ws_ops ops = editor_dock_ops();
        if (ui_dock_ws_key(&editor.dock, event, &ops))
                return true;
        return ui_dock_ws_event(&editor.ui, &editor.dock, editor.text_box.x, editor.text_box.y, editor.text_box.w, editor.text_box.h,
                                editor.width, editor.height, event, &ops);
}

static b32 editor_event(const struct window_event address_to event)
{
        struct editor_tab address_to tab = editor_now();
        p32 asks;

        if (editor_close_dlg_event(event))
                return true;
        if ((event->flags & WINDOW_KEY_DOWN) &&
            (event->type == WINDOW_EVENT_BUTTON ||
             (event->type == WINDOW_EVENT_KEY && !ui_key_modifier(event->a) &&
              (editor_reload_key(event) ? EDITOR_RELOAD : ui_key_command(event)) != editor.confirm.what)))
                ui_confirm_drop(&editor.confirm);
        editor_layout();
        if (editor.count <= 0)
        {
                if (editor.find.mode != UI_FINDBAR_CLOSED)
                {
                        struct ui_findbar_said said = ui_findbar_event(&editor.ui, &editor.find, null, &editor.menu, &editor.own, event, editor.focused);
                        if (said.said) editor_said(said.said, said.count);
                        if (said.command) editor_command(said.command);
                        if (said.took || said.said || said.command) editor.dirty = true;
                        if (said.took) return true;
                }
                if (event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_DOWN))
                {
                        p32 cmd = ui_key_command(event);
                        if (cmd == DOC_CMD_NEW || cmd == DOC_CMD_OPEN || cmd == DOC_CMD_NEW_WINDOW)
                                return editor_command(cmd), editor.dirty = true, true;
                        if ((event->flags & (WINDOW_KEY_CONTROL | WINDOW_KEY_SHIFT)) == (WINDOW_KEY_CONTROL | WINDOW_KEY_SHIFT) && ui_key_letter(event) == 't')
                                return editor_dock_add_cb(-1, false, -1, -1), true; // a tab, as Ctrl+Shift+T opens one in every dock
                }
                if (event->type == WINDOW_EVENT_MOTION)
                {
                        for (int k = 0; k < 4; k++)
                                if (editor_pill_in(editor.blank_btn[k], (int)event->a, (int)event->b))
                                        ui_kit_shape = WINDOW_POINTER_HAND;
                        return true;
                }
                if (event->type == WINDOW_EVENT_BUTTON && (p32)event->a == UI_POINTER_LEFT && (event->flags & WINDOW_KEY_DOWN))
                {
                        if (editor_pill_in(editor.blank_btn[0], ui_kit.pointer_x, ui_kit.pointer_y))
                                return editor_open(null), editor_keys(), editor.dirty = true, true;
                        if (editor_pill_in(editor.blank_btn[1], ui_kit.pointer_x, ui_kit.pointer_y))
                                return editor_file_picker_open(), editor.dirty = true, true;
                        if (editor_pill_in(editor.blank_btn[2], ui_kit.pointer_x, ui_kit.pointer_y))
                                return editor_open_terminal(), true;
                        if (editor_pill_in(editor.blank_btn[3], ui_kit.pointer_x, ui_kit.pointer_y))
                                return editor_open_explorer(null), true;
                }
                return true;
        }
        if (event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_DOWN) &&
            (event->flags & (WINDOW_KEY_CONTROL | WINDOW_KEY_SHIFT)) == (WINDOW_KEY_CONTROL | WINDOW_KEY_SHIFT))
        {
                p32 ch = ui_key_letter(event);
                if (ch == 'e')
                        return editor_open_explorer(null), true;
        }
        if (editor_dock_event(event))
        {
                if (event->type == WINDOW_EVENT_MOTION)
                        editor_pill_hover_clear();
                return true;
        }
        if (editor_term_event(event))
        {
                if (event->type == WINDOW_EVENT_MOTION)
                        editor_pill_hover_clear();
                return true;
        }
        tab = editor_now();
        if (tab && tab->kind == UI_DOCK_TAB_FILES)
        {
                if (event->type == WINDOW_EVENT_MOTION)
                        editor_pill_hover_clear();
                return editor_exp_event(tab, event), true;
        }
        if (editor_pill_event(tab, event))
                return true;
        if (editor_reload_key(event) && (event->flags & WINDOW_KEY_DOWN) && tab->changed_on_disk)
        {
                if (editor_confirm_check(EDITOR_RELOAD, doc_dirty(&tab->view.doc), WORDS(editor_reload_unsaved)))
                        editor_reload();
                return editor.dirty = true;
        }
        {
                struct ui_findbar_said said = ui_findbar_event(&editor.ui, &editor.find, &tab->view, &editor.menu, &editor.own, event, editor.focused);

                if (said.said)
                        editor_said(said.said, said.count);
                if (said.command)
                        editor_command(said.command);
                if (said.took || said.said || said.command)
                        editor.dirty = true;
                if (said.took)
                        return true;
        }
        if (event->type == WINDOW_EVENT_DRAG && !tab->view.drag.live)
        {
                static const char address_to const uri_name[1] = {WINDOWS_CLIP_URIS};
                int what = ui_drop_event(&editor.drop, event);

                if (what == UI_DROP_OVER && ui_drop_pick(&editor.own, &editor.drop, uri_name, 1, WINDOWS_DRAG_COPY, WINDOWS_DRAG_COPY))
                        return true;
                if (what == UI_DROP_READY && editor.drop.nth == 0)
                {
                        p8 address_to bytes;
                        unsigned long length;
                        positive opened = 0;

                        if (ui_drop_read(&editor.own, &editor.drop, &bytes, &length))
                        {
                                p8 uri_path[EDITOR_PATH];
                                positive pos = 0;

                                while (ui_uri_next(bytes, length, &pos, uri_path, sizeof(uri_path)))
                                        opened += editor_open_or_switch((string_address)uri_path);
                                windows_clip_free(bytes, length);
                                editor.dirty = true;
                        }
                        ui_drop_done(&editor.own, &editor.drop, opened > 0);
                        return true;
                }
        }
        tab = editor_now();
        if (!tab)
                return true;
        editor_keys();
        asks = ui_text_event(&editor.ui, &tab->view, event, ui_kit.pointer_x, ui_kit.pointer_y);
        if (asks & UI_TEXT_COMMAND)
                editor_command(tab->view.command);
        if (asks & UI_TEXT_MENU)
                editor_menu_open(tab->view.menu_x, tab->view.menu_y);
        if ((asks & UI_TEXT_REFUSED) && tab->view.refused)
                editor_status_set(tab->view.refused);
        if (asks & UI_TEXT_CHANGED)
                editor_title_sync();
        if (asks)
                editor.dirty = true;
        return true;
}

static b32 editor_focus(b32 focused)
{
        editor.focused = focused;
        editor_keys();
        if (!focused)
        {
                ui_dock_ws_cancel(&editor.dock);
                editor.chips[0].hover = editor.chips[1].hover = false;
                for (int at = 0; at < editor.count; at++)
                        editor.tabs[at].exp_hover = -1;
        }
        if (focused)
                for (int at = 0; at < editor.count; at++)
                        editor_check_disk(&editor.tabs[at]);
        return editor.dirty = true;
}

static long editor_tick(long timeout, long address_to other)
{
        b32 redraw = false;

        (void)other;
        b32 has_term = false, anim = false;
        if (editor_file_picker_poll())
                redraw = true;
        if (editor.picker > 0)
                has_term = true;
        editor_reap_children();
        if (editor_reap_count > 0)
                has_term = true;
        for (int at = 0; at < editor.count; at++)
        {
                if (editor.tabs[at].kind == UI_DOCK_TAB_TERMINAL && editor.tabs[at].shell)
                {
                        struct terminal_tab_slot address_to t = editor.tabs[at].shell;
                        b32 on_show = ui_dock_ws_shown(&editor.dock, at);

                        editor_term_adopt();
                        if (!t->gone)
                        {
                                has_term = true;
                                if (terminal_slot_drain(t) && on_show)
                                        redraw = true;
                                if (t->gone) // the shell ended: its tab goes, as the terminal's own tabs do, its shell waited for
                                {
                                        if ((bipolar)t->master >= 0)
                                                system_close((bipolar)t->master), t->master = -1;
                                        if (t->child > 0)
                                                editor_reap_add(t->child), t->child = 0;
                                        editor_close_tab_at(at--);
                                        redraw = true;
                                        continue;
                                }
                        }
                        if (on_show && terminal_host_tick(t, editor.tabs[at].pane, &editor.tabs[at] == editor_now(), &timeout))
                                redraw = true;
                }
                else if (editor.tabs[at].kind == UI_DOCK_TAB_FILES && ui_body_going(&editor.tabs[at].exp_scroll.body))
                        anim = true, redraw = true;
        }
        if (editor.count > 0 && editor_now()->kind == UI_DOCK_TAB_EDITOR)
                timeout = ui_findbar_timeout(&editor.ui, &editor.find, &editor_now()->view, timeout, &redraw);
        else if (editor.find.mode != UI_FINDBAR_CLOSED)
                timeout = ui_findbar_timeout(&editor.ui, &editor.find, null, timeout, &redraw);
        if (anim && (timeout < 0 || timeout > 8000000l))
                timeout = 8000000l;
        else if (has_term && (timeout < 0 || timeout > 33000000l))
                timeout = 33000000l;
        if (redraw)
                editor.dirty = true;
        return timeout;
}

static fn editor_language(void)
{
        editor.status[0] = 0, editor_title_sync(), editor.dirty = true;
}

static int editor_start(void)
{
        struct windows address_to table = editor.own.table;
        int screen_x, screen_y, screen_w, screen_h;

        windows_output(table, 0, &screen_x, &screen_y, &screen_w, &screen_h);
        __atomic_store_n(&table->pinch_wanted[editor.own.row], 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&table->grab_skip[editor.own.row], 0u, __ATOMIC_RELEASE);
        editor.width = screen_w * 3 / 5, editor.height = screen_h * 3 / 4;
        ui_free(table, editor.own.row, editor.width, editor.height, 0);
        ui_scratch_fit(&editor.ui, (unsigned int)screen_w);
        ui_dock_ws_init(&editor.dock);
        editor.picker_out = -1;
        editor.always_discard = editor_discard_pref_load();
        for (int at = 0; at < editor.start_count; at++)
                if (!editor_open(editor.start_files[at]) && !editor.count)
                        break;
        editor.tab = editor.count > 0 ? 0 : -1, editor_title_sync(), editor.dirty = true;
        return -1;
}

static struct ui_app editor_app = {
    .own = &editor.own,
    .ui = &editor.ui,
    .missing = (string_address) "editor: no window: the compositor's desktop is not up\n",
    .title = (string_address) "Editor",
    .name = (string_address) "editor",
    .glass = 0,
    .nofont = (string_address) "editor: no font to draw with, pid ",
    .dirty = &editor.dirty,
    .focused = &editor.focused,
    .ground = &editor.ground,
    .open = editor_start,
    .language = editor_language,
    .event = editor_event,
    .focus = editor_focus,
    .tick = editor_tick,
    .popup = &editor.menu,
    .chose = editor_chose,
    .closing = editor_closing,
    .done = editor_done,
    .mono = true,
    .own_title = true,
    .width = &editor.width,
    .height = &editor.height,
    .shown = &editor.shown,
    .draw = editor_draw,
};

static b32 editor_main()
{
        b32 end_opts = false;

        editor.start_count = 0;
        for (positive at = 1, took; at < (positive)program_argument_count(); at += took ? took : 1)
        {
                string_address arg = program_argument(at);

                took = 0;
                if (!end_opts && string_equals(arg, (string_address) "--"))
                {
                        end_opts = true;
                        continue;
                }
                if (!end_opts && (took = ui_app_option(&editor_app, at)))
                        continue;
                if (editor.start_count < EDITOR_TABS)
                        editor.start_files[editor.start_count++] = arg;
        }
        return ui_app_run(&editor_app);
}

#endif // MOONWATER_CANVAS_EDITOR
