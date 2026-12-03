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

struct editor_tab
{
        struct ui_text view;
        char path[EDITOR_PATH];
        p8 address_to bytes;
        positive length, mapped, room;
        p64 size, mtime, mtime_nsec;
        unsigned int mode;
        p32 owner, group;
        int folder;
        b32 changed_on_disk;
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
        struct ui_control strip;
        struct ui_view view;
        struct ui_rect find_box, text_box;
        int pill_box[4];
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
        // Docking / multi-pane split tree (backed by pure-ASM ui_dock_* in ui.asm.c)
        struct ui_dock_node dock[UI_DOCK_MAX_NODES];
        ui_i32 dock_rects[UI_DOCK_MAX_NODES * 4];
        int dock_root, dock_active_leaf;
        int dock_split_drag;
        int dock_drag_node, dock_drag_tab, dock_drag_x0, dock_drag_y0;
        b32 dock_dragging, dock_tear_off;
        int dock_drop_node, dock_drop_zone, dock_drop_idx;
        int dock_hover_node, dock_hover_tab, dock_hover_close, dock_hover_add;
        unsigned char dock_tab_flags; // optional opt-out (UI_TAB_NO_REORDER / UI_TAB_NO_TEAR_OFF / UI_TAB_NO_DOCK); 0 = all enabled by default
        // Blank welcome screen buttons ([0] = New File, [1] = Open File)
        int blank_btn[2][4];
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
        if (editor.count > 0)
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

/* ---- dock tree helpers (ui_dock_layout / ui_dock_hit / ui_dock_zone_of / ui_dock_resize) ---- */

static fn editor_dock_init(void)
{
        for (int i = 0; i < UI_DOCK_MAX_NODES; i++)
                editor.dock[i].kind = UI_DOCK_FREE;
        editor.dock_root = -1, editor.dock_active_leaf = -1;
        editor.dock_split_drag = -1, editor.dock_drag_node = -1, editor.dock_drag_tab = -1;
        editor.dock_dragging = false, editor.dock_tear_off = false, editor.dock_drop_node = -1, editor.dock_drop_zone = -1, editor.dock_drop_idx = -1;
        editor.dock_hover_node = -1, editor.dock_hover_tab = -1, editor.dock_hover_close = 0, editor.dock_hover_add = -1;
}

static int editor_dock_alloc(void)
{
        for (int i = 0; i < UI_DOCK_MAX_NODES; i++)
                if (editor.dock[i].kind == UI_DOCK_FREE)
                {
                        memory_zero(&editor.dock[i], sizeof(editor.dock[i]));
                        return i;
                }
        return -1;
}

static int editor_dock_find_parent(int target)
{
        for (int i = 0; i < UI_DOCK_MAX_NODES; i++)
                if (editor.dock[i].kind == UI_DOCK_SPLIT &&
                    ((int)editor.dock[i].child[0] == target || (int)editor.dock[i].child[1] == target))
                        return i;
        return -1;
}

static int editor_dock_first_leaf(void)
{
        for (int i = 0; i < UI_DOCK_MAX_NODES; i++)
                if (editor.dock[i].kind == UI_DOCK_TABS && editor.dock[i].ntabs > 0)
                        return i;
        return -1;
}

static fn editor_dock_add_tab(int tab_idx)
{
        int leaf = editor.dock_active_leaf;
        if (leaf < 0 || leaf >= UI_DOCK_MAX_NODES || editor.dock[leaf].kind != UI_DOCK_TABS || editor.dock[leaf].ntabs >= UI_DOCK_MAX_TABS)
                leaf = editor_dock_first_leaf();
        if (leaf < 0 || editor.dock[leaf].ntabs >= UI_DOCK_MAX_TABS)
        {
                leaf = editor_dock_alloc();
                if (leaf < 0)
                        return;
                editor.dock[leaf].kind = UI_DOCK_TABS;
                if (editor.dock_root < 0)
                        editor.dock_root = leaf;
                else
                {
                        int sp = editor_dock_alloc();
                        if (sp >= 0)
                        {
                                editor.dock[sp].kind = UI_DOCK_SPLIT, editor.dock[sp].dir = UI_DOCK_H, editor.dock[sp].ratio = 5000;
                                editor.dock[sp].child[0] = (ui_u8)editor.dock_root, editor.dock[sp].child[1] = (ui_u8)leaf;
                                editor.dock_root = sp;
                        }
                }
        }
        struct ui_dock_node address_to n = &editor.dock[leaf];
        n->tabs[n->ntabs] = (ui_u8)tab_idx;
        n->active = n->ntabs++;
        editor.dock_active_leaf = leaf;
}

static fn editor_dock_remove_tab(int tab_idx, b32 shift_indices)
{
        for (int i = 0; i < UI_DOCK_MAX_NODES; i++)
        {
                if (editor.dock[i].kind != UI_DOCK_TABS)
                        continue;
                struct ui_dock_node address_to n = &editor.dock[i];
                for (int k = 0; k < (int)n->ntabs; k++)
                {
                        if ((int)n->tabs[k] == tab_idx)
                        {
                                for (int j = k; j + 1 < (int)n->ntabs; j++)
                                        n->tabs[j] = n->tabs[j + 1];
                                n->ntabs--;
                                if (n->active >= n->ntabs && n->ntabs > 0)
                                        n->active = (ui_u8)(n->ntabs - 1);
                                k--;
                        }
                        else if (shift_indices && (int)n->tabs[k] > tab_idx)
                                n->tabs[k]--;
                }
                if (n->ntabs == 0)
                {
                        int parent = editor_dock_find_parent(i);
                        n->kind = UI_DOCK_FREE;
                        if (parent >= 0)
                        {
                                int sib = (int)editor.dock[parent].child[0] == i ? (int)editor.dock[parent].child[1] : (int)editor.dock[parent].child[0];
                                int grand = editor_dock_find_parent(parent);
                                editor.dock[parent].kind = UI_DOCK_FREE;
                                if (grand >= 0)
                                {
                                        if ((int)editor.dock[grand].child[0] == parent)
                                                editor.dock[grand].child[0] = (ui_u8)sib;
                                        else
                                                editor.dock[grand].child[1] = (ui_u8)sib;
                                }
                                else
                                        editor.dock_root = sib;
                        }
                        else if (editor.dock_root == i)
                                editor.dock_root = -1;
                        if (editor.dock_active_leaf == i)
                                editor.dock_active_leaf = editor_dock_first_leaf();
                }
        }
}

static fn editor_dock_focus_tab(int tab_idx)
{
        for (int i = 0; i < UI_DOCK_MAX_NODES; i++)
                if (editor.dock[i].kind == UI_DOCK_TABS)
                        for (int k = 0; k < (int)editor.dock[i].ntabs; k++)
                                if ((int)editor.dock[i].tabs[k] == tab_idx)
                                {
                                        editor.dock[i].active = (ui_u8)k;
                                        editor.dock_active_leaf = i;
                                        return;
                                }
}

static fn editor_dock_reorder_tab(int leaf, int tab_idx, int dst_idx)
{
        if (leaf < 0 || leaf >= UI_DOCK_MAX_NODES || editor.dock[leaf].kind != UI_DOCK_TABS)
                return;
        struct ui_dock_node address_to n = &editor.dock[leaf];
        int src_idx = -1;
        for (int k = 0; k < (int)n->ntabs; k++)
                if ((int)n->tabs[k] == tab_idx) { src_idx = k; break; }
        if (src_idx < 0 || dst_idx < 0 || dst_idx >= (int)n->ntabs || src_idx == dst_idx)
                return;
        ui_u8 moved = n->tabs[src_idx];
        if (src_idx < dst_idx)
                for (int k = src_idx; k < dst_idx; k++) n->tabs[k] = n->tabs[k + 1];
        else
                for (int k = src_idx; k > dst_idx; k--) n->tabs[k] = n->tabs[k - 1];
        n->tabs[dst_idx] = moved;
        n->active = (ui_u8)dst_idx;
        editor.dock_active_leaf = leaf;
}

static fn editor_dock_move_tab(int src_node, int tab_idx, int dst_node, int zone)
{
        if (src_node < 0 || dst_node < 0 || src_node >= UI_DOCK_MAX_NODES || dst_node >= UI_DOCK_MAX_NODES)
                return;
        if (editor.dock[dst_node].kind != UI_DOCK_TABS)
                return;
        if (src_node == dst_node && (zone == UI_DOCK_CENTER || editor.dock[src_node].ntabs <= 1))
                return;
        // Remove from source without shifting global tab indices
        editor_dock_remove_tab(tab_idx, false);
        if (editor.dock[dst_node].kind != UI_DOCK_TABS)
        {
                editor_dock_add_tab(tab_idx);
                return;
        }
        if (zone == UI_DOCK_CENTER)
        {
                struct ui_dock_node address_to dn = &editor.dock[dst_node];
                if (dn->ntabs < UI_DOCK_MAX_TABS)
                {
                        dn->tabs[dn->ntabs] = (ui_u8)tab_idx;
                        dn->active = dn->ntabs++;
                        editor.dock_active_leaf = dst_node;
                        return;
                }
        }
        int new_leaf = editor_dock_alloc(), sp = editor_dock_alloc();
        if (new_leaf < 0 || sp < 0)
        {
                if (new_leaf >= 0) editor.dock[new_leaf].kind = UI_DOCK_FREE;
                if (sp >= 0) editor.dock[sp].kind = UI_DOCK_FREE;
                editor_dock_add_tab(tab_idx);
                return;
        }
        editor.dock[new_leaf].kind = UI_DOCK_TABS;
        editor.dock[new_leaf].tabs[0] = (ui_u8)tab_idx;
        editor.dock[new_leaf].ntabs = 1, editor.dock[new_leaf].active = 0;
        editor.dock[sp].kind = UI_DOCK_SPLIT;
        editor.dock[sp].dir = (zone == UI_DOCK_LEFT || zone == UI_DOCK_RIGHT) ? UI_DOCK_H : UI_DOCK_V;
        editor.dock[sp].ratio = 5000;
        b32 before = (zone == UI_DOCK_LEFT || zone == UI_DOCK_TOP);
        editor.dock[sp].child[0] = (ui_u8)(before ? new_leaf : dst_node);
        editor.dock[sp].child[1] = (ui_u8)(before ? dst_node : new_leaf);
        int parent = editor_dock_find_parent(dst_node);
        if (parent >= 0 && parent != sp)
        {
                if ((int)editor.dock[parent].child[0] == dst_node)
                        editor.dock[parent].child[0] = (ui_u8)sp;
                else
                        editor.dock[parent].child[1] = (ui_u8)sp;
        }
        else if (editor.dock_root == dst_node)
                editor.dock_root = sp;
        editor.dock_active_leaf = new_leaf;
}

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

                        system_call_6(syscall(mmap), page, past - page, 1, 0x32, (positive)-1, 0);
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

static fn editor_tab_release(struct editor_tab address_to tab, b32 close_view)
{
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

        if (nlen <= elen || name[nlen - elen - 1] != '.')
                return false;
        for (positive i = 0; i < elen; i++)
        {
                unsigned char a = (unsigned char)name[nlen - elen + i], b = (unsigned char)ext[i];

                if (a >= 'A' && a <= 'Z')
                        a = (unsigned char)(a + ('a' - 'A'));
                if (a != b)
                        return false;
        }
        return true;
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
        editor_dock_add_tab(editor.tab);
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
                editor_dock_remove_tab(0, true);
                editor_tab_release(&editor.tabs[0], true);
                editor.tabs[0] = editor.tabs[1], editor.count = 1, editor.tab = 0;
                editor_dock_focus_tab(0);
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
        editor_dock_remove_tab(at, true);
        editor_tab_release(&editor.tabs[at], true);
        editor.count--;
        memory_copy(&editor.tabs[at], &editor.tabs[at + 1], (positive)(editor.count - at) * sizeof(editor.tabs[0]));
        if (editor.tab > at)
                editor.tab--;
        if (editor.tab >= editor.count)
                editor.tab = editor.count - 1;
        if (editor.tab >= 0)
                editor_dock_focus_tab(editor.tab);
        editor_keys(), editor_title_sync();
}

static fn editor_close_tab(void)
{
        editor_close_tab_at(editor.tab);
}

static fn editor_close_tab_asked_at(int at)
{
        if (at < 0 || at >= editor.count)
                return;
        if (at != editor.tab)
                editor.tab = at, editor_dock_focus_tab(at), editor_keys(), editor_title_sync();
        if (!doc_dirty(&editor.tabs[at].view.doc) || editor.always_discard)
        {
                editor_close_tab_at(at);
                return;
        }
        editor.close_dlg.open = 1, editor.close_dlg.target_tab = at, editor.close_dlg.check_always = false;
        editor.dirty = true;
}

static fn editor_close_others(int keep)
{
        if (keep < 0 || keep >= editor.count)
                return;
        editor.tab = keep;
        for (int at = editor.count - 1; at >= 0; at--)
                if (at != editor.tab && !doc_dirty(&editor.tabs[at].view.doc))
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
            {WORDS(menu_new_window), "Ctrl+Shift+N", 0, EDITOR_MENU_TAB_WINDOW, false},
        };

        editor.menu.menu.count = 0, editor.tab_menu_at = at, editor.menu.field = null;
        ui_popmenu_build(&editor.menu.menu, specs, (int)(sizeof(specs) / sizeof(specs[0])));
        ui_popmenu_open(&editor.menu, &editor.own, &editor.ui, x, y, 0, 0, WINDOW_POPUP_POINT, false);
}

static fn editor_chose(int id)
{
        struct ui_text address_to view = &editor_now()->view, address_to field = editor.menu.field;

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
        default:                     if (field == &editor.find.field || field == view) ui_text_menu_do(&editor.ui, field, id); break;
        }
        editor_title_sync();
        editor.dirty = true;
}

/* ---- tabs, status, layout, and draw ---- */

static const char address_to editor_tab_name(int at)
{
        const char address_to name = editor_basename(editor.tabs[at].path);

        return name[0] ? name : WORDS(editor_untitled);
}

static b32 editor_tab_dirty(int at)
{
        return doc_dirty(&editor.tabs[at].view.doc);
}

static fn editor_show_tab(int at)
{
        if (at < 0 || at >= editor.count)
                return;
        editor.tab = at, editor_dock_focus_tab(at), editor_keys(), editor_title_sync(), editor.dirty = true;
}

static b32 editor_tabbed(int which)
{
        (void)which;
        if (editor.strip.add_clicked)
                editor.strip.add_clicked = false, editor_open(null), editor_keys(), editor.dirty = true;
        else if (editor.strip.close_item >= 0)
        {
                int victim = editor.strip.close_item;
                editor.strip.close_item = -1, editor_close_tab_asked_at(victim), editor.dirty = true;
        }
        else if (editor.strip.tab_right_click >= 0)
        {
                int target = editor.strip.tab_right_click;
                editor.strip.tab_right_click = -1, editor_tab_menu_open(target, ui_kit.pointer_x, ui_kit.pointer_y);
        }
        else if (editor.strip.at != editor.tab)
                editor_show_tab(editor.strip.at);
        return true;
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

static fn editor_layout(void)
{
        struct editor_tab address_to tab = editor_now();

        if (tab)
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

// Compact floating bottom-right status overlay pill (fully rounded, with Wrap toggle and fixed-width Text | Hex tab switcher).
static fn editor_pill_draw(struct ui address_to ui, struct editor_tab address_to tab)
{
        int pad_x = ui_dev(ui, 10), gap = ui_dev(ui, 6), chip_px = ui_dev(ui, 8), chip_h = ui_dev(ui, 20), ph = ui_dev(ui, 28);
        int seg_pad = ui_dev(ui, 2), seg_h = chip_h + 2 * seg_pad;
        // The switch is the pill's last item: the pill's pad at that end is the switch's inset above it, so its outer item's rounded end
        // is concentric with the pill's own end, not a pad's width short of it.
        int end_pad = (ph - seg_h) / 2;
        int margin_r = ui_dev(ui, UI_PAD), margin_b = ui_dev(ui, 10);
        int max_w = editor.text_box.w - 2 * margin_r;
        const char address_to wrap_lbl = WORDS(editor_wrap_on);
        const char address_to extra = tab->changed_on_disk ? WORDS(editor_changed_on_disk) : editor.status[0] ? editor.status : null;
        struct ui_control address_to s = &editor.chips[0];
        int seg_w;

        // The switch is the kit's: its items are measured by the kit (its label size and its padding), so the pill is as wide as the
        // kit draws the switch. The editor's own measure disagreed with the kit's, and the Hex item fell outside the pill.
        if (s->kind != UI_TABS)
                s->kind = UI_TABS, s->variant = UI_TABS_COMPACT, ui_control_start(s);
        ui_tabs_fill(s, 2, tab->view.hex, editor_mode_name, editor_mode_marked);
        seg_w = ui_dev(ui, ui_tabs_length(ui, s));
        int wrap_w = tab->view.hex ? 0 : ui_kit_measure(ui, (string_address)wrap_lbl, UI_LABEL_MEDIUM) + 2 * chip_px;
        int btns_w = seg_w + (wrap_w ? wrap_w + gap : 0);
        int extra_w = extra ? ui_kit_measure(ui, (string_address)extra, UI_LABEL_MEDIUM) : 0;
        char cut[256];
        string_address info = (string_address)editor.bar_text;
        int info_room, info_w, pw, px, py, cx, cy, sy, baseline;
        struct ui_box box;

        memory_zero(editor.pill_box, sizeof(editor.pill_box));
        editor.wrap_shown = editor.mode_shown = false;
        if (max_w < btns_w + pad_x + end_pad || editor.text_box.h < ph + 2 * margin_b)
                return;
        info_room = max_w - pad_x - end_pad - btns_w - gap - (extra_w ? extra_w + gap : 0);
        if (info_room < 0)
                extra = null, extra_w = 0, info_room = max_w - pad_x - end_pad - btns_w - gap;
        if (info_room > 0 && editor.bar_text[0])
                info = ui_fit(ui, info, UI_LABEL_MEDIUM, info_room, cut, sizeof(cut)), info_w = ui_kit_measure(ui, info, UI_LABEL_MEDIUM);
        else
                info = (string_address) "", info_w = 0;
        pw = pad_x + end_pad + btns_w + (info_w ? info_w + gap : 0) + (extra_w ? extra_w + gap : 0);
        if (pw > max_w)
                pw = max_w;
        px = ui_rtl() ? editor.text_box.x + margin_r : editor.text_box.x + editor.text_box.w - margin_r - pw;
        py = editor.text_box.y + editor.text_box.h - margin_b - ph;
        editor.pill_box[0] = px, editor.pill_box[1] = py, editor.pill_box[2] = pw, editor.pill_box[3] = ph;
        box = ui_box_px(px, py, pw, ph, ph * 128);
        ui_kit_fill(ui, &box, ui_tone(ui_role(UI_SURFACE_CONTAINER) & 0xffffffu, 236), null);
        ui_kit_ring(ui, &box, ui_q8(ui, 1), ui_tone(ui_role(UI_OUTLINE_VARIANT) & 0xffffffu, 110));
        baseline = ui_kit_baseline(ui, py + (ph - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2, UI_LABEL_MEDIUM);
        cx = px + pad_x;
        if (extra && extra_w > 0)
        {
                unsigned int eink = ui_text_colour(ui, tab->changed_on_disk ? UI_WARNING : UI_ON_SURFACE_VARIANT);
                ui_kit_text(ui, cx, baseline, (string_address)extra, UI_LABEL_MEDIUM, eink, 0);
                cx += extra_w + gap;
        }
        if (info_w > 0)
        {
                ui_kit_text(ui, cx, baseline, info, UI_LABEL_MEDIUM, ui_text_colour(ui, UI_ON_SURFACE_VARIANT), 0);
                cx += info_w + gap;
        }
        cy = py + (ph - chip_h) / 2;
        if (wrap_w > 0)
        {
                // The Wrap chip is the kit's UI_BUTTON_CHIP, placed by hand as osk.c places its keys: logical units, drawn on top.
                struct ui_control address_to c = &editor.chips[1];

                if (c->kind != UI_BUTTON)
                        c->kind = UI_BUTTON, c->variant = UI_BUTTON_CHIP, ui_control_start(c);
                c->label = wrap_lbl, c->on = tab->view.wrap;
                c->x = cx * 100 / ui->scale, c->y = cy * 100 / ui->scale, c->w = wrap_w * 100 / ui->scale, c->h = 20;
                editor.wrap_shown = true;
                ui_control_draw(ui, c);
                cx += wrap_w + gap;
        }
        // The Text | Hex switch is the kit's segmented tabs, placed by hand as the Wrap chip is.
        sy = py + (ph - seg_h) / 2;
        s->x = cx * 100 / ui->scale, s->y = sy * 100 / ui->scale, s->w = ui_tabs_length(ui, s), s->h = seg_h * 100 / ui->scale;
        editor.mode_shown = true;
        ui_control_draw(ui, s);
}

static b32 editor_pill_event(struct editor_tab address_to tab, const struct window_event address_to event)
{
        if (tab->view.sel.dragging || tab->view.gutter_drag || tab->view.drag.armed || tab->view.bar.held)
                return false;
        // The pill's kit controls are routed as one array: a press holds one control, and a second call's press would let it go.
        if (event->type == WINDOW_EVENT_MOTION)
        {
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

        int total_w = 2 * btn_w + gap, x0 = cx - total_w / 2, y0 = cy + ui_dev(ui, 14);
        const char address_to labels[2] = {"New File", "Open File"};
        for (int k = 0; k < 2; k++)
        {
                int px = x0 + k * (btn_w + gap);
                editor.blank_btn[k][0] = px, editor.blank_btn[k][1] = y0, editor.blank_btn[k][2] = btn_w, editor.blank_btn[k][3] = btn_h;
                struct ui_box box = ui_box_px(px, y0, btn_w, btn_h, ui_dev(ui, UI_RADIUS) * 256);
                ui_kit_fill(ui, &box, k == 0 ? accent : card, null);
                if (k == 1)
                        ui_kit_ring(ui, &box, ui_q8(ui, 1), rim);
                int lw = ui_kit_measure(ui, (string_address)labels[k], UI_LABEL_MEDIUM);
                int ty = y0 + (btn_h - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2;
                unsigned int tink = k == 0 ? (0xff000000u | window_contrast(accent & 0xffffffu)) : ink;
                ui_kit_text(ui, px + (btn_w - lw) / 2, ui_kit_baseline(ui, ty, UI_LABEL_MEDIUM), (string_address)labels[k], UI_LABEL_MEDIUM, tink, 0);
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
        struct ui_box cbox = ui_box_px(chk_x, chk_y, chk_sz, chk_sz, ui_dev(ui, 4) * 256);
        ui_kit_fill(ui, &cbox, editor.close_dlg.check_always ? accent : (ui_role(UI_SURFACE) | 0xff000000u), null);
        ui_kit_ring(ui, &cbox, ui_q8(ui, 1), editor.close_dlg.check_always ? accent : rim);
        if (editor.close_dlg.check_always)
                ui_icon(ui, UI_ICON_PLUS, chk_x + ui_dev(ui, 2), chk_y + ui_dev(ui, 2), chk_sz - ui_dev(ui, 4), 0, 0xffffffffu);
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
                unsigned int bg = k == 2 ? accent : k == 1 ? 0xffb42318u : (ui_role(UI_SURFACE) | 0xff000000u);
                unsigned int fg = k == 0 ? ink : 0xffffffffu;
                ui_kit_fill(ui, &b, bg, null);
                if (k == 0)
                        ui_kit_ring(ui, &b, ui_q8(ui, 1), rim);
                int lw = ui_kit_measure(ui, (string_address)bl[k], UI_LABEL_MEDIUM);
                int ty = by + (btn_h - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2;
                ui_kit_text(ui, xs[k] + (btn_w - lw) / 2, ui_kit_baseline(ui, ty, UI_LABEL_MEDIUM), (string_address)bl[k], UI_LABEL_MEDIUM, fg, 0);
        }
}

static unsigned int editor_tab_status(int tid)
{
        if (tid < 0 || tid >= editor.count)
                return UI_TAB_STATUS_NONE;
        if (editor.tabs[tid].changed_on_disk)
                return UI_TAB_STATUS_WARNING;
        if (editor_tab_dirty(tid))
                return UI_TAB_STATUS_DIRTY;
        if (editor.tabs[tid].view.hex)
                return UI_TAB_STATUS_INFO;
        return UI_TAB_STATUS_NONE;
}

static fn editor_dock_draw(struct ui address_to ui)
{
        int ax = editor.text_box.x, ay = editor.text_box.y, aw = editor.text_box.w, ah = editor.text_box.h;
        int tab_h = ui_dev(ui, 32), tab_w = ui_dev(ui, 168), gutter = ui_dev(ui, 4);
        unsigned int bar_bg = ui_role(UI_SURFACE_CONTAINER) | 0xff000000u;
        unsigned int surf = ui_role(UI_SURFACE) | 0xff000000u;
        unsigned int ink = ui_role(UI_ON_SURFACE) | 0xff000000u;
        unsigned int sub = ui_role(UI_ON_SURFACE_VARIANT) | 0xff000000u;
        unsigned int accent = ui_role(UI_ACCENT_BRIGHT) | 0xff000000u;
        unsigned int rim = ui_tone(ui_role(UI_OUTLINE_VARIANT) & 0xffffffu, 120);

        if (editor.dock_root < 0 || editor.dock_root >= UI_DOCK_MAX_NODES)
                return;
        ui_dock_layout(editor.dock, (ui_u32)editor.dock_root, aw, ah, gutter, editor.dock_rects);
        ui_fill(ui, ax, ay, aw, ah, bar_bg);

        for (int i = 0; i < UI_DOCK_MAX_NODES; i++)
        {
                const struct ui_dock_node address_to n = &editor.dock[i];
                if (n->kind != UI_DOCK_TABS || n->ntabs == 0)
                        continue;
                int rx = ax + editor.dock_rects[i * 4 + 0], ry = ay + editor.dock_rects[i * 4 + 1];
                int rw = editor.dock_rects[i * 4 + 2], rh = editor.dock_rects[i * 4 + 3];
                if (rw <= 0 || rh <= 0)
                        continue;

                // Tab bar background (leave top-right window controls clear when at top edge)
                int chrome_r = (ry == ay && rx + rw >= ax + aw - ui_dev(ui, 8)) ? ui_dev(ui, 108) : 0;
                int bar_right = rx + rw - chrome_r;
                ui_fill(ui, rx, ry, rw, tab_h, bar_bg);
                int cur_x = rx;
                for (int k = 0; k < (int)n->ntabs; k++)
                {
                        int tid = (int)n->tabs[k];
                        if (tid < 0 || tid >= editor.count)
                                continue;
                        b32 act = (k == (int)n->active);
                        b32 focused_tab = act && (i == editor.dock_active_leaf);
                        b32 hovered = (editor.dock_hover_node == i && editor.dock_hover_tab == k);
                        b32 close_hot = hovered && editor.dock_hover_close;
                        unsigned int status = editor_tab_status(tid);
                        int tw = tab_w;
                        if (cur_x + tw > bar_right)
                                break;
                        struct ui_box tbox = ui_box_px(cur_x, ry, tw, tab_h, 0);
                        if (act)
                                ui_fill(ui, cur_x, ry, tw, tab_h, surf);
                        else if (hovered)
                                ui_kit_layer_fill(ui, &tbox, ink & 0xffffffu, 18);
                        if (status != UI_TAB_STATUS_NONE)
                                ui_tab_status_tint(ui, &tbox, status, act);
                        if (focused_tab)
                                ui_fill(ui, cur_x, ry, tw, ui_dev(ui, 2), status != UI_TAB_STATUS_NONE ? (ui_tab_status_colour(status) | 0xff000000u) : accent);
                        if (!act && k + 1 < (int)n->ntabs && k + 1 != (int)n->active)
                                ui_fill(ui, cur_x + tw - 1, ry + ui_dev(ui, 7), 1, tab_h - ui_dev(ui, 14), rim);

                        // File-type icon on the left
                        int pad = ui_dev(ui, 8), icon_sz = ui_dev(ui, 14), close_pill = ui_dev(ui, 18), close_sz = ui_dev(ui, 10);
                        char ext[8], fitted[128];
                        const char address_to nm = editor_tab_name(tid);
                        int fkind = editor.tabs[tid].path[0] ? ui_file_kind(nm, 0100644u) : UI_FILE_TEXT;
                        const char address_to fext = editor.tabs[tid].path[0] ? ui_file_extension(nm, ext, sizeof(ext)) : null;
                        ui_file_icon(ui, fkind, fext, cur_x + pad, ry + (tab_h - icon_sz) / 2, icon_sz, act ? ink : sub);

                        // Tab label
                        int lbl_x = cur_x + pad + icon_sz + ui_dev(ui, 6);
                        int close_x = cur_x + tw - pad - close_pill;
                        int max_lbl = close_x - lbl_x - ui_dev(ui, 4);
                        string_address lbl = ui_fit(ui, (string_address)nm, UI_LABEL_MEDIUM, max_lbl > 8 ? max_lbl : 8, fitted, sizeof(fitted));
                        int ty = ry + (tab_h - ui_dev(ui, ui_types[UI_LABEL_MEDIUM].line)) / 2;
                        ui_kit_text(ui, lbl_x, ui_kit_baseline(ui, ty, UI_LABEL_MEDIUM), lbl, UI_LABEL_MEDIUM, act ? ink : sub, 0);

                        // Right slot: generic status dot (unsaved/warning/info) when not hovering close, or close 'X' with hover pill
                        int close_y = ry + (tab_h - close_pill) / 2;
                        if (close_hot)
                        {
                                struct ui_box cp = ui_box_px(close_x, close_y, close_pill, close_pill, (close_pill / 2) * 256);
                                ui_kit_layer_fill(ui, &cp, ink & 0xffffffu, 36);
                        }
                        if (status != UI_TAB_STATUS_NONE && !close_hot)
                        {
                                int dot = ui_px(ui, UI_DOT);
                                ui_kit_dot(ui, close_x + (close_pill - dot) / 2, ry + (tab_h - dot) / 2, ui_tab_status_colour(status) | 0xff000000u);
                        }
                        else if (close_hot || hovered || act)
                                ui_icon(ui, UI_ICON_REMOVE, close_x + (close_pill - close_sz) / 2, ry + (tab_h - close_sz) / 2, close_sz, 0, close_hot ? ink : sub);
                        cur_x += tw;
                }
                // '+' add tab button with hover pill
                if (cur_x + tab_h <= bar_right)
                {
                        int plus_sz = ui_dev(ui, 12), pill = ui_dev(ui, 22);
                        if (editor.dock_hover_add == i)
                        {
                                struct ui_box ap = ui_box_px(cur_x + (tab_h - pill) / 2, ry + (tab_h - pill) / 2, pill, pill, (pill / 2) * 256);
                                ui_kit_layer_fill(ui, &ap, ink & 0xffffffu, 28);
                        }
                        ui_icon(ui, UI_ICON_PLUS, cur_x + (tab_h - plus_sz) / 2, ry + (tab_h - plus_sz) / 2, plus_sz, 0, editor.dock_hover_add == i ? ink : sub);
                }
                ui_fill(ui, rx, ry + tab_h - 1, rw, 1, rim);

                // Active tab content inside this dock leaf
                int act_tid = (int)n->tabs[n->active < n->ntabs ? n->active : 0];
                if (act_tid >= 0 && act_tid < editor.count && rh > tab_h)
                        ui_text_draw(ui, &editor.tabs[act_tid].view, rx, ry + tab_h, rw, rh - tab_h, ui_role(UI_SURFACE) & 0xffffffu);
        }

        // Tab reorder insertion indicator, dock drop-zone preview, or tear-off new-window indicator while dragging a tab
        if (editor.dock_dragging && editor.dock_tear_off)
        {
                struct ui_box outer = ui_box_px(ax + ui_dev(ui, 4), ay + ui_dev(ui, 4), aw - ui_dev(ui, 8), ah - ui_dev(ui, 8), ui_dev(ui, UI_RADIUS) * 256);
                ui_kit_ring(ui, &outer, ui_q8(ui, 2), (accent & 0xffffffu) | 0xd0000000u);
        }
        else if (editor.dock_dragging && editor.dock_drop_node >= 0 && editor.dock_drop_node < UI_DOCK_MAX_NODES &&
                 editor.dock[editor.dock_drop_node].kind == UI_DOCK_TABS && editor.dock_drop_idx >= 0)
        {
                int rx = ax + editor.dock_rects[editor.dock_drop_node * 4 + 0], ry = ay + editor.dock_rects[editor.dock_drop_node * 4 + 1];
                int ix = rx + editor.dock_drop_idx * tab_w;
                ui_fill(ui, ix - ui_dev(ui, 1), ry + ui_dev(ui, 3), ui_dev(ui, 3), tab_h - ui_dev(ui, 6), accent);
        }
        else if (editor.dock_dragging && editor.dock_drop_node >= 0 && editor.dock_drop_node < UI_DOCK_MAX_NODES &&
            editor.dock[editor.dock_drop_node].kind == UI_DOCK_TABS)
        {
                int rx = ax + editor.dock_rects[editor.dock_drop_node * 4 + 0], ry = ay + editor.dock_rects[editor.dock_drop_node * 4 + 1] + tab_h;
                int rw = editor.dock_rects[editor.dock_drop_node * 4 + 2], rh = editor.dock_rects[editor.dock_drop_node * 4 + 3] - tab_h;
                int px = rx, py = ry, pw = rw, ph = rh;
                if (editor.dock_drop_zone == UI_DOCK_LEFT) pw = rw / 2;
                else if (editor.dock_drop_zone == UI_DOCK_RIGHT) px = rx + rw / 2, pw = rw - rw / 2;
                else if (editor.dock_drop_zone == UI_DOCK_TOP) ph = rh / 2;
                else if (editor.dock_drop_zone == UI_DOCK_BOTTOM) py = ry + rh / 2, ph = rh - rh / 2;
                if (pw > 0 && ph > 0)
                {
                        struct ui_box dz = ui_box_px(px, py, pw, ph, ui_dev(ui, UI_RADIUS) * 256);
                        ui_kit_fill(ui, &dz, (accent & 0xffffffu) | 0x38000000u, null);
                        ui_kit_ring(ui, &dz, ui_q8(ui, 2), (accent & 0xffffffu) | 0xd0000000u);
                }
        }
}

static fn editor_draw(unsigned int address_to pixels)
{
        struct ui address_to ui = &editor.ui;
        struct editor_tab address_to tab = editor_now();

        ui_begin(ui, pixels, editor.own.stride, editor.width, editor.height);
        editor_layout();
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
        else if (command == DOC_CMD_SAVE_AS || command == DOC_CMD_OPEN)
                editor_open_path_bar(command == DOC_CMD_SAVE_AS ? UI_FINDBAR_SAVE_AS : UI_FINDBAR_OPEN, command == DOC_CMD_SAVE_AS);
        else if (editor.count > 0 && ui_findbar_is_command(command))
                editor_bar(command);
        else if (command == DOC_CMD_NEW)
                editor_open(null), editor_keys();
        else if (command == DOC_CMD_NEW_WINDOW)
                editor_new_window(null);
        else if (command == DOC_CMD_CLOSE)
                return; // Ctrl+W disabled (use tab close button or context menu)
        else if (editor.count > 0 && (command == DOC_CMD_NEXT_TAB || command == DOC_CMD_PREVIOUS_TAB))
                editor_show_tab((editor.tab + (command == DOC_CMD_NEXT_TAB ? 1 : editor.count - 1)) % editor.count);
}

#define EDITOR_RELOAD DOC_CMDS

static b32 editor_reload_key(const struct window_event address_to event)
{
        return event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_CONTROL) && ((p32)event->b | 0x60) == 'r';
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
                                        editor.tab = at, editor_dock_focus_tab(at), editor_open_path_bar(UI_FINDBAR_SAVE_AS, false);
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
                if (event->a == 1) // Escape
                        editor.close_dlg.open = 0, editor.dirty = true;
                else if (event->a == 28 || event->a == 96) // Enter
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
        if (event->type == WINDOW_EVENT_BUTTON && (p32)event->a == UI_POINTER_LEFT && (event->flags & WINDOW_KEY_DOWN))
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
        if (editor.count <= 0 || editor.dock_root < 0)
                return false;
        int ax = editor.text_box.x, ay = editor.text_box.y, aw = editor.text_box.w, ah = editor.text_box.h;
        int tab_h = ui_dev(&editor.ui, 32), tab_w = ui_dev(&editor.ui, 168), gutter = ui_dev(&editor.ui, 4);
        ui_dock_layout(editor.dock, (ui_u32)editor.dock_root, aw, ah, gutter, editor.dock_rects);

        if (event->type == WINDOW_EVENT_MOTION)
        {
                int lx = event->a - ax, ly = event->b - ay;
                if (editor.dock_split_drag >= 0)
                {
                        ui_kit_shape = WINDOW_POINTER_RESIZE + (editor.dock[editor.dock_split_drag].dir == UI_DOCK_V ? 1u : 0u);
                        ui_dock_resize(editor.dock, editor.dock_rects, (ui_u32)editor.dock_split_drag,
                                       editor.dock[editor.dock_split_drag].dir == UI_DOCK_H ? lx : ly, 0, gutter, 1500, 8500);
                        editor.dirty = true;
                        return true;
                }
                if (editor.dock_drag_tab >= 0)
                {
                        ui_kit_shape = WINDOW_POINTER_HAND;
                        if (!editor.dock_dragging && ui_touch_past(editor.dock_drag_x0, editor.dock_drag_y0, event->a, event->b, ui_dev(&editor.ui, 8)))
                                editor.dock_dragging = true;
                        if (editor.dock_dragging)
                        {
                                editor.dock_tear_off = false, editor.dock_drop_idx = -1;
                                if (!(editor.dock_tab_flags & UI_TAB_NO_TEAR_OFF) &&
                                    (event->a < 0 || event->b < 0 || event->a >= editor.width || event->b >= editor.height))
                                {
                                        editor.dock_tear_off = true;
                                        editor.dock_drop_node = -1, editor.dock_drop_zone = -1;
                                        editor.dirty = true;
                                        return true;
                                }
                                struct ui_dock_hit_out ho;
                                ui_u32 hk = ui_dock_hit(editor.dock, editor.dock_rects, UI_DOCK_MAX_NODES, tab_h, tab_w, gutter, lx, ly, &ho);
                                if (hk != UI_DOCK_HIT_NONE && ho.node >= 0 && ho.node < UI_DOCK_MAX_NODES && editor.dock[ho.node].kind == UI_DOCK_TABS)
                                {
                                        if (!(editor.dock_tab_flags & UI_TAB_NO_REORDER) &&
                                            ho.node == editor.dock_drag_node && (hk == UI_DOCK_HIT_TAB || hk == UI_DOCK_HIT_BAR_FREE))
                                        {
                                                int rx = editor.dock_rects[ho.node * 4 + 0];
                                                int ntabs = (int)editor.dock[ho.node].ntabs;
                                                int idx = tab_w > 0 ? (lx - rx) / tab_w : 0;
                                                if (idx < 0) idx = 0;
                                                if (idx >= ntabs) idx = ntabs - 1;
                                                editor.dock_drop_node = ho.node, editor.dock_drop_zone = -1, editor.dock_drop_idx = idx;
                                        }
                                        else if (!(editor.dock_tab_flags & UI_TAB_NO_DOCK))
                                        {
                                                editor.dock_drop_node = ho.node;
                                                editor.dock_drop_zone = (hk == UI_DOCK_HIT_TAB || hk == UI_DOCK_HIT_BAR_FREE)
                                                                            ? UI_DOCK_CENTER
                                                                            : ui_dock_zone_of(&editor.dock_rects[ho.node * 4], lx, ly);
                                        }
                                        else
                                                editor.dock_drop_node = -1, editor.dock_drop_zone = -1;
                                }
                                else
                                        editor.dock_drop_node = -1, editor.dock_drop_zone = -1;
                                editor.dirty = true;
                                return true;
                        }
                        return true;
                }
                // Set cursor shape & hover state over tabs, close button, '+' button, and splitters so the compositor's top grab band never steals clicks/drags.
                {
                        struct ui_dock_hit_out ho;
                        ui_u32 hk = ui_dock_hit(editor.dock, editor.dock_rects, UI_DOCK_MAX_NODES, tab_h, tab_w, gutter, lx, ly, &ho);
                        int hn = -1, ht = -1, hc = 0, ha = -1;
                        if (hk == UI_DOCK_HIT_SPLITTER && ho.node >= 0 && ho.node < UI_DOCK_MAX_NODES)
                                ui_kit_shape = WINDOW_POINTER_RESIZE + (editor.dock[ho.node].dir == UI_DOCK_V ? 1u : 0u);
                        else if (hk == UI_DOCK_HIT_TAB && ho.node >= 0 && ho.node < UI_DOCK_MAX_NODES)
                        {
                                int tab_right = editor.dock_rects[ho.node * 4 + 0] + (ho.index + 1) * tab_w;
                                ui_kit_shape = WINDOW_POINTER_HAND;
                                hn = ho.node, ht = ho.index, hc = (lx >= tab_right - ui_dev(&editor.ui, 26)) ? 1 : 0;
                        }
                        else if (hk == UI_DOCK_HIT_BAR_FREE && ho.node >= 0 && ho.node < UI_DOCK_MAX_NODES)
                        {
                                int plus_x = editor.dock_rects[ho.node * 4 + 0] + (int)editor.dock[ho.node].ntabs * tab_w;
                                if (lx >= plus_x && lx < plus_x + tab_h)
                                        ui_kit_shape = WINDOW_POINTER_HAND, ha = ho.node;
                        }
                        if (hn != editor.dock_hover_node || ht != editor.dock_hover_tab || hc != editor.dock_hover_close || ha != editor.dock_hover_add)
                                editor.dock_hover_node = hn, editor.dock_hover_tab = ht, editor.dock_hover_close = hc, editor.dock_hover_add = ha, editor.dirty = true;
                }
                return false;
        }
        if (event->type == WINDOW_EVENT_BUTTON && !(event->flags & WINDOW_KEY_DOWN))
        {
                if (editor.dock_split_drag >= 0)
                        return editor.dock_split_drag = -1, true;
                if (editor.dock_drag_tab >= 0)
                {
                        if (editor.dock_dragging)
                        {
                                if (editor.dock_tear_off && editor.dock_drag_tab >= 0 && editor.dock_drag_tab < editor.count)
                                {
                                        int tid = editor.dock_drag_tab;
                                        editor_new_window(editor.tabs[tid].path);
                                        if (!editor_tab_dirty(tid) && editor.count > 1)
                                                editor_close_tab_at(tid);
                                }
                                else if (editor.dock_drop_node >= 0 && editor.dock_drop_idx >= 0)
                                        editor_dock_reorder_tab(editor.dock_drop_node, editor.dock_drag_tab, editor.dock_drop_idx);
                                else if (editor.dock_drop_node >= 0 && editor.dock_drop_zone >= 0)
                                        editor_dock_move_tab(editor.dock_drag_node, editor.dock_drag_tab, editor.dock_drop_node, editor.dock_drop_zone);
                        }
                        editor.dock_drag_node = -1, editor.dock_drag_tab = -1, editor.dock_dragging = false, editor.dock_tear_off = false;
                        editor.dock_drop_node = -1, editor.dock_drop_zone = -1, editor.dock_drop_idx = -1, editor.dirty = true;
                        return true;
                }
                return false;
        }
        if (event->type == WINDOW_EVENT_BUTTON && (event->flags & WINDOW_KEY_DOWN))
        {
                int lx = ui_kit.pointer_x - ax, ly = ui_kit.pointer_y - ay;
                struct ui_dock_hit_out ho;
                ui_u32 hk = ui_dock_hit(editor.dock, editor.dock_rects, UI_DOCK_MAX_NODES, tab_h, tab_w, gutter, lx, ly, &ho);
                if (hk == UI_DOCK_HIT_SPLITTER && (p32)event->a == UI_POINTER_LEFT)
                        return editor.dock_split_drag = ho.node, true;
                if (hk == UI_DOCK_HIT_TAB && ho.node >= 0 && ho.node < UI_DOCK_MAX_NODES)
                {
                        struct ui_dock_node address_to n = &editor.dock[ho.node];
                        int idx = ho.index;
                        if (idx >= 0 && idx < (int)n->ntabs)
                        {
                                int tid = (int)n->tabs[idx];
                                if ((p32)event->a == UI_POINTER_RIGHT)
                                        return editor_tab_menu_open(tid, ui_kit.pointer_x, ui_kit.pointer_y), true;
                                if ((p32)event->a == UI_POINTER_LEFT)
                                {
                                        int tab_right = editor.dock_rects[ho.node * 4 + 0] + (idx + 1) * tab_w;
                                        if (lx >= tab_right - ui_dev(&editor.ui, 24))
                                                return editor_close_tab_asked_at(tid), editor.dirty = true, true;
                                        n->active = (ui_u8)idx, editor.dock_active_leaf = ho.node;
                                        editor.tab = tid, editor_keys(), editor_title_sync();
                                        editor.dock_drag_node = ho.node, editor.dock_drag_tab = tid;
                                        editor.dock_drag_x0 = ui_kit.pointer_x, editor.dock_drag_y0 = ui_kit.pointer_y;
                                        editor.dock_dragging = false, editor.dirty = true;
                                        return true;
                                }
                        }
                }
                if (hk == UI_DOCK_HIT_BAR_FREE && (p32)event->a == UI_POINTER_LEFT && ho.node >= 0 && ho.node < UI_DOCK_MAX_NODES)
                {
                        struct ui_dock_node address_to n = &editor.dock[ho.node];
                        int plus_x = editor.dock_rects[ho.node * 4 + 0] + (int)n->ntabs * tab_w;
                        if (lx >= plus_x && lx < plus_x + tab_h)
                        {
                                editor.dock_active_leaf = ho.node;
                                editor_open(null), editor_keys(), editor.dirty = true;
                                return true;
                        }
                }
                if (hk == UI_DOCK_HIT_CONTENT && ho.node >= 0 && ho.node < UI_DOCK_MAX_NODES && editor.dock[ho.node].kind == UI_DOCK_TABS)
                {
                        struct ui_dock_node address_to n = &editor.dock[ho.node];
                        int tid = (int)n->tabs[n->active < n->ntabs ? n->active : 0];
                        if (tid >= 0 && tid < editor.count && (tid != editor.tab || editor.dock_active_leaf != ho.node))
                                editor.dock_active_leaf = ho.node, editor.tab = tid, editor_keys(), editor_title_sync(), editor.dirty = true;
                }
        }
        return false;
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
                }
                if (event->type == WINDOW_EVENT_MOTION)
                {
                        if (editor_pill_in(editor.blank_btn[0], (int)event->a, (int)event->b) ||
                            editor_pill_in(editor.blank_btn[1], (int)event->a, (int)event->b))
                                ui_kit_shape = WINDOW_POINTER_HAND;
                        return true;
                }
                if (event->type == WINDOW_EVENT_BUTTON && (p32)event->a == UI_POINTER_LEFT && (event->flags & WINDOW_KEY_DOWN))
                {
                        if (editor_pill_in(editor.blank_btn[0], ui_kit.pointer_x, ui_kit.pointer_y))
                                return editor_open(null), editor_keys(), editor.dirty = true, true;
                        if (editor_pill_in(editor.blank_btn[1], ui_kit.pointer_x, ui_kit.pointer_y))
                                return editor_open_path_bar(UI_FINDBAR_OPEN, false), editor.dirty = true, true;
                }
                return true;
        }
        if (editor_dock_event(event))
                return true;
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
        if (focused)
                for (int at = 0; at < editor.count; at++)
                        editor_check_disk(&editor.tabs[at]);
        return editor.dirty = true;
}

static long editor_tick(long timeout, long address_to other)
{
        b32 redraw = false;

        (void)other;
        if (editor.count > 0)
                timeout = ui_findbar_timeout(&editor.ui, &editor.find, &editor_now()->view, timeout, &redraw);
        else if (editor.find.mode != UI_FINDBAR_CLOSED)
                timeout = ui_findbar_timeout(&editor.ui, &editor.find, null, timeout, &redraw);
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
        editor.width = screen_w * 3 / 5, editor.height = screen_h * 3 / 4;
        ui_free(table, editor.own.row, editor.width, editor.height, 0);
        ui_scratch_fit(&editor.ui, (unsigned int)screen_w);
        editor_dock_init();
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
