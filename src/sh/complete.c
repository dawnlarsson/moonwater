/*
        Interactive shell line editor and Tab completion.
        Provides raw-mode line editing with cursor movement and Tab completion
        for commands (builtins, aliases, functions, PATH executables, bowl
        commands) and file/directory paths (relative, absolute, ~/ expansion,
        quoting/escaping, longest common prefix, and columnar listing).
*/

#define SHELL_COMPLETE_MAX 512
#define SHELL_COMPLETE_POOL_MAX 65536
#define SHELL_COMPLETE_SCAN_MAX 8192

typedef struct
{
        string_address address_to items;
        p8 address_to is_dir;
        positive count;
        p8 address_to pool;
        positive pool_used;
        bool truncated;
} shell_comp_list;

static bool shell_comp_init(shell_comp_list address_to list)
{
        list->items = (string_address address_to)memory_take(
            SHELL_COMPLETE_MAX * sizeof(string_address));
        list->is_dir = (p8 address_to)memory_take(SHELL_COMPLETE_MAX);
        list->pool = (p8 address_to)memory_take(SHELL_COMPLETE_POOL_MAX);
        list->count = 0;
        list->pool_used = 0;
        list->truncated = false;
        if (!list->items || !list->is_dir || !list->pool)
        {
                if (list->items)
                        memory_free(list->items,
                                    SHELL_COMPLETE_MAX * sizeof(string_address));
                if (list->is_dir)
                        memory_free(list->is_dir, SHELL_COMPLETE_MAX);
                if (list->pool)
                        memory_free(list->pool, SHELL_COMPLETE_POOL_MAX);
                list->items = null;
                list->is_dir = null;
                list->pool = null;
                return false;
        }
        return true;
}

static fn shell_comp_free(shell_comp_list address_to list)
{
        if (list->items)
                memory_free(list->items,
                            SHELL_COMPLETE_MAX * sizeof(string_address));
        if (list->is_dir)
                memory_free(list->is_dir, SHELL_COMPLETE_MAX);
        if (list->pool)
                memory_free(list->pool, SHELL_COMPLETE_POOL_MAX);
        list->items = null;
        list->is_dir = null;
        list->pool = null;
        list->count = 0;
        list->pool_used = 0;
}

static bool shell_comp_add(shell_comp_list address_to list,
                           string_address name, positive name_len, bool is_dir)
{
        if (list->count >= SHELL_COMPLETE_MAX ||
            list->pool_used + name_len + 1 > SHELL_COMPLETE_POOL_MAX)
        {
                list->truncated = true;
                return false;
        }
        p8 address_to dst = list->pool + list->pool_used;
        memory_copy(dst, name, name_len);
        dst[name_len] = 0;
        list->items[list->count] = (string_address)dst;
        list->is_dir[list->count] = is_dir ? 1 : 0;
        list->count++;
        list->pool_used += name_len + 1;
        return true;
}

static bool shell_comp_prefix_match(string_address name, string_address prefix,
                                    positive prefix_len)
{
        return prefix_len == 0 ||
               (string_length(name) >= prefix_len &&
                memory_compare(name, prefix, prefix_len) == 0);
}

static bool shell_comp_needs_escape(p8 ch)
{
        return ch != 0 &&
               string_first_of((string_address) " \t'\"\\$;&|()<>*?[]#`", ch) !=
                   null;
}

/* Determine whether the word starting at word_start is in command position. */
static bool shell_comp_is_command_pos(const p8 address_to buf,
                                      positive word_start)
{
        positive i = word_start;
        while (i > 0 && (buf[i - 1] == ' ' || buf[i - 1] == '\t'))
                i--;
        if (i == 0)
                return true;
        p8 prev = buf[i - 1];
        if (prev == ';' || prev == '|' || prev == '&' || prev == '(' ||
            prev == '{' || prev == '\n')
                return true;
        /* Check if all preceding words in this simple command are VAR=val. */
        positive j = i;
        while (j > 0)
        {
                while (j > 0 && (buf[j - 1] == ' ' || buf[j - 1] == '\t'))
                        j--;
                if (j == 0)
                        return true;
                p8 c = buf[j - 1];
                if (c == ';' || c == '|' || c == '&' || c == '(' || c == '{')
                        return true;
                positive w_end = j;
                while (j > 0 && buf[j - 1] != ' ' && buf[j - 1] != '\t' &&
                       buf[j - 1] != ';' && buf[j - 1] != '|' &&
                       buf[j - 1] != '&' && buf[j - 1] != '(' &&
                       buf[j - 1] != '{')
                        j--;
                bool has_eq = false;
                for (positive k = j; k < w_end; k++)
                {
                        if (buf[k] == '=' && k > j)
                        {
                                has_eq = true;
                                break;
                        }
                }
                if (!has_eq)
                        return false;
        }
        return true;
}

/* Scan a directory for executable commands matching prefix. */
static fn shell_comp_scan_exec_dir(shell_comp_list address_to list,
                                   string_address dir, string_address prefix,
                                   positive prefix_len)
{
        file_walk walk;
        if (!file_walk_open(address_of walk, AT_FDCWD, dir))
                return;
        p8 full[FILE_PATH_MAX];
        positive dir_len = string_length(dir);
        positive scanned = 0;
        struct linux_dirent64 address_to entry;
        while ((entry = file_walk_next(address_of walk)) != null)
        {
                if (++scanned > SHELL_COMPLETE_SCAN_MAX)
                {
                        list->truncated = true;
                        break;
                }
                string_address name = (string_address)entry->d_name;
                if (name[0] == '.' &&
                    (name[1] == 0 || (name[1] == '.' && name[2] == 0)))
                        continue;
                if (!shell_comp_prefix_match(name, prefix, prefix_len))
                        continue;
                positive name_len = string_length(name);
                if (dir_len + 1 + name_len + 1 >= sizeof(full))
                        continue;
                memory_copy(full, dir, dir_len);
                full[dir_len] = '/';
                memory_copy(full + dir_len + 1, name, name_len + 1);
                file_facts facts;
                if (!test_facts(full, address_of facts, true) ||
                    (facts.mode & MODE_FORMAT) == MODE_DIRECTORY ||
                    system_access_at(AT_FDCWD, full, ACCESS_EXECUTE) != 0)
                        continue;
                if (!shell_comp_add(list, name, name_len, false))
                        break;
        }
        file_walk_close(address_of walk);
}

/* Collect command-position candidates: builtins, aliases, functions, PATH, bowl. */
static fn shell_comp_commands(shell_comp_list address_to list,
                              string_address prefix, positive prefix_len)
{
        /* 1. Builtins */
        for (positive i = 0; shell_commands[i].name; i++)
        {
                if (shell_disabled[i])
                        continue;
                string_address name = shell_commands[i].name;
                if (shell_comp_prefix_match(name, prefix, prefix_len))
                        if (!shell_comp_add(list, name, string_length(name),
                                            false))
                                return;
        }
        /* 2. Aliases */
        for (positive i = 0; i < alias_count; i++)
        {
                string_address name = alias_table[i].name;
                if (name && shell_comp_prefix_match(name, prefix, prefix_len))
                        if (!shell_comp_add(list, name, string_length(name),
                                            false))
                                return;
        }
        /* 3. Shell functions */
        positive fn_slot = 0;
        string_address fn_name;
        while ((fn_name = exec_function_next(address_of fn_slot, null)) != null)
        {
                if (shell_comp_prefix_match(fn_name, prefix, prefix_len))
                        if (!shell_comp_add(list, fn_name,
                                            string_length(fn_name), false))
                                return;
        }
        /* 4. PATH executables */
        string_address path_env = env_get("PATH");
        if (path_env && path_env[0])
        {
                p8 search[4096];
                p8 dir_buf[FILE_PATH_MAX];
                string_copy_max_end(search, path_env, sizeof(search) - 1);
                path_walk pw = {search, null, 0, false};
                while (path_walk_next(address_of pw))
                {
                        if (list->count >= SHELL_COMPLETE_MAX)
                                break;
                        if (pw.length + 2 >= sizeof(dir_buf))
                                continue;
                        if (pw.length)
                                memory_copy_end(dir_buf, pw.segment, pw.length);
                        else
                                memory_copy_end(dir_buf, ".", 1);
                        shell_comp_scan_exec_dir(list, (string_address)dir_buf,
                                                 prefix, prefix_len);
                }
        }
        /* 5. Bowl exposed commands */
#ifdef BOWL_EXPOSE_DIRECTORY
        if (list->count < SHELL_COMPLETE_MAX)
                shell_comp_scan_exec_dir(list, BOWL_EXPOSE_DIRECTORY, prefix,
                                         prefix_len);
#endif
}

/* Collect file/directory path candidates (relative, absolute, ~/ expansion). */
static fn shell_comp_paths(shell_comp_list address_to list,
                           string_address word, positive word_len,
                           bool exec_only)
{
        p8 dir_path[FILE_PATH_MAX];
        p8 display_dir[FILE_PATH_MAX];
        p8 full[FILE_PATH_MAX];
        positive last_slash = positive_max;

        for (positive i = 0; i < word_len; i++)
                if (word[i] == '/')
                        last_slash = i;

        string_address base_prefix;
        positive base_len;
        positive display_dir_len = 0;

        if (last_slash == positive_max)
        {
                dir_path[0] = '.';
                dir_path[1] = 0;
                display_dir[0] = 0;
                display_dir_len = 0;
                base_prefix = word;
                base_len = word_len;
        }
        else
        {
                display_dir_len = last_slash + 1;
                if (display_dir_len >= sizeof(display_dir))
                        return;
                memory_copy(display_dir, word, display_dir_len);
                display_dir[display_dir_len] = 0;
                base_prefix = word + last_slash + 1;
                base_len = word_len - (last_slash + 1);

                /* Handle ~/ expansion for opening the directory */
                if (word[0] == '~' && word[1] == '/')
                {
                        string_address home = env_get("HOME");
                        if (!home || !home[0])
                                return;
                        positive home_len = string_length(home);
                        positive rest_len = display_dir_len - 1; /* includes '/' */
                        if (home_len + rest_len + 1 >= sizeof(dir_path))
                                return;
                        memory_copy(dir_path, home, home_len);
                        memory_copy(dir_path + home_len, word + 1, rest_len);
                        dir_path[home_len + rest_len] = 0;
                }
                else
                {
                        memory_copy(dir_path, display_dir, display_dir_len + 1);
                }
        }

        file_walk walk;
        if (!file_walk_open(address_of walk, AT_FDCWD, (string_address)dir_path))
                return;

        positive dir_path_len = string_length((string_address)dir_path);
        positive scanned = 0;
        struct linux_dirent64 address_to entry;
        while ((entry = file_walk_next(address_of walk)) != null)
        {
                if (++scanned > SHELL_COMPLETE_SCAN_MAX)
                {
                        list->truncated = true;
                        break;
                }
                string_address name = (string_address)entry->d_name;
                /* Skip . and .. unless explicitly prefixed with '.' */
                if (name[0] == '.' && (base_len == 0 || base_prefix[0] != '.'))
                        continue;
                if (name[0] == '.' &&
                    (name[1] == 0 || (name[1] == '.' && name[2] == 0)) &&
                    base_len == 0)
                        continue;
                if (!shell_comp_prefix_match(name, base_prefix, base_len))
                        continue;

                positive name_len = string_length(name);
                bool is_dir = false;
                if (dir_path_len + 1 + name_len + 1 < sizeof(full))
                {
                        memory_copy(full, dir_path, dir_path_len);
                        positive pos = dir_path_len;
                        if (pos > 0 && full[pos - 1] != '/')
                                full[pos++] = '/';
                        memory_copy(full + pos, name, name_len + 1);
                        file_facts facts;
                        if (test_facts(full, address_of facts, true))
                        {
                                is_dir = (facts.mode & MODE_FORMAT) ==
                                         MODE_DIRECTORY;
                                if (exec_only && !is_dir &&
                                    system_access_at(AT_FDCWD, full,
                                                     ACCESS_EXECUTE) != 0)
                                        continue;
                        }
                        else if (exec_only)
                                continue;
                }

                /* Build candidate with preserved display_dir prefix */
                if (display_dir_len + name_len + 1 >= sizeof(full))
                        continue;
                if (display_dir_len)
                        memory_copy(full, display_dir, display_dir_len);
                memory_copy(full + display_dir_len, name, name_len + 1);
                if (!shell_comp_add(list, (string_address)full,
                                    display_dir_len + name_len, is_dir))
                        break;
        }
        file_walk_close(address_of walk);
}

/* Sort and deduplicate candidates in place. */
static fn shell_comp_sort_dedup(shell_comp_list address_to list)
{
        if (list->count < 2)
                return;
        /* Keep is_dir synced by tagging via a simple index or re-checking?
           Simpler: sort items with expand_sort_names; for is_dir, only unique
           match (count == 1) needs is_dir, and for multiple matches we only
           need names! Wait: if duplicates collapse to count == 1, preserve
           is_dir[0] if any duplicate was a dir (commands are never dirs). */
        if (!expand_sort_names(list->items, list->count))
                return;
        positive out = 1;
        for (positive i = 1; i < list->count; i++)
        {
                if (string_compare(list->items[i], list->items[out - 1]) != 0)
                        list->items[out++] = list->items[i];
        }
        list->count = out;
}

/* Compute longest common prefix length across all candidates. */
static positive shell_comp_lcp(const shell_comp_list address_to list)
{
        if (list->count == 0)
                return 0;
        positive lcp = string_length(list->items[0]);
        for (positive i = 1; i < list->count; i++)
        {
                positive j = 0;
                while (j < lcp && list->items[0][j] == list->items[i][j])
                        j++;
                lcp = j;
                if (lcp == 0)
                        break;
        }
        return lcp;
}

/* Redraw the current line from the prompt, placing cursor at `cursor`. */
static fn shell_line_redraw(fn (*prompt_fn)(writer, bool), bool more,
                            const p8 address_to buf, positive len,
                            positive cursor)
{
        bool narrow = true;

        for (positive i = cursor; i < len && narrow; i++)
                narrow = buf[i] >= 32 && buf[i] < 127;
        log_direct(str("\r\x1b[K"));
        prompt_fn(log_direct, more);
        //      Past a Tab or a character that is not one column, the cursor
        //      goes back to where the terminal saved it, not by a count.
        if (!narrow)
        {
                log_direct((string_address)buf, cursor);
                log_direct(str("\x1b" "7"));
                log_direct((string_address)buf + cursor, len - cursor);
                log_direct(str("\x1b" "8"));
                return;
        }
        if (len > 0)
                log_direct((string_address)buf, len);
        if (cursor < len)
        {
                log_direct(str("\x1b["));
                positive_to_string(log_direct, len - cursor);
                log_direct(str("D"));
        }
}

/* Display completion candidates in clean columns without corrupting prompt. */
static fn shell_comp_display(const shell_comp_list address_to list)
{
        winsize ws = {0, 0, 0, 0};
        positive term_cols = 80;
        if (system_control(1, TIOCGWINSZ, address_of ws) >= 0 &&
            ws.columns >= 20)
                term_cols = ws.columns;

        /* Show only basename after last '/' for cleaner columns */
        positive max_len = 0;
        for (positive i = 0; i < list->count; i++)
        {
                string_address s = list->items[i];
                positive slen = string_length(s);
                positive last = positive_max;
                for (positive k = 0; k < slen; k++)
                        if (s[k] == '/')
                                last = k;
                positive disp = (last == positive_max) ? slen : slen - last - 1;
                if (disp > max_len)
                        max_len = disp;
        }

        positive col_w = max_len + 2;
        if (col_w < 4)
                col_w = 4;
        positive cols = term_cols / col_w;
        if (cols < 1)
                cols = 1;

        log_direct(str("\r\n"));
        for (positive i = 0; i < list->count; i++)
        {
                string_address s = list->items[i];
                positive slen = string_length(s);
                positive last = positive_max;
                for (positive k = 0; k < slen; k++)
                        if (s[k] == '/')
                                last = k;
                string_address disp = (last == positive_max) ? s : s + last + 1;
                positive dlen = string_length(disp);
                log_direct(disp, dlen);
                if ((i + 1) % cols == 0 || i + 1 == list->count)
                {
                        log_direct(str("\r\n"));
                }
                else
                {
                        positive pad = col_w - dlen;
                        for (positive p = 0; p < pad; p++)
                                log_direct(str(" "));
                }
        }
}

/* Handle Tab press at `cursor` in `buf[0..len-1]`. */
static fn shell_line_tab(p8 address_to buf, positive address_to len_ptr,
                         positive address_to cursor_ptr,
                         positive buf_cap, bool second_tab,
                         fn (*prompt_fn)(writer, bool), bool more)
{
        positive len = *len_ptr;
        positive cursor = *cursor_ptr;

        /* Find start of current word before cursor, respecting quotes/escapes */
        positive word_start = 0;
        p8 quote = 0;
        for (positive i = 0; i < cursor; i++)
        {
                p8 c = buf[i];
                if (quote == '\'')
                {
                        if (c == '\'')
                                quote = 0;
                }
                else if (quote == '"')
                {
                        if (c == '\\' && i + 1 < cursor)
                                i++;
                        else if (c == '"')
                                quote = 0;
                }
                else
                {
                        if (c == '\\' && i + 1 < cursor)
                                i++;
                        else if (c == '\'' || c == '"')
                                quote = c;
                        else if (c == ' ' || c == '\t' || c == ';' ||
                                 c == '|' || c == '&' || c == '(' ||
                                 c == ')' || c == '<' || c == '>')
                                word_start = i + 1;
                }
        }

        /* Unescape/unquote the raw prefix [word_start..cursor) */
        p8 unquoted[FILE_PATH_MAX];
        positive ulen = 0;
        p8 open_quote = 0;
        for (positive i = word_start; i < cursor && ulen + 1 < sizeof(unquoted);
             i++)
        {
                p8 c = buf[i];
                if (open_quote == '\'')
                {
                        if (c == '\'')
                                open_quote = 0;
                        else
                                unquoted[ulen++] = c;
                }
                else if (open_quote == '"')
                {
                        if (c == '\\' && i + 1 < cursor)
                                unquoted[ulen++] = buf[++i];
                        else if (c == '"')
                                open_quote = 0;
                        else
                                unquoted[ulen++] = c;
                }
                else
                {
                        if (c == '\\' && i + 1 < cursor)
                                unquoted[ulen++] = buf[++i];
                        else if (c == '\'' || c == '"')
                                open_quote = c;
                        else
                                unquoted[ulen++] = c;
                }
        }
        unquoted[ulen] = 0;

        bool is_cmd = shell_comp_is_command_pos(buf, word_start);
        bool has_slash = string_first_of((string_address)unquoted, '/') != null;
        bool has_tilde = ulen > 0 && unquoted[0] == '~';

        shell_comp_list list;
        if (!shell_comp_init(address_of list))
                return;

        if (is_cmd && !has_slash && !has_tilde)
                shell_comp_commands(address_of list, (string_address)unquoted,
                                    ulen);
        else
                shell_comp_paths(address_of list, (string_address)unquoted,
                                 ulen, is_cmd);

        if (list.count == 0)
        {
                shell_comp_free(address_of list);
                return;
        }

        bool unique_is_dir = (list.count == 1) ? (list.is_dir[0] != 0) : false;
        shell_comp_sort_dedup(address_of list);

        positive lcp_len = shell_comp_lcp(address_of list);
        string_address match = list.items[0];
        bool is_unique = (list.count == 1);

        /* Format replacement with escaping or preserved quote */
        p8 formatted[FILE_PATH_MAX];
        positive flen = 0;
        if (open_quote && flen + 1 < sizeof(formatted))
                formatted[flen++] = open_quote;
        for (positive i = 0; i < lcp_len && flen + 2 < sizeof(formatted); i++)
        {
                p8 c = match[i];
                if (!open_quote && shell_comp_needs_escape(c))
                        formatted[flen++] = '\\';
                else if (open_quote == '"' &&
                         (c == '"' || c == '\\' || c == '$' || c == '`'))
                        formatted[flen++] = '\\';
                formatted[flen++] = c;
        }
        if (is_unique)
        {
                if (unique_is_dir)
                {
                        if (flen + 1 < sizeof(formatted))
                                formatted[flen++] = '/';
                }
                else
                {
                        if (open_quote && flen + 1 < sizeof(formatted))
                                formatted[flen++] = open_quote;
                        if (flen + 1 < sizeof(formatted) &&
                            (cursor == len || buf[cursor] != ' '))
                                formatted[flen++] = ' ';
                }
        }

        positive old_wlen = cursor - word_start;
        bool advanced = (flen != old_wlen);
        if (!advanced)
        {
                for (positive i = 0; i < flen; i++)
                {
                        if (formatted[i] != buf[word_start + i])
                        {
                                advanced = true;
                                break;
                        }
                }
        }

        if (advanced && len - old_wlen + flen + 2 < buf_cap)
        {
                positive tail_len = len - cursor;
                positive new_cursor = word_start + flen;
                positive new_len = new_cursor + tail_len;
                /* Shift tail safely (handles overlap in either direction) */
                if (tail_len > 0)
                {
                        if (new_cursor > cursor)
                        {
                                for (positive k = tail_len; k > 0; k--)
                                        buf[new_cursor + k - 1] =
                                            buf[cursor + k - 1];
                        }
                        else if (new_cursor < cursor)
                        {
                                for (positive k = 0; k < tail_len; k++)
                                        buf[new_cursor + k] = buf[cursor + k];
                        }
                }
                memory_copy(buf + word_start, formatted, flen);
                *len_ptr = new_len;
                *cursor_ptr = new_cursor;
                shell_line_redraw(prompt_fn, more, buf, new_len, new_cursor);
        }
        else if (!is_unique && (second_tab || !advanced))
        {
                shell_comp_display(address_of list);
                shell_line_redraw(prompt_fn, more, buf, len, cursor);
        }

        shell_comp_free(address_of list);
}

/*
        Read one interactive line from `fd` in raw mode with basic editing
        and Tab completion. Writes the line (including trailing '\n') into
        shell_buffer at held, growing it with the line, and returns the
        number of bytes written, or 0 on EOF, or < 0 on error.

        Every byte but the controls is taken, so UTF-8 is typed and pasted
        whole; the cursor and the erasing keys move over a code point at a
        time. A Tab with more bytes already waiting behind it was pasted, not
        typed, and is kept as a Tab instead of completing. Keys are read one
        byte at a time on purpose: the bytes after a newline belong to the
        command that line starts, as they do under readline.
*/
#define SHELL_LINE_UNREAD 0x541b

// The start of the code point that ends at at: back over at most three
// continuation bytes.
static positive shell_line_back(const p8 address_to buf, positive at)
{
        positive stop = at > 4 ? at - 4 : 0;

        if (!at)
                return 0;
        at--;
        while (at > stop && (buf[at] & 0xc0) == 0x80)
                at--;
        return at;
}

// The end of the code point that starts at at.
static positive shell_line_forward(const p8 address_to buf, positive len, positive at)
{
        p32 code;

        return at < len ? at + memory_utf8_decode(buf + at, len - at, address_of code) : len;
}

// Whether bytes [from, to) are one printable ASCII byte, the only kind a
// one-column cursor step is sure to match.
static bool shell_line_narrow(const p8 address_to buf, positive from, positive to)
{
        return to == from + 1 && buf[from] >= 32 && buf[from] < 127;
}

static fn shell_line_cut(p8 address_to out, positive address_to len, positive from, positive to)
{
        for (positive i = from; i + (to - from) < *len; i++)
                out[i] = out[i + (to - from)];
        *len -= to - from;
}

static bipolar shell_read_interactive_line(b32 fd, positive held,
                                           fn (*prompt_fn)(writer, bool),
                                           bool more, bool window_wait)
{
        terminal_modes saved, raw;
        if (system_control(fd, PTY_TCGETS, address_of saved) != 0)
                return system_read_once(fd, shell_buffer + held, shell_buffer_room - held - 1);

        raw = saved;
        raw.arriving &= ~(0x0100u | 0x0400u); /* ~ICRNL & ~IXON */
        raw.behaviour &= ~(0x0002u | 0x0008u | 0x0001u); /* ~ICANON ~ECHO ~ISIG */
        raw.controls[5] = 0; /* VTIME */
        raw.controls[6] = 1; /* VMIN */

        if (system_control(fd, PTY_TCSETS, address_of raw) != 0)
                return system_read_once(fd, shell_buffer + held, shell_buffer_room - held - 1);

        p8 address_to out = shell_buffer + held;
        positive len = 0;
        positive cursor = 0;
        bool last_was_tab = false;
        bipolar result = 0;

        while (1)
        {
                p8 ch = 0;
                bipolar n = system_read_once(fd, address_of ch, 1);
                while (n == -4 && window_wait)
                {
                        exec_traps();
                        n = system_read_once(fd, address_of ch, 1);
                }
                if (n <= 0)
                {
                        result = n;
                        break;
                }

                //      Room for this byte, the newline and the end byte, and
                //      for the longest name a completion can put in.
                if (!shell_array_room(shell_buffer, shell_buffer_room,
                                      held + len + 3 + (ch == '\t' ? 2 * FILE_PATH_MAX + 2 : 0)))
                        continue;
                out = shell_buffer + held;

                b32 waiting = 0;

                if (ch == '\t' &&
                    (system_control(fd, SHELL_LINE_UNREAD, address_of waiting) < 0 || !waiting))
                {
                        shell_line_tab(out, address_of len, address_of cursor,
                                       shell_buffer_room - held, last_was_tab, prompt_fn, more);
                        last_was_tab = true;
                        continue;
                }
                last_was_tab = false;

                if (ch == '\r' || ch == '\n')
                {
                        log_direct(str("\r\n"));
                        out[len++] = '\n';
                        result = (bipolar)len;
                        break;
                }
                if (ch == 3) /* Ctrl-C */
                {
                        log_direct(str("^C\r\n"));
                        out[0] = '\n';
                        result = 1;
                        break;
                }
                if (ch == 4) /* Ctrl-D */
                {
                        if (len == 0)
                        {
                                log_direct(str("\r\n"));
                                result = 0;
                                break;
                        }
                        if (cursor < len)
                        {
                                shell_line_cut(out, address_of len, cursor,
                                               shell_line_forward(out, len, cursor));
                                shell_line_redraw(prompt_fn, more, out, len,
                                                  cursor);
                        }
                        continue;
                }
                if (ch == 127 || ch == 8) /* Backspace */
                {
                        if (cursor > 0)
                        {
                                positive from = shell_line_back(out, cursor);

                                shell_line_cut(out, address_of len, from, cursor);
                                cursor = from;
                                shell_line_redraw(prompt_fn, more, out, len,
                                                  cursor);
                        }
                        continue;
                }
                if (ch == 1) /* Ctrl-A */
                {
                        cursor = 0;
                        shell_line_redraw(prompt_fn, more, out, len, cursor);
                        continue;
                }
                if (ch == 5) /* Ctrl-E */
                {
                        cursor = len;
                        shell_line_redraw(prompt_fn, more, out, len, cursor);
                        continue;
                }
                if (ch == 11) /* Ctrl-K */
                {
                        len = cursor;
                        shell_line_redraw(prompt_fn, more, out, len, cursor);
                        continue;
                }
                if (ch == 21) /* Ctrl-U */
                {
                        for (positive i = 0; i < len - cursor; i++)
                                out[i] = out[cursor + i];
                        len -= cursor;
                        cursor = 0;
                        shell_line_redraw(prompt_fn, more, out, len, cursor);
                        continue;
                }
                if (ch == 23) /* Ctrl-W */
                {
                        positive old = cursor;
                        while (cursor > 0 && out[cursor - 1] == ' ')
                                cursor--;
                        while (cursor > 0 && out[cursor - 1] != ' ')
                                cursor--;
                        positive removed = old - cursor;
                        for (positive i = cursor; i + removed < len; i++)
                                out[i] = out[i + removed];
                        len -= removed;
                        shell_line_redraw(prompt_fn, more, out, len, cursor);
                        continue;
                }
                if (ch == 12) /* Ctrl-L */
                {
                        log_direct(str("\x1b[2J\x1b[H"));
                        shell_line_redraw(prompt_fn, more, out, len, cursor);
                        continue;
                }
                if (ch == 27) /* Escape sequence */
                {
                        p8 seq[2] = {0, 0};
                        if (system_read_once(fd, address_of seq[0], 1) == 1 &&
                            seq[0] == '[' &&
                            system_read_once(fd, address_of seq[1], 1) == 1)
                        {
                                if (seq[1] == 'D' && cursor > 0)
                                {
                                        positive from = shell_line_back(out, cursor);
                                        bool narrow = shell_line_narrow(out, from, cursor);

                                        cursor = from;
                                        if (narrow)
                                                log_direct(str("\x1b[D"));
                                        else
                                                shell_line_redraw(prompt_fn, more, out,
                                                                  len, cursor);
                                }
                                else if (seq[1] == 'C' && cursor < len)
                                {
                                        positive to = shell_line_forward(out, len, cursor);
                                        bool narrow = shell_line_narrow(out, cursor, to);

                                        cursor = to;
                                        if (narrow)
                                                log_direct(str("\x1b[C"));
                                        else
                                                shell_line_redraw(prompt_fn, more, out,
                                                                  len, cursor);
                                }
                                else if (seq[1] == 'H')
                                {
                                        cursor = 0;
                                        shell_line_redraw(prompt_fn, more, out,
                                                          len, cursor);
                                }
                                else if (seq[1] == 'F')
                                {
                                        cursor = len;
                                        shell_line_redraw(prompt_fn, more, out,
                                                          len, cursor);
                                }
                                else if (seq[1] == '3')
                                {
                                        p8 tilde = 0;
                                        if (system_read_once(fd,
                                                             address_of tilde,
                                                             1) == 1 &&
                                            tilde == '~' && cursor < len)
                                        {
                                                shell_line_cut(out, address_of len, cursor,
                                                               shell_line_forward(out, len, cursor));
                                                shell_line_redraw(prompt_fn,
                                                                  more, out,
                                                                  len, cursor);
                                        }
                                }
                        }
                        continue;
                }
                if ((ch >= 32 && ch != 127) || ch == '\t')
                {
                        if (cursor == len)
                        {
                                out[len++] = ch;
                                cursor++;
                                log_direct((string_address)address_of ch, 1);
                        }
                        else
                        {
                                for (positive i = len; i > cursor; i--)
                                        out[i] = out[i - 1];
                                out[cursor++] = ch;
                                len++;

                                //      Half a code point is not drawn: the
                                //      line is drawn when its last byte comes.
                                positive lead = shell_line_back(out, cursor);
                                p32 code;
                                bool part = ch >= 0x80 && out[lead] >= 0xc2 && out[lead] <= 0xf4 &&
                                            memory_utf8_decode(out + lead, cursor - lead, address_of code) !=
                                                cursor - lead;

                                if (!part)
                                        shell_line_redraw(prompt_fn, more, out, len,
                                                          cursor);
                        }
                }
        }

        system_control(fd, PTY_TCSETS, address_of saved);
        return result;
}
