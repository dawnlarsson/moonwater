#ifndef MOONWATER_AI_INCLUDED
#define MOONWATER_AI_INCLUDED

/*
        src/sh/host/ai.c: universal local AI discovery and routing.

        Discovers local AI inference servers, cached/installed models, and AI
        applications in a single bounded, non-blocking pass, and resolves the
        preferred local server endpoint and model for any Moonwater component.
*/

#define AI_CONFIG_DIR "/etc/moonwater/ai"
#define AI_PROVIDERS_FILE "/etc/moonwater/ai/providers.conf"
#define AI_POLICY_FILE "/etc/moonwater/ai/policy.conf"
#define AI_KEYS_FILE "/etc/moonwater/ai/keys.conf"
#define AI_PEERS_CACHE "/run/moonwater/ai-peers.cache"

#define AI_MAX_SERVERS 16
#define AI_MAX_PROVIDERS 16
#define AI_MAX_ALIASES 16
#define AI_MAX_MODELS 48
#define AI_MAX_APPS 32
#define AI_MAX_DIR 64
#define AI_MAX_PROCS 512
#define AI_NAME_MAX 96
#define AI_PATH_MAX 256
#define AI_ENDPOINT_MAX 192
#define AI_DEFAULT_GATEWAY_PORT 11435

enum ai_tier
{
        AI_TIER_LOCAL = 0,
        AI_TIER_PEER = 1,
        AI_TIER_EXTERNAL = 2,
};

enum ai_dialect
{
        AI_DIALECT_OPENAI = 0,
        AI_DIALECT_OLLAMA = 1,
        AI_DIALECT_ANTHROPIC = 2,
        AI_DIALECT_GEMINI = 3,
};

struct ai_server
{
        char name[AI_NAME_MAX];
        char bin[AI_PATH_MAX];
        char endpoint[AI_ENDPOINT_MAX];
        unsigned short port;
        b32 running;
};

struct ai_provider
{
        char name[AI_NAME_MAX];
        unsigned char tier;
        unsigned char dialect;
        char endpoint[AI_ENDPOINT_MAX];
        char default_model[AI_NAME_MAX];
        char flags[32];
        b32 has_key;
};

struct ai_alias
{
        char name[AI_NAME_MAX];
        char target[AI_NAME_MAX];
};

struct ai_policy
{
        unsigned char max_tier;
        unsigned short gateway_port;
        char default_provider[AI_NAME_MAX];
        char default_model[AI_NAME_MAX];
        struct ai_alias aliases[AI_MAX_ALIASES];
        positive alias_count;
};

struct ai_model
{
        char name[AI_NAME_MAX];
        char source[32];
        char state[16];
        char path[AI_PATH_MAX];
};

struct ai_app
{
        char name[AI_NAME_MAX];
        char kind[16];
        char launch[AI_PATH_MAX];
};

struct ai_inventory
{
        struct ai_server servers[AI_MAX_SERVERS];
        positive server_count;
        struct ai_provider peers[AI_MAX_PROVIDERS];
        positive peer_count;
        struct ai_provider externals[AI_MAX_PROVIDERS];
        positive external_count;
        struct ai_model models[AI_MAX_MODELS];
        positive model_count;
        struct ai_app apps[AI_MAX_APPS];
        positive app_count;
        struct ai_policy policy;
};

struct ai_route
{
        b32 ready;
        b32 server_running;
        unsigned char tier;
        unsigned char dialect;
        unsigned short port;
        char server_name[AI_NAME_MAX];
        char endpoint[AI_ENDPOINT_MAX];
        char model[AI_NAME_MAX];
        char model_source[32];
};

static b32 ai_dirent_name(const struct linux_dirent64 address_to rec, positive avail, positive address_to out_len)
{
        positive max_name, len = 0;
        if (avail < 21 || rec->d_reclen < 21 || rec->d_reclen > avail)
                return false;
        max_name = (positive)rec->d_reclen - 19;
        while (len < max_name && rec->d_name[len])
        {
                if (rec->d_name[len] == '/')
                        return false;
                len++;
        }
        if (len == 0 || len == max_name)
                return false;
        if (rec->d_name[0] == '.' && (len == 1 || (len == 2 && rec->d_name[1] == '.')))
                return false;
        if (out_len)
                *out_len = len;
        return true;
}

static fn ai_sanitize_copy(char address_to dst, positive cap, const char address_to src)
{
        if (!dst || !cap)
                return;
        string_copy_bounded((string_address)dst, (string_address)(src ? src : ""), cap);
        for (positive i = 0; dst[i]; i++)
        {
                unsigned char c = (unsigned char)dst[i];
                if (c < 0x20 || c == 0x7f)
                        dst[i] = ' ';
        }
}

static b32 ai_try_bin(const char address_to dir, const char address_to name, char address_to out, positive room)
{
        char path[AI_PATH_MAX];
        bipolar fd;
        if (path_join((p8 address_to)path, sizeof(path), (string_address)dir, (string_address)name) >= sizeof(path) - 1)
                return false;
        fd = system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0)
                return false;
        system_close(fd);
        string_copy_bounded((string_address)out, (string_address)path, room);
        return true;
}

static b32 ai_bin_find(const char address_to name, const char address_to home, char address_to out, positive room)
{
        static const char address_to const fixed_dirs[] = {"/usr/local/bin", "/usr/bin", "/bin", "/opt/bin", "/bowls/bin"};
        char dir[AI_PATH_MAX];
        for (positive d = 0; d < sizeof(fixed_dirs) / sizeof(fixed_dirs[0]); d++)
                if (ai_try_bin(fixed_dirs[d], name, out, room))
                        return true;
        if (home && home[0] == '/' && path_join((p8 address_to)dir, sizeof(dir), (string_address)home, (string_address) ".local/bin") < sizeof(dir) - 1)
        {
                if (ai_try_bin(dir, name, out, room))
                        return true;
        }
        {
                const char address_to env_path = (const char address_to)getenv((string_address) "PATH");
                positive seg = 0, start = 0;
                for (positive at = 0; env_path && seg < 16 && at < 4096; at++)
                {
                        if (env_path[at] != ':' && env_path[at] != 0)
                                continue;
                        if (at > start && at - start < sizeof(dir) - 64)
                        {
                                positive len = at - start;
                                memory_copy(dir, env_path + start, len);
                                dir[len] = 0;
                                if (ai_try_bin(dir, name, out, room))
                                        return true;
                        }
                        seg++;
                        if (!env_path[at])
                                break;
                        start = at + 1;
                }
        }
        return false;
}

static unsigned int ai_running_servers(const char address_to const comms[], positive server_count)
{
        unsigned int mask = 0;
        bipolar dir = system_open_at(AT_FDCWD, (string_address) "/proc", FILE_READ | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK);
        char buf[2048];
        positive scanned = 0, entries = 0;
        if (dir < 0)
                return 0;
        if (server_count > 31)
                server_count = 31;
        for (; scanned < AI_MAX_PROCS && entries < AI_MAX_PROCS * 2;)
        {
                bipolar got = system_read_directory(dir, buf, sizeof(buf));
                if (got <= 0)
                        break;
                for (positive at = 0; at < (positive)got && scanned < AI_MAX_PROCS && entries < AI_MAX_PROCS * 2;)
                {
                        const struct linux_dirent64 address_to rec = (const struct linux_dirent64 address_to)(buf + at);
                        char comm_path[64], comm[64];
                        positive nlen = 0;
                        b32 digits = true;
                        bipolar cfd, n;
                        if (rec->d_reclen < 21 || rec->d_reclen > (positive)got - at)
                                break;
                        entries++;
                        if (!ai_dirent_name(rec, (positive)got - at, &nlen))
                        {
                                at += rec->d_reclen;
                                continue;
                        }
                        at += rec->d_reclen;
                        if (nlen > 16)
                                continue;
                        for (positive k = 0; k < nlen; k++)
                        {
                                if (rec->d_name[k] < '0' || rec->d_name[k] > '9')
                                {
                                        digits = false;
                                        break;
                                }
                        }
                        if (!digits)
                                continue;
                        scanned++;
                        string_copy_bounded((string_address)comm_path, (string_address) "/proc/", sizeof(comm_path));
                        string_append_bounded((string_address)comm_path, (string_address)rec->d_name, sizeof(comm_path));
                        string_append_bounded((string_address)comm_path, (string_address) "/comm", sizeof(comm_path));
                        cfd = system_open_at(AT_FDCWD, (string_address)comm_path, FILE_READ | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
                        if (cfd < 0)
                                continue;
                        n = system_call_3(syscall(read), (positive)cfd, (positive)comm, sizeof(comm) - 1);
                        system_close(cfd);
                        if (n <= 0 || n >= (bipolar)sizeof(comm))
                                continue;
                        while (n > 0 && (comm[n - 1] == '\n' || comm[n - 1] == '\r'))
                                n--;
                        comm[n] = 0;
                        for (positive s = 0; s < server_count; s++)
                                if (string_equals((string_address)comm, (string_address)comms[s]))
                                        mask |= 1u << s;
                }
        }
        system_close(dir);
        return mask;
}

static fn ai_add_model(struct ai_inventory address_to out, const char address_to name,
                       const char address_to source, const char address_to state, const char address_to path)
{
        struct ai_model address_to m;
        if (!out || out->model_count >= AI_MAX_MODELS || !name || !name[0])
                return;
        m = &out->models[out->model_count++];
        ai_sanitize_copy(m->name, sizeof(m->name), name);
        string_copy_bounded((string_address)m->source, (string_address)source, sizeof(m->source));
        string_copy_bounded((string_address)m->state, (string_address)state, sizeof(m->state));
        ai_sanitize_copy(m->path, sizeof(m->path), path);
}

static fn ai_scan_ollama(const char address_to base, struct ai_inventory address_to out)
{
        bipolar dir = system_open_at(AT_FDCWD, (string_address)base, FILE_READ | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK);
        char buf[2048];
        positive seen = 0, entries = 0;
        if (dir < 0)
                return;
        for (; seen < AI_MAX_DIR && entries < AI_MAX_DIR * 4 && out->model_count < AI_MAX_MODELS;)
        {
                bipolar got = system_read_directory(dir, buf, sizeof(buf));
                if (got <= 0)
                        break;
                for (positive at = 0; at < (positive)got && seen < AI_MAX_DIR && entries < AI_MAX_DIR * 4 && out->model_count < AI_MAX_MODELS;)
                {
                        const struct linux_dirent64 address_to rec = (const struct linux_dirent64 address_to)(buf + at);
                        char sub[AI_PATH_MAX], tbuf[1024];
                        bipolar sdir;
                        if (rec->d_reclen < 21 || rec->d_reclen > (positive)got - at)
                                break;
                        entries++;
                        if (!ai_dirent_name(rec, (positive)got - at, null))
                        {
                                at += rec->d_reclen;
                                continue;
                        }
                        at += rec->d_reclen;
                        if (rec->d_name[0] == '.')
                                continue;
                        seen++;
                        if (path_join((p8 address_to)sub, sizeof(sub), (string_address)base, (string_address)rec->d_name) >= sizeof(sub) - 1)
                                continue;
                        sdir = system_open_at(dir, (string_address)rec->d_name, FILE_READ | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
                        if (sdir < 0)
                                continue;
                        for (positive tseen = 0, tentries = 0; tseen < 16 && tentries < 64 && out->model_count < AI_MAX_MODELS;)
                        {
                                bipolar tgot = system_read_directory(sdir, tbuf, sizeof(tbuf));
                                if (tgot <= 0)
                                        break;
                                for (positive tat = 0; tat < (positive)tgot && tseen < 16 && tentries < 64 && out->model_count < AI_MAX_MODELS;)
                                {
                                        const struct linux_dirent64 address_to trec = (const struct linux_dirent64 address_to)(tbuf + tat);
                                        char label[AI_NAME_MAX];
                                        if (trec->d_reclen < 21 || trec->d_reclen > (positive)tgot - tat)
                                                break;
                                        tentries++;
                                        if (!ai_dirent_name(trec, (positive)tgot - tat, null))
                                        {
                                                tat += trec->d_reclen;
                                                continue;
                                        }
                                        tat += trec->d_reclen;
                                        if (trec->d_name[0] == '.')
                                                continue;
                                        tseen++;
                                        string_copy_bounded((string_address)label, (string_address)rec->d_name, sizeof(label));
                                        string_append_bounded((string_address)label, (string_address) ":", sizeof(label));
                                        string_append_bounded((string_address)label, (string_address)trec->d_name, sizeof(label));
                                        ai_add_model(out, label, "Ollama", "installed", sub);
                                }
                        }
                        system_close(sdir);
                }
        }
        system_close(dir);
}

static fn ai_scan_hf(const char address_to base, struct ai_inventory address_to out)
{
        bipolar dir = system_open_at(AT_FDCWD, (string_address)base, FILE_READ | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK);
        char buf[2048];
        positive seen = 0, entries = 0;
        if (dir < 0)
                return;
        for (; seen < AI_MAX_DIR && entries < AI_MAX_DIR * 4 && out->model_count < AI_MAX_MODELS;)
        {
                bipolar got = system_read_directory(dir, buf, sizeof(buf));
                if (got <= 0)
                        break;
                for (positive at = 0; at < (positive)got && seen < AI_MAX_DIR && entries < AI_MAX_DIR * 4 && out->model_count < AI_MAX_MODELS;)
                {
                        const struct linux_dirent64 address_to rec = (const struct linux_dirent64 address_to)(buf + at);
                        char label[AI_NAME_MAX];
                        positive w = 0, nlen = 0;
                        if (rec->d_reclen < 21 || rec->d_reclen > (positive)got - at)
                                break;
                        entries++;
                        if (!ai_dirent_name(rec, (positive)got - at, &nlen))
                        {
                                at += rec->d_reclen;
                                continue;
                        }
                        at += rec->d_reclen;
                        if (rec->d_name[0] == '.')
                                continue;
                        seen++;
                        if (nlen <= 8 || rec->d_name[0] != 'm' || rec->d_name[1] != 'o' || rec->d_name[2] != 'd' || rec->d_name[3] != 'e' ||
                            rec->d_name[4] != 'l' || rec->d_name[5] != 's' || rec->d_name[6] != '-' || rec->d_name[7] != '-')
                                continue;
                        for (positive k = 8; k < nlen && w + 1 < sizeof(label); k++)
                        {
                                if (rec->d_name[k] == '-' && k + 1 < nlen && rec->d_name[k + 1] == '-')
                                        label[w++] = '/', k++;
                                else
                                        label[w++] = rec->d_name[k];
                        }
                        label[w] = 0;
                        if (w)
                                ai_add_model(out, label, "HuggingFace", "cached", base);
                }
        }
        system_close(dir);
}

static fn ai_scan_files_depth(const char address_to base, struct ai_inventory address_to out, int depth)
{
        bipolar dir = system_open_at(AT_FDCWD, (string_address)base, FILE_READ | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        char buf[1024];
        positive seen = 0, entries = 0;
        if (dir < 0 || depth > 3)
        {
                if (dir >= 0)
                        system_close(dir);
                return;
        }
        for (; seen < AI_MAX_DIR && entries < AI_MAX_DIR * 4 && out->model_count < AI_MAX_MODELS;)
        {
                bipolar got = system_read_directory(dir, buf, sizeof(buf));
                if (got <= 0)
                        break;
                for (positive at = 0; at < (positive)got && seen < AI_MAX_DIR && entries < AI_MAX_DIR * 4 && out->model_count < AI_MAX_MODELS;)
                {
                        const struct linux_dirent64 address_to rec = (const struct linux_dirent64 address_to)(buf + at);
                        positive nlen = 0;
                        b32 gguf;
                        if (rec->d_reclen < 21 || rec->d_reclen > (positive)got - at)
                                break;
                        entries++;
                        if (!ai_dirent_name(rec, (positive)got - at, &nlen))
                        {
                                at += rec->d_reclen;
                                continue;
                        }
                        at += rec->d_reclen;
                        if (rec->d_name[0] == '.')
                                continue;
                        seen++;
                        gguf = nlen >= 5 && memory_compare_ascii_case(rec->d_name + nlen - 5, ".gguf", 5) == 0;
                        if (gguf || (nlen >= 12 && memory_compare_ascii_case(rec->d_name + nlen - 12, ".safetensors", 12) == 0))
                        {
                                ai_add_model(out, (const char address_to)rec->d_name, gguf ? "GGUF" : "Model", "installed", base);
                        }
                        else if (depth < 3 && (rec->d_type == 4 || rec->d_type == 0))
                        {
                                char sub[AI_PATH_MAX];
                                if (path_join((p8 address_to)sub, sizeof(sub), (string_address)base, (string_address)rec->d_name) < sizeof(sub) - 1)
                                        ai_scan_files_depth(sub, out, depth + 1);
                        }
                }
        }
        system_close(dir);
}

static fn ai_scan_files(const char address_to base, struct ai_inventory address_to out)
{
        ai_scan_files_depth(base, out, 0);
}

static const char address_to ai_tier_name(unsigned char tier)
{
        if (tier == AI_TIER_LOCAL)
                return "local";
        if (tier == AI_TIER_PEER)
                return "peer";
        return "external";
}

static b32 ai_tier_parse(const char address_to text, unsigned char address_to out)
{
        positive len;
        if (!text || !text[0] || !out)
                return false;
        len = string_length((string_address)text);
        if (len == 5 && memory_compare_ascii_case(text, "local", 5) == 0)
                return *out = AI_TIER_LOCAL, true;
        if (len == 4 && memory_compare_ascii_case(text, "peer", 4) == 0)
                return *out = AI_TIER_PEER, true;
        if (len == 8 && memory_compare_ascii_case(text, "external", 8) == 0)
                return *out = AI_TIER_EXTERNAL, true;
        return false;
}

static const char address_to ai_dialect_name(unsigned char dialect)
{
        if (dialect == AI_DIALECT_OLLAMA)
                return "ollama";
        if (dialect == AI_DIALECT_ANTHROPIC)
                return "anthropic";
        if (dialect == AI_DIALECT_GEMINI)
                return "gemini";
        return "openai";
}

static b32 ai_dialect_parse(const char address_to text, unsigned char address_to out)
{
        positive len;
        if (!text || !text[0] || !out)
                return false;
        len = string_length((string_address)text);
        if (len == 6 && memory_compare_ascii_case(text, "openai", 6) == 0)
                return *out = AI_DIALECT_OPENAI, true;
        if (len == 6 && memory_compare_ascii_case(text, "ollama", 6) == 0)
                return *out = AI_DIALECT_OLLAMA, true;
        if (len == 9 && memory_compare_ascii_case(text, "anthropic", 9) == 0)
                return *out = AI_DIALECT_ANTHROPIC, true;
        if (len == 6 && memory_compare_ascii_case(text, "gemini", 6) == 0)
                return *out = AI_DIALECT_GEMINI, true;
        return false;
}

static b32 ai_write_atomic(const char address_to path, const void address_to bytes, positive length, positive mode)
{
        char stage[AI_PATH_MAX + 8];
        positive plen = string_length((string_address)path);
        bipolar handle;
        b32 ok;
        if (plen == 0 || plen + 5 > sizeof(stage))
                return false;
        (void)system_call_3(syscall(mkdirat), (positive)AT_FDCWD, (positive) "/etc/moonwater", 0755);
        (void)system_call_3(syscall(mkdirat), (positive)AT_FDCWD, (positive)AI_CONFIG_DIR, 0755);
        memory_copy(stage, path, plen);
        memory_copy(stage + plen, ".new", 5);
        (void)system_remove_at(AT_FDCWD, (string_address)stage, 0);
        handle = system_open_at_mode(AT_FDCWD, (string_address)stage, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, mode);
        if (handle < 0)
                return false;
        ok = system_call_2(syscall(fchmod), (positive)handle, mode) >= 0 &&
             (!length || system_write_all((positive)handle, bytes, length) == (bipolar)length);
        system_close(handle);
        if (!ok || system_rename_at(AT_FDCWD, (string_address)stage, AT_FDCWD, (string_address)path, 0) < 0)
                return (void)system_remove_at(AT_FDCWD, (string_address)stage, 0), false;
        return true;
}

static b32 ai_field_clean(const char address_to text)
{
        if (!text || !text[0])
                return false;
        for (positive i = 0; text[i]; i++)
        {
                unsigned char c = (unsigned char)text[i];
                if (c < 0x20 || c == 0x7f || c == '\t' || c == '\n' || c == '\r')
                        return false;
        }
        return true;
}

static fn ai_policy_load(struct ai_policy address_to out)
{
        p8 buf[4096];
        bipolar got;
        if (!out)
                return;
        memory_zero(out, sizeof(*out));
        out->max_tier = AI_TIER_EXTERNAL;
        out->gateway_port = AI_DEFAULT_GATEWAY_PORT;
        got = file_slurp_regular_at(AT_FDCWD, (string_address)AI_POLICY_FILE, buf, sizeof(buf), O_NOFOLLOW);
        if (got <= 0)
                return;
        for (positive at = 0; at < (positive)got;)
        {
                positive start = at, end_at;
                while (at < (positive)got && buf[at] != '\n')
                        at++;
                end_at = at;
                if (at < (positive)got)
                        at++;
                while (end_at > start && (buf[end_at - 1] == '\r' || buf[end_at - 1] == ' '))
                        end_at--;
                if (end_at <= start || buf[start] == '#')
                        continue;
                buf[end_at] = 0;
                {
                        const char address_to line = (const char address_to)(buf + start);
                        positive len = end_at - start;
                        if (len > 9 && memory_compare_ascii_case(line, "max_tier=", 9) == 0)
                                (void)ai_tier_parse(line + 9, &out->max_tier);
                        else if (len > 17 && memory_compare_ascii_case(line, "default_provider=", 17) == 0)
                                ai_sanitize_copy(out->default_provider, sizeof(out->default_provider), line + 17);
                        else if (len > 14 && memory_compare_ascii_case(line, "default_model=", 14) == 0)
                                ai_sanitize_copy(out->default_model, sizeof(out->default_model), line + 14);
                        else if (len > 13 && memory_compare_ascii_case(line, "gateway_port=", 13) == 0)
                        {
                                positive port = 0;
                                for (positive k = 13; line[k] >= '0' && line[k] <= '9' && port < 65536; k++)
                                        port = port * 10 + (positive)(line[k] - '0');
                                if (port >= 1024 && port <= 65535)
                                        out->gateway_port = (unsigned short)port;
                        }
                        else if (len > 6 && memory_compare_ascii_case(line, "alias ", 6) == 0 && out->alias_count < AI_MAX_ALIASES)
                        {
                                const char address_to body = line + 6;
                                positive eq = 0;
                                while (body[eq] && body[eq] != '=')
                                        eq++;
                                if (eq > 0 && body[eq] == '=' && body[eq + 1])
                                {
                                        struct ai_alias address_to al = &out->aliases[out->alias_count++];
                                        positive cap = eq + 1 < sizeof(al->name) ? eq + 1 : sizeof(al->name);
                                        string_copy_bounded((string_address)al->name, (string_address)body, cap);
                                        ai_sanitize_copy(al->target, sizeof(al->target), body + eq + 1);
                                }
                        }
                }
        }
}

static b32 ai_policy_save(const struct ai_policy address_to p)
{
        char buf[4096];
        char port_str[16];
        positive port = p->gateway_port ? p->gateway_port : AI_DEFAULT_GATEWAY_PORT;
        positive pi = 0;
        buf[0] = 0;
        string_append_bounded((string_address)buf, (string_address) "max_tier=", sizeof(buf));
        string_append_bounded((string_address)buf, (string_address)ai_tier_name(p->max_tier), sizeof(buf));
        string_append_bounded((string_address)buf, (string_address) "\n", sizeof(buf));
        if (p->default_provider[0])
        {
                string_append_bounded((string_address)buf, (string_address) "default_provider=", sizeof(buf));
                string_append_bounded((string_address)buf, (string_address)p->default_provider, sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "\n", sizeof(buf));
        }
        if (p->default_model[0])
        {
                string_append_bounded((string_address)buf, (string_address) "default_model=", sizeof(buf));
                string_append_bounded((string_address)buf, (string_address)p->default_model, sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "\n", sizeof(buf));
        }
        {
                char rev[16];
                positive r = 0;
                while (port > 0 && r < sizeof(rev))
                        rev[r++] = (char)('0' + (port % 10)), port /= 10;
                while (r > 0 && pi + 1 < sizeof(port_str))
                        port_str[pi++] = rev[--r];
                port_str[pi] = 0;
        }
        string_append_bounded((string_address)buf, (string_address) "gateway_port=", sizeof(buf));
        string_append_bounded((string_address)buf, (string_address)port_str, sizeof(buf));
        string_append_bounded((string_address)buf, (string_address) "\n", sizeof(buf));
        for (positive i = 0; i < p->alias_count && i < AI_MAX_ALIASES; i++)
        {
                if (!p->aliases[i].name[0] || !p->aliases[i].target[0])
                        continue;
                string_append_bounded((string_address)buf, (string_address) "alias ", sizeof(buf));
                string_append_bounded((string_address)buf, (string_address)p->aliases[i].name, sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "=", sizeof(buf));
                string_append_bounded((string_address)buf, (string_address)p->aliases[i].target, sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "\n", sizeof(buf));
        }
        return ai_write_atomic(AI_POLICY_FILE, buf, string_length((string_address)buf), 0644);
}

static fn ai_keys_mark(struct ai_provider address_to list, positive count)
{
        p8 buf[8192];
        bipolar got = file_slurp_regular_at(AT_FDCWD, (string_address)AI_KEYS_FILE, buf, sizeof(buf), O_NOFOLLOW);
        if (got <= 0)
        {
                memory_wipe(buf, sizeof(buf));
                return;
        }
        for (positive at = 0; at < (positive)got;)
        {
                positive start = at, end_at, tab;
                while (at < (positive)got && buf[at] != '\n')
                        at++;
                end_at = at;
                if (at < (positive)got)
                        at++;
                tab = start;
                while (tab < end_at && buf[tab] != '\t')
                        tab++;
                if (tab > start && tab + 1 < end_at)
                {
                        positive nlen = tab - start;
                        for (positive i = 0; i < count; i++)
                        {
                                if (string_length((string_address)list[i].name) == nlen &&
                                    memory_compare_ascii_case(list[i].name, buf + start, nlen) == 0)
                                        list[i].has_key = true;
                        }
                }
        }
        memory_wipe(buf, sizeof(buf));
}

static b32 ai_key_set(const char address_to provider, const char address_to secret)
{
        p8 old_buf[8192];
        p8 new_buf[8192];
        bipolar got;
        positive plen = string_length((string_address)provider);
        b32 ok;
        new_buf[0] = 0;
        got = file_slurp_regular_at(AT_FDCWD, (string_address)AI_KEYS_FILE, old_buf, sizeof(old_buf), O_NOFOLLOW);
        if (got > 0)
        {
                for (positive at = 0; at < (positive)got;)
                {
                        positive start = at, end_at, tab;
                        while (at < (positive)got && old_buf[at] != '\n')
                                at++;
                        end_at = at;
                        if (at < (positive)got)
                                at++;
                        while (end_at > start && old_buf[end_at - 1] == '\r')
                                end_at--;
                        if (end_at <= start)
                                continue;
                        tab = start;
                        while (tab < end_at && old_buf[tab] != '\t')
                                tab++;
                        if (tab - start == plen && memory_compare_ascii_case(old_buf + start, provider, plen) == 0)
                                continue;
                        old_buf[end_at] = 0;
                        string_append_bounded((string_address)new_buf, (string_address)(old_buf + start), sizeof(new_buf));
                        string_append_bounded((string_address)new_buf, (string_address) "\n", sizeof(new_buf));
                }
        }
        if (secret && secret[0])
        {
                string_append_bounded((string_address)new_buf, (string_address)provider, sizeof(new_buf));
                string_append_bounded((string_address)new_buf, (string_address) "\t", sizeof(new_buf));
                string_append_bounded((string_address)new_buf, (string_address)secret, sizeof(new_buf));
                string_append_bounded((string_address)new_buf, (string_address) "\n", sizeof(new_buf));
        }
        ok = ai_write_atomic(AI_KEYS_FILE, new_buf, string_length((string_address)new_buf), 0600);
        memory_wipe(old_buf, sizeof(old_buf));
        memory_wipe(new_buf, sizeof(new_buf));
        return ok;
}

static positive ai_providers_load_file(const char address_to path, unsigned char tier, struct ai_provider address_to out, positive cap)
{
        p8 buf[8192];
        bipolar got;
        positive count = 0;
        if (!out || !cap)
                return 0;
        got = file_slurp_regular_at(AT_FDCWD, (string_address)path, buf, sizeof(buf), O_NOFOLLOW);
        if (got <= 0)
                return 0;
        for (positive at = 0; at < (positive)got && count < cap;)
        {
                positive start = at, end_at;
                const char address_to fields[5] = {null, null, null, null, null};
                positive nf = 0;
                while (at < (positive)got && buf[at] != '\n')
                        at++;
                end_at = at;
                if (at < (positive)got)
                        at++;
                while (end_at > start && buf[end_at - 1] == '\r')
                        end_at--;
                if (end_at <= start || buf[start] == '#')
                        continue;
                buf[end_at] = 0;
                fields[nf++] = (const char address_to)(buf + start);
                for (positive k = start; k < end_at && nf < 5; k++)
                {
                        if (buf[k] == '\t')
                        {
                                buf[k] = 0;
                                fields[nf++] = (const char address_to)(buf + k + 1);
                        }
                }
                if (nf < 3 || !fields[0][0] || !fields[2][0])
                        continue;
                {
                        struct ai_provider address_to p = &out[count];
                        memory_zero(p, sizeof(*p));
                        p->tier = tier;
                        if (!ai_dialect_parse(fields[1], &p->dialect))
                                p->dialect = AI_DIALECT_OPENAI;
                        ai_sanitize_copy(p->name, sizeof(p->name), fields[0]);
                        ai_sanitize_copy(p->endpoint, sizeof(p->endpoint), fields[2]);
                        if (nf >= 4 && fields[3][0])
                                ai_sanitize_copy(p->default_model, sizeof(p->default_model), fields[3]);
                        if (nf >= 5 && fields[4][0])
                                ai_sanitize_copy(p->flags, sizeof(p->flags), fields[4]);
                        count++;
                }
        }
        if (tier == AI_TIER_EXTERNAL)
                ai_keys_mark(out, count);
        return count;
}

static b32 ai_providers_save(const struct ai_provider address_to list, positive count)
{
        char buf[8192];
        buf[0] = 0;
        for (positive i = 0; i < count && i < AI_MAX_PROVIDERS; i++)
        {
                string_append_bounded((string_address)buf, (string_address)list[i].name, sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "\t", sizeof(buf));
                string_append_bounded((string_address)buf, (string_address)ai_dialect_name(list[i].dialect), sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "\t", sizeof(buf));
                string_append_bounded((string_address)buf, (string_address)list[i].endpoint, sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "\t", sizeof(buf));
                string_append_bounded((string_address)buf, (string_address)list[i].default_model, sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "\t", sizeof(buf));
                string_append_bounded((string_address)buf, (string_address)list[i].flags, sizeof(buf));
                string_append_bounded((string_address)buf, (string_address) "\n", sizeof(buf));
        }
        return ai_write_atomic(AI_PROVIDERS_FILE, buf, string_length((string_address)buf), 0644);
}

static b32 ai_port_listening(unsigned short port)
{
        char buf[8192];
        bipolar fd = system_open_at_mode(AT_FDCWD, (string_address) "/proc/net/tcp", O_RDONLY | O_CLOEXEC, 0);
        bipolar got;
        char needle[10];
        static const char hex[] = "0123456789ABCDEF";

        if (fd < 0 || !port)
                return false;
        got = system_call_3(syscall(read), (positive)fd, (positive)buf, sizeof(buf) - 1);
        system_close(fd);
        if (got <= 0)
                return false;
        buf[got] = 0;
        needle[0] = ':';
        needle[1] = hex[(port >> 12) & 15];
        needle[2] = hex[(port >> 8) & 15];
        needle[3] = hex[(port >> 4) & 15];
        needle[4] = hex[port & 15];
        needle[5] = ' ';
        needle[6] = 0;
        for (positive i = 0; i < (positive)got;)
        {
                positive line_end = i;
                while (line_end < (positive)got && buf[line_end] != '\n')
                        line_end++;
                // Check local_address has :PORT and state (4th token) is "0A" (TCP_LISTEN).
                if (memory_search_ascii_case(buf + i, line_end - i, needle, 6) &&
                    memory_search_ascii_case(buf + i, line_end - i, " 0A ", 4))
                        return true;
                i = line_end + 1;
        }
        return false;
}

static fn ai_discover(struct ai_inventory address_to out)
{
        static const struct
        {
                const char address_to label;
                const char address_to bin;
                const char address_to comm;
                const char address_to endpoint;
                unsigned short port;
        } servers[] = {
            {"Ollama", "ollama", "ollama", "http://127.0.0.1:11434", 11434},
            {"llama.cpp server", "llama-server", "llama-server", "http://127.0.0.1:8080", 8080},
            {"vLLM", "vllm", "vllm", "http://127.0.0.1:8000", 8000},
            {"LocalAI", "local-ai", "local-ai", "http://127.0.0.1:8080", 8080},
            {"LM Studio", "lms", "lmstudio", "http://127.0.0.1:1234", 1234},
            {"Bionic", "bionic", "bionic", "http://127.0.0.1:1235", 1235},
            {"KoboldCpp", "koboldcpp", "koboldcpp", "http://127.0.0.1:5001", 5001},
            {"TabbyAPI", "tabbyapi", "tabbyapi", "http://127.0.0.1:5000", 5000},
            {"Jan", "jan", "jan", "http://127.0.0.1:1337", 1337},
            {"Ramalama", "ramalama", "ramalama", "http://127.0.0.1:8080", 8080},
            {"ComfyUI", "comfyui", "comfyui", "http://127.0.0.1:8188", 8188},
        };
        static const struct { const char address_to label, address_to bin; } cli_apps[] = {
            {"Aider", "aider"}, {"Claude Code", "claude"}, {"Codex", "codex"}, {"Goose", "goose"}, {"Mods", "mods"},
            {"OpenCode", "opencode"}, {"Strata", "strata"}, {"Gemini CLI", "gemini"}, {"Fabric", "fabric"}, {"LLM", "llm"}, {"Qwen Code", "qwen"},
        };
        const char address_to comms[sizeof(servers) / sizeof(servers[0])];
        const char address_to home = (const char address_to)getenv((string_address) "HOME");
        unsigned int running;
        char path[AI_PATH_MAX];

        if (!out)
                return;
        memory_zero(out, sizeof(*out));

        for (positive s = 0; s < sizeof(servers) / sizeof(servers[0]); s++)
                comms[s] = servers[s].comm;
        running = ai_running_servers(comms, sizeof(servers) / sizeof(servers[0]));
        for (positive s = 0; s < sizeof(servers) / sizeof(servers[0]) && out->server_count < AI_MAX_SERVERS; s++)
        {
                b32 up = (running & (1u << s)) != 0 || ai_port_listening(servers[s].port);
                b32 found = ai_bin_find(servers[s].bin, home, path, sizeof(path));
                struct ai_server address_to sv;
                if (!up && !found)
                        continue;
                sv = &out->servers[out->server_count++];
                string_copy_bounded((string_address)sv->name, (string_address)servers[s].label, sizeof(sv->name));
                string_copy_bounded((string_address)sv->bin, (string_address)(found ? path : up ? servers[s].endpoint : "/proc"), sizeof(sv->bin));
                string_copy_bounded((string_address)sv->endpoint, (string_address)servers[s].endpoint, sizeof(sv->endpoint));
                sv->port = servers[s].port;
                sv->running = up;
        }

        if (home && home[0] == '/' && string_length((string_address)home) < AI_PATH_MAX)
        {
                static const char address_to const home_model_dirs[] = {
                    "models", ".lmstudio/models", ".cache/lm-studio/models", ".jan/models", "jan/models",
                    ".local/share/nomic.ai/GPT4All", ".config/Msty/models", ".cache/llama.cpp",
                };
                if (path_join((p8 address_to)path, sizeof(path), (string_address)home, (string_address) ".ollama/models/manifests/registry.ollama.ai/library") < sizeof(path) - 1)
                        ai_scan_ollama(path, out);
                if (path_join((p8 address_to)path, sizeof(path), (string_address)home, (string_address) ".cache/huggingface/hub") < sizeof(path) - 1)
                        ai_scan_hf(path, out);
                for (positive d = 0; d < sizeof(home_model_dirs) / sizeof(home_model_dirs[0]); d++)
                        if (path_join((p8 address_to)path, sizeof(path), (string_address)home, (string_address)home_model_dirs[d]) < sizeof(path) - 1)
                                ai_scan_files(path, out);
        }
        ai_scan_ollama("/var/lib/ollama/.ollama/models/manifests/registry.ollama.ai/library", out);
        ai_scan_ollama("/usr/share/ollama/.ollama/models/manifests/registry.ollama.ai/library", out);
        ai_scan_files("/var/lib/ollama/models", out);
        ai_scan_files("/var/lib/local-ai/models", out);

#if MOONWATER_UI_ANY
        {
                static const char address_to const app_terms[] = {
                    "lmstudio", "lm studio", "lm-studio", "bionic", "strata", "opencode", "jan", "gpt4all", "ollama",
                    "open-webui", "open webui", "anythingllm", "anything-llm", "msty", "kobold", "comfyui", "automatic1111",
                    "sillytavern", "alpaca", "chatbox", "pinokio", "aider", "claude", "chatgpt", "cursor", "windsurf",
                    "cherrystudio", "cherry-studio", "zed", "cline",
                };
                if (!ui_apps.read)
                        ui_apps_read();
                for (int a = 0; a < ui_apps.count && out->app_count < AI_MAX_APPS; a++)
                {
                        const struct ui_app_entry address_to app = &ui_apps.app[a];
                        b32 match = false;
                        struct ai_app address_to dst;
                        if (app->kit || memory_search_ascii_case(app->id, string_length((string_address)app->id), "steam_app_", 10))
                                continue;
                        for (positive t = 0; t < sizeof(app_terms) / sizeof(app_terms[0]) && !match; t++)
                        {
                                positive tlen = string_length((string_address)app_terms[t]);
                                const char address_to fields[3] = {app->id, app->name, app->words};
                                for (positive f = 0; f < 3 && !match; f++)
                                {
                                        positive flen = string_length((string_address)fields[f]);
                                        const char address_to base = fields[f];
                                        const char address_to cur = base;
                                        while (cur < base + flen)
                                        {
                                                const char address_to hit = (const char address_to)memory_search_ascii_case(
                                                    (const address_any)cur, (positive)(base + flen - cur), app_terms[t], tlen);
                                                if (!hit)
                                                        break;
                                                {
                                                        unsigned char before = hit > base ? (unsigned char)hit[-1] : 0;
                                                        unsigned char after = (hit + tlen < base + flen) ? (unsigned char)hit[tlen] : 0;
                                                        b32 b_alnum = (before >= 'a' && before <= 'z') || (before >= 'A' && before <= 'Z') || (before >= '0' && before <= '9');
                                                        b32 a_alnum = (after >= 'a' && after <= 'z') || (after >= 'A' && after <= 'Z') || (after >= '0' && after <= '9');
                                                        if (!b_alnum && !a_alnum)
                                                        {
                                                                match = true;
                                                                break;
                                                        }
                                                }
                                                cur = hit + 1;
                                        }
                                }
                        }
                        if (!match)
                                continue;
                        dst = &out->apps[out->app_count++];
                        ai_sanitize_copy(dst->name, sizeof(dst->name), app->name[0] ? app->name : app->id);
                        string_copy_bounded((string_address)dst->kind, (string_address) "App", sizeof(dst->kind));
                        ai_sanitize_copy(dst->launch, sizeof(dst->launch), app->launch[0] ? app->launch : app->source);
                }
        }
#endif
        for (positive c = 0; c < sizeof(cli_apps) / sizeof(cli_apps[0]) && out->app_count < AI_MAX_APPS; c++)
        {
                if (ai_bin_find(cli_apps[c].bin, home, path, sizeof(path)))
                {
                        struct ai_app address_to dst = &out->apps[out->app_count++];
                        string_copy_bounded((string_address)dst->name, (string_address)cli_apps[c].label, sizeof(dst->name));
                        string_copy_bounded((string_address)dst->kind, (string_address) "CLI", sizeof(dst->kind));
                        string_copy_bounded((string_address)dst->launch, (string_address)path, sizeof(dst->launch));
                }
        }

        ai_policy_load(&out->policy);
        out->peer_count = ai_providers_load_file(AI_PEERS_CACHE, AI_TIER_PEER, out->peers, AI_MAX_PROVIDERS);
        for (positive p = 0; p < out->peer_count && out->model_count < AI_MAX_MODELS; p++)
        {
                if (out->peers[p].default_model[0])
                        ai_add_model(out, out->peers[p].default_model, out->peers[p].name, "peer", out->peers[p].endpoint);
        }
        out->external_count = ai_providers_load_file(AI_PROVIDERS_FILE, AI_TIER_EXTERNAL, out->externals, AI_MAX_PROVIDERS);
        for (positive e = 0; e < out->external_count && out->model_count < AI_MAX_MODELS; e++)
        {
                if (out->externals[e].default_model[0])
                        ai_add_model(out, out->externals[e].default_model, out->externals[e].name, "remote", out->externals[e].endpoint);
        }
}

static b32 ai_route_pick(const struct ai_inventory address_to inv, const char address_to want_model,
                         unsigned char max_tier, struct ai_route address_to out)
{
        const struct ai_server address_to srv = null;
        const struct ai_provider address_to ext = null;
        const struct ai_model address_to mdl = null;
        const char address_to eff_model = want_model;
        unsigned char eff_tier;
        positive scount, pcount, ecount, mcount;

        if (!out)
                return false;
        memory_zero(out, sizeof(*out));
        if (!inv)
                return false;

        eff_tier = max_tier < inv->policy.max_tier ? max_tier : inv->policy.max_tier;
        scount = inv->server_count > AI_MAX_SERVERS ? AI_MAX_SERVERS : inv->server_count;
        pcount = inv->peer_count > AI_MAX_PROVIDERS ? AI_MAX_PROVIDERS : inv->peer_count;
        ecount = inv->external_count > AI_MAX_PROVIDERS ? AI_MAX_PROVIDERS : inv->external_count;
        mcount = inv->model_count > AI_MAX_MODELS ? AI_MAX_MODELS : inv->model_count;

        if ((!eff_model || !eff_model[0]) && inv->policy.default_model[0])
                eff_model = inv->policy.default_model;
        if (eff_model && eff_model[0])
        {
                positive wlen = string_length((string_address)eff_model);
                for (positive a = 0; a < inv->policy.alias_count && a < AI_MAX_ALIASES; a++)
                {
                        if (string_length((string_address)inv->policy.aliases[a].name) == wlen &&
                            memory_compare_ascii_case(inv->policy.aliases[a].name, eff_model, wlen) == 0)
                        {
                                eff_model = inv->policy.aliases[a].target;
                                break;
                        }
                }
        }

        if (inv->policy.default_provider[0])
        {
                positive dlen = string_length((string_address)inv->policy.default_provider);
                for (positive s = 0; s < scount; s++)
                        if (string_length((string_address)inv->servers[s].name) == dlen &&
                            memory_compare_ascii_case(inv->servers[s].name, inv->policy.default_provider, dlen) == 0)
                                srv = &inv->servers[s];
                if (!srv && eff_tier >= AI_TIER_PEER)
                        for (positive p = 0; p < pcount; p++)
                                if (string_length((string_address)inv->peers[p].name) == dlen &&
                                    memory_compare_ascii_case(inv->peers[p].name, inv->policy.default_provider, dlen) == 0)
                                        ext = &inv->peers[p];
                if (!srv && !ext && eff_tier >= AI_TIER_EXTERNAL)
                        for (positive e = 0; e < ecount; e++)
                                if (string_length((string_address)inv->externals[e].name) == dlen &&
                                    memory_compare_ascii_case(inv->externals[e].name, inv->policy.default_provider, dlen) == 0)
                                        ext = &inv->externals[e];
        }

        if (!srv && !ext)
        {
                for (positive s = 0; s < scount; s++)
                        if (inv->servers[s].running)
                        {
                                srv = &inv->servers[s];
                                break;
                        }
                if (!srv && scount > 0)
                        srv = &inv->servers[0];
                if (!srv && eff_tier >= AI_TIER_PEER && pcount > 0)
                        ext = &inv->peers[0];
                if (!srv && !ext && eff_tier >= AI_TIER_EXTERNAL && ecount > 0)
                        ext = &inv->externals[0];
        }

        if (eff_model && eff_model[0])
        {
                positive wlen = string_length((string_address)eff_model);
                for (positive m = 0; m < mcount; m++)
                {
                        positive mlen = string_length((string_address)inv->models[m].name);
                        if (mlen == wlen && memory_compare_ascii_case(inv->models[m].name, eff_model, wlen) == 0)
                        {
                                mdl = &inv->models[m];
                                break;
                        }
                }
                if (!mdl)
                {
                        for (positive m = 0; m < mcount; m++)
                        {
                                positive mlen = string_length((string_address)inv->models[m].name);
                                if (memory_search_ascii_case(inv->models[m].name, mlen, eff_model, wlen))
                                {
                                        mdl = &inv->models[m];
                                        break;
                                }
                        }
                }
        }
        if (!mdl && !ext && mcount > 0)
                mdl = &inv->models[0];

        if (srv)
        {
                out->tier = AI_TIER_LOCAL;
                out->dialect = string_equals((string_address)srv->name, (string_address) "Ollama") ? AI_DIALECT_OLLAMA : AI_DIALECT_OPENAI;
                out->server_running = srv->running;
                out->port = srv->port;
                string_copy_bounded((string_address)out->server_name, (string_address)srv->name, sizeof(out->server_name));
                string_copy_bounded((string_address)out->endpoint, (string_address)srv->endpoint, sizeof(out->endpoint));
        }
        else if (ext)
        {
                out->tier = ext->tier;
                out->dialect = ext->dialect;
                out->server_running = true;
                string_copy_bounded((string_address)out->server_name, (string_address)ext->name, sizeof(out->server_name));
                string_copy_bounded((string_address)out->endpoint, (string_address)ext->endpoint, sizeof(out->endpoint));
        }

        if (mdl)
        {
                string_copy_bounded((string_address)out->model, (string_address)mdl->name, sizeof(out->model));
                string_copy_bounded((string_address)out->model_source, (string_address)mdl->source, sizeof(out->model_source));
        }
        else if (eff_model && eff_model[0])
                ai_sanitize_copy(out->model, sizeof(out->model), eff_model);
        else if (ext && ext->default_model[0])
                string_copy_bounded((string_address)out->model, (string_address)ext->default_model, sizeof(out->model));

        out->ready = (srv != null || ext != null || mdl != null);
        return out->ready;
}

static b32 ai_key_load(const char address_to provider, char address_to out, positive cap)
{
        p8 buf[8192];
        bipolar got;
        positive plen;
        b32 found = false;
        if (!provider || !provider[0] || !out || !cap)
                return false;
        out[0] = 0;
        plen = string_length((string_address)provider);
        got = file_slurp_regular_at(AT_FDCWD, (string_address)AI_KEYS_FILE, buf, sizeof(buf), O_NOFOLLOW);
        if (got > 0)
        {
                for (positive at = 0; at < (positive)got;)
                {
                        positive start = at, end_at, tab;
                        while (at < (positive)got && buf[at] != '\n')
                                at++;
                        end_at = at;
                        if (at < (positive)got)
                                at++;
                        while (end_at > start && buf[end_at - 1] == '\r')
                                end_at--;
                        tab = start;
                        while (tab < end_at && buf[tab] != '\t')
                                tab++;
                        if (tab - start == plen && tab + 1 < end_at &&
                            memory_compare_ascii_case(buf + start, provider, plen) == 0)
                        {
                                positive klen = end_at - (tab + 1);
                                if (klen + 1 > cap)
                                        klen = cap - 1;
                                memory_copy(out, buf + tab + 1, klen);
                                out[klen] = 0;
                                found = true;
                                break;
                        }
                }
        }
        memory_wipe(buf, sizeof(buf));
        return found;
}

static b32 ai_parse_ipv4(const char address_to host, p32 address_to out_ip)
{
        p32 ip = 0;
        positive parts = 0;
        if (!host || !host[0] || !out_ip)
                return false;
        if (string_length((string_address)host) == 9 && memory_compare_ascii_case(host, "localhost", 9) == 0)
                return *out_ip = 0x7f000001u, true;
        for (positive i = 0; host[i];)
        {
                positive val = 0, digits = 0;
                while (host[i] >= '0' && host[i] <= '9' && digits < 3)
                        val = val * 10 + (positive)(host[i++] - '0'), digits++;
                if (digits == 0 || val > 255 || parts >= 4)
                        return false;
                ip = (ip << 8) | (p32)val;
                parts++;
                if (host[i] == '.')
                        i++;
                else if (host[i] != 0)
                        return false;
        }
        if (parts != 4)
                return false;
        *out_ip = ip;
        return true;
}

static b32 ai_parse_url(const char address_to url, char address_to host, positive hcap, unsigned short address_to port)
{
        positive at = 0, h = 0;
        unsigned short def_port = 80;
        if (!url || !host || !hcap || !port)
                return false;
        if (memory_compare_ascii_case(url, "http://", 7) == 0)
                at = 7, def_port = 80;
        else if (memory_compare_ascii_case(url, "https://", 8) == 0)
                at = 8, def_port = 443;
        else
                return false;
        while (url[at] && url[at] != ':' && url[at] != '/' && h + 1 < hcap)
                host[h++] = url[at++];
        host[h] = 0;
        if (h == 0)
                return false;
        *port = def_port;
        if (url[at] == ':')
        {
                positive p = 0;
                at++;
                while (url[at] >= '0' && url[at] <= '9' && p < 65536)
                        p = p * 10 + (positive)(url[at++] - '0');
                if (p == 0 || p > 65535)
                        return false;
                *port = (unsigned short)p;
        }
        return true;
}

static fn ai_send_http(b32 fd, const char address_to status, const char address_to body)
{
        char hdr[256];
        char len_str[24];
        positive blen = string_length((string_address)body);
        positive n = blen, r = 0, li = 0;
        char rev[24];
        if (n == 0)
                len_str[li++] = '0';
        else
        {
                while (n > 0 && r < sizeof(rev))
                        rev[r++] = (char)('0' + (n % 10)), n /= 10;
                while (r > 0 && li + 1 < sizeof(len_str))
                        len_str[li++] = rev[--r];
        }
        len_str[li] = 0;
        hdr[0] = 0;
        string_append_bounded((string_address)hdr, (string_address) "HTTP/1.1 ", sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address)status, sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address) "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: ", sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address)len_str, sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address) "\r\n\r\n", sizeof(hdr));
        (void)system_write_all((positive)fd, hdr, string_length((string_address)hdr));
        if (blen)
                (void)system_write_all((positive)fd, body, blen);
}

static fn ai_json_extract_model(const char address_to body, positive body_len, char address_to out, positive cap)
{
        const char address_to hit;
        positive at, w = 0;
        if (!out || !cap)
                return;
        out[0] = 0;
        if (!body || body_len < 10)
                return;
        hit = (const char address_to)memory_search_ascii_case(body, body_len, "\"model\"", 7);
        if (!hit)
                return;
        at = (positive)(hit - body) + 7;
        while (at < body_len && (body[at] == ' ' || body[at] == '\t' || body[at] == ':'))
                at++;
        if (at >= body_len || body[at] != '"')
                return;
        at++;
        while (at < body_len && body[at] != '"' && w + 1 < cap)
                out[w++] = body[at++];
        out[w] = 0;
}

static b32 ai_proxy_upstream(b32 client_fd, const struct ai_route address_to rt, const char address_to body, positive body_len)
{
        char host[128];
        unsigned short port = 0;
        p32 ip = 0;
        bipolar up;
        char key[256];
        char hdr[1024];
        char len_str[24];
        char chunk[4096];
        const char address_to target_path = rt->dialect == AI_DIALECT_ANTHROPIC ? "/v1/messages" : "/v1/chat/completions";
        positive n = body_len, r = 0, li = 0;
        char rev[24];

        if (!ai_parse_url(rt->endpoint, host, sizeof(host), &port) || !ai_parse_ipv4(host, &ip))
                return false;
        up = http_stream_open(ip, port, 30);
        if (up < 0)
                return false;

        if (n == 0)
                len_str[li++] = '0';
        else
        {
                while (n > 0 && r < sizeof(rev))
                        rev[r++] = (char)('0' + (n % 10)), n /= 10;
                while (r > 0 && li + 1 < sizeof(len_str))
                        len_str[li++] = rev[--r];
        }
        len_str[li] = 0;

        hdr[0] = 0;
        string_append_bounded((string_address)hdr, (string_address) "POST ", sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address)target_path, sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address) " HTTP/1.1\r\nHost: ", sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address)host, sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address) "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: ", sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address)len_str, sizeof(hdr));
        string_append_bounded((string_address)hdr, (string_address) "\r\n", sizeof(hdr));
        if (ai_key_load(rt->server_name, key, sizeof(key)))
        {
                if (rt->dialect == AI_DIALECT_ANTHROPIC)
                {
                        string_append_bounded((string_address)hdr, (string_address) "x-api-key: ", sizeof(hdr));
                        string_append_bounded((string_address)hdr, (string_address)key, sizeof(hdr));
                        string_append_bounded((string_address)hdr, (string_address) "\r\nanthropic-version: 2023-06-01\r\n", sizeof(hdr));
                }
                else
                {
                        string_append_bounded((string_address)hdr, (string_address) "Authorization: Bearer ", sizeof(hdr));
                        string_append_bounded((string_address)hdr, (string_address)key, sizeof(hdr));
                        string_append_bounded((string_address)hdr, (string_address) "\r\n", sizeof(hdr));
                }
                memory_wipe(key, sizeof(key));
        }
        string_append_bounded((string_address)hdr, (string_address) "\r\n", sizeof(hdr));
        (void)system_write_all((positive)up, hdr, string_length((string_address)hdr));
        memory_wipe(hdr, sizeof(hdr));
        if (body_len)
                (void)system_write_all((positive)up, body, body_len);

        for (;;)
        {
                bipolar got = socket_receive((b32)up, chunk, sizeof(chunk), 0, null, null);
                if (got <= 0)
                        break;
                if (system_write_all((positive)client_fd, chunk, (positive)got) != got)
                        break;
        }
        socket_close((b32)up);
        return true;
}

/* The most one request may hold: an eighth of physical memory (sysinfo keeps
   totalram at byte 32 and mem_unit at byte 104), so a local client that
   never stops sending is refused, not followed into the swap. */
static positive ai_request_most(void)
{
        p64 info[14];

        memory_fill(info, 0, sizeof(info));
        if (system_call_1(syscall(sysinfo), (positive)info) != 0)
                return (positive)1 << 30;

        positive unit = (p32)info[13] ? (p32)info[13] : 1;

        return info[4] / 8 * unit;
}

/* One text appended to a buffer that grows; false once it cannot. */
static bool ai_text_add(p8 address_to address_to text, positive address_to room,
                        positive address_to used, string_address piece)
{
        positive length = string_length(piece);

        if (*used + length + 1 > *room &&
            !memory_reserve((address_any address_to)text, room, *used, *used + length + 1, 1, 8192))
                return false;
        memory_copy(*text + *used, piece, length);
        *used += length;
        (*text)[*used] = end;
        return true;
}

/* The request whole, however many segments it came in: the head up to its
   blank line, then as much body as its Content-Length says. The buffer
   grows with what arrives, never ahead of it, so a length that is claimed
   and not sent costs nothing. A request with no Content-Length is what came
   with its head. */
static fn ai_serve_client(b32 client_fd)
{
        static struct ai_inventory inv;
        p8 address_to req = null;
        positive room = 0;
        positive got = 0;
        positive want = 0;
        positive most = ai_request_most();
        bipolar hdr_end = -1;
        const char address_to refused = null;

        (void)network_stream_timeout(client_fd, 15, 0);
        for (;;)
        {
                if (got + 1 >= most)
                {
                        refused = "413 Content Too Large";
                        break;
                }
                if (room - got < 4096 + 1 &&
                    !memory_reserve((address_any address_to)&req, &room, got, got + 4096 + 1, 1, 16384))
                {
                        refused = "503 Service Unavailable";
                        break;
                }

                positive ask = room - got - 1;

                if (hdr_end >= 0 && want - got < ask)
                        ask = want - got;

                bipolar r = socket_receive(client_fd, req + got, ask, 0, null, null);

                if (r <= 0)
                        break;
                got += (positive)r;
                req[got] = end;
                if (hdr_end < 0)
                {
                        hdr_end = http_parse_header_end(req, got);
                        if (hdr_end < 0)
                                continue;

                        positive length = 0;
                        string_address field = http_header(req, (positive)hdr_end,
                                                           (string_address) "Content-Length",
                                                           address_of length, null);
                        positive body = 0;

                        for (positive i = 0; field && i < length; i++)
                        {
                                if (field[i] < '0' || field[i] > '9' || body > (positive_max - 9) / 10)
                                {
                                        refused = "400 Bad Request";
                                        break;
                                }
                                body = body * 10 + (positive)(field[i] - '0');
                        }
                        if (refused)
                                break;
                        if (body >= most)
                        {
                                refused = "413 Content Too Large";
                                break;
                        }
                        want = (positive)hdr_end + body;
                }
                if (got >= want)
                        break;
        }
        if (!refused && (hdr_end <= 0 || got < want))
                refused = "400 Bad Request";
        if (refused)
        {
                ai_send_http(client_fd, refused,
                             refused[0] == '4' && refused[2] == '3' ? "{\"error\":\"request too large\"}\n"
                             : refused[0] == '5' ? "{\"error\":\"out of memory\"}\n"
                                                 : "{\"error\":\"malformed request\"}\n");
                memory_release((address_any address_to)&req, &room, &got, 1);
                return;
        }

        if (memory_compare_ascii_case(req, "GET /health ", 12) == 0)
                ai_send_http(client_fd, "200 OK", "{\"status\":\"ok\"}\n");
        else if (memory_compare_ascii_case(req, "GET /v1/models ", 15) == 0)
        {
                p8 address_to json = null;
                positive json_room = 0;
                positive json_used = 0;
                bool ok;

                ai_discover(&inv);
                ok = ai_text_add(&json, &json_room, &json_used, "{\"object\":\"list\",\"data\":[");
                for (positive m = 0; ok && m < inv.model_count; m++)
                        ok = (m == 0 || ai_text_add(&json, &json_room, &json_used, ",")) &&
                             ai_text_add(&json, &json_room, &json_used, "{\"id\":\"") &&
                             ai_text_add(&json, &json_room, &json_used, (string_address)inv.models[m].name) &&
                             ai_text_add(&json, &json_room, &json_used, "\",\"object\":\"model\",\"owned_by\":\"") &&
                             ai_text_add(&json, &json_room, &json_used, (string_address)inv.models[m].source) &&
                             ai_text_add(&json, &json_room, &json_used, "\"}");
                ok = ok && ai_text_add(&json, &json_room, &json_used, "]}\n");
                if (ok)
                        ai_send_http(client_fd, "200 OK", (const char address_to)json);
                else
                        ai_send_http(client_fd, "503 Service Unavailable", "{\"error\":\"out of memory\"}\n");
                memory_release((address_any address_to)&json, &json_room, &json_used, 1);
        }
        else if (memory_compare_ascii_case(req, "POST /v1/chat/completions ", 26) == 0)
        {
                struct ai_route rt;
                char want_model[AI_NAME_MAX];
                const char address_to body = (const char address_to)req + hdr_end;
                positive body_len = got - (positive)hdr_end;

                ai_json_extract_model(body, body_len, want_model, sizeof(want_model));
                ai_discover(&inv);
                if (!ai_route_pick(&inv, want_model[0] ? want_model : null, AI_TIER_EXTERNAL, &rt))
                        ai_send_http(client_fd, "503 Service Unavailable", "{\"error\":\"no ai route available\"}\n");
                else if (!ai_proxy_upstream(client_fd, &rt, body, body_len))
                        ai_send_http(client_fd, "502 Bad Gateway", "{\"error\":\"upstream unreachable\"}\n");
        }
        else
                ai_send_http(client_fd, "404 Not Found", "{\"error\":\"not found\"}\n");
        memory_release((address_any address_to)&req, &room, &got, 1);
}

static b32 ai_serve(unsigned short port)
{
        bipolar srv = socket_new(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        b32 one = 1;
        socket_address_internet here = {
            .family = AF_INET,
            .port = network_order_16(port),
            .host = network_order_32(0x7f000001u),
        };
        if (srv < 0)
                return host_refuse("ai: cannot create gateway socket\n");
        (void)socket_option_set((b32)srv, SOL_SOCKET, SO_REUSEADDR, address_of one, sizeof(one));
        if (socket_bind((b32)srv, address_of here, sizeof(here)) < 0 || socket_listen((b32)srv, 16) < 0)
        {
                socket_close((b32)srv);
                return host_refuse("ai: cannot bind 127.0.0.1:%u\n", (unsigned int)port);
        }
        host_say(log, "ai: listening on http://127.0.0.1:%u\n", (unsigned int)port);
        for (;;)
        {
                bipolar cfd = socket_accept((b32)srv, null, null, SOCK_CLOEXEC);
                if (cfd < 0)
                        continue;
                ai_serve_client((b32)cfd);
                socket_close((b32)cfd);
        }
}

static b32 host_ai(string_address address_to arguments, positive count)
{
        static struct ai_inventory inv;
        const char address_to sub = count > 2 ? (const char address_to)arguments[2] : "list";

        if (string_equals((string_address)sub, (string_address) "list") ||
            string_equals((string_address)sub, (string_address) "status"))
        {
                struct ai_route rt;
                ai_discover(&inv);
                host_say(log, "policy\tmax_tier=%s\tgateway_port=%u\tdefault_provider=%s\tdefault_model=%s\n",
                         ai_tier_name(inv.policy.max_tier), (unsigned int)inv.policy.gateway_port,
                         inv.policy.default_provider[0] ? inv.policy.default_provider : "-",
                         inv.policy.default_model[0] ? inv.policy.default_model : "-");
                for (positive s = 0; s < inv.server_count; s++)
                        host_say(log, "server\t%s\t%s\t%s\t%s\n", inv.servers[s].name,
                                 inv.servers[s].running ? "running" : "installed", inv.servers[s].endpoint, inv.servers[s].bin);
                for (positive p = 0; p < inv.peer_count; p++)
                        host_say(log, "peer\t%s\t%s\t%s\t%s\n", inv.peers[p].name,
                                 ai_dialect_name(inv.peers[p].dialect), inv.peers[p].endpoint,
                                 inv.peers[p].default_model[0] ? inv.peers[p].default_model : "-");
                for (positive e = 0; e < inv.external_count; e++)
                        host_say(log, "external\t%s\t%s\t%s\t%s\t%s\n", inv.externals[e].name,
                                 ai_dialect_name(inv.externals[e].dialect), inv.externals[e].endpoint,
                                 inv.externals[e].default_model[0] ? inv.externals[e].default_model : "-",
                                 inv.externals[e].has_key ? "key" : "nokey");
                for (positive m = 0; m < inv.model_count; m++)
                        host_say(log, "model\t%s\t%s\t%s\n", inv.models[m].name, inv.models[m].source, inv.models[m].state);
                if (ai_route_pick(&inv, null, AI_TIER_EXTERNAL, &rt))
                        host_say(log, "route\t%s\t%s\t%s\t%s\t%s\n", ai_tier_name(rt.tier),
                                 rt.server_name[0] ? rt.server_name : "-", ai_dialect_name(rt.dialect),
                                 rt.endpoint[0] ? rt.endpoint : "-", rt.model[0] ? rt.model : "-");
                return 0;
        }
        if (string_equals((string_address)sub, (string_address) "route"))
        {
                struct ai_route rt;
                const char address_to want = null;
                unsigned char max_tier = AI_TIER_EXTERNAL;
                for (positive i = 3; i < count; i++)
                {
                        if (string_equals(arguments[i], (string_address) "--local"))
                                max_tier = AI_TIER_LOCAL;
                        else if (string_equals(arguments[i], (string_address) "--peer"))
                                max_tier = AI_TIER_PEER;
                        else if (string_equals(arguments[i], (string_address) "--external"))
                                max_tier = AI_TIER_EXTERNAL;
                        else if (!want)
                                want = (const char address_to)arguments[i];
                }
                ai_discover(&inv);
                if (!ai_route_pick(&inv, want, max_tier, &rt))
                        return host_refuse("ai: no route available\n");
                host_say(log, "tier=%s\tserver=%s\tdialect=%s\tendpoint=%s\tmodel=%s\trunning=%s\n",
                         ai_tier_name(rt.tier), rt.server_name[0] ? rt.server_name : "-",
                         ai_dialect_name(rt.dialect), rt.endpoint[0] ? rt.endpoint : "-",
                         rt.model[0] ? rt.model : "-", rt.server_running ? "yes" : "no");
                return 0;
        }
        if (string_equals((string_address)sub, (string_address) "policy"))
        {
                struct ai_policy p;
                ai_policy_load(&p);
                if (count < 4)
                {
                        host_say(log, "max_tier=%s\tgateway_port=%u\tdefault_provider=%s\tdefault_model=%s\n",
                                 ai_tier_name(p.max_tier), (unsigned int)p.gateway_port,
                                 p.default_provider[0] ? p.default_provider : "-",
                                 p.default_model[0] ? p.default_model : "-");
                        return 0;
                }
                if (!ai_tier_parse((const char address_to)arguments[3], &p.max_tier))
                        return host_refuse("usage: moonwater ai policy [local|peer|external]\n");
                if (!ai_policy_save(&p))
                        return host_refuse("ai: cannot write policy\n");
                return 0;
        }
        if (string_equals((string_address)sub, (string_address) "default"))
        {
                struct ai_policy p;
                if (count < 4 || !ai_field_clean((const char address_to)arguments[3]))
                        return host_refuse("usage: moonwater ai default NAME [MODEL]\n");
                ai_policy_load(&p);
                ai_sanitize_copy(p.default_provider, sizeof(p.default_provider), (const char address_to)arguments[3]);
                if (count >= 5)
                        ai_sanitize_copy(p.default_model, sizeof(p.default_model), (const char address_to)arguments[4]);
                if (!ai_policy_save(&p))
                        return host_refuse("ai: cannot write policy\n");
                return 0;
        }
        if (string_equals((string_address)sub, (string_address) "add"))
        {
                struct ai_provider list[AI_MAX_PROVIDERS];
                positive n, idx;
                unsigned char dialect;
                const char address_to name;
                const char address_to url;
                const char address_to model = "";
                const char address_to key = null;
                if (count < 6)
                        return host_refuse("usage: moonwater ai add NAME DIALECT URL [--key KEY] [--model MODEL]\n");
                name = (const char address_to)arguments[3];
                url = (const char address_to)arguments[5];
                if (!ai_field_clean(name) || !ai_field_clean(url) || !ai_dialect_parse((const char address_to)arguments[4], &dialect))
                        return host_refuse("ai: invalid name, dialect (openai|ollama|anthropic|gemini), or url\n");
                if (memory_compare_ascii_case(url, "http://", 7) != 0 && memory_compare_ascii_case(url, "https://", 8) != 0)
                        return host_refuse("ai: url must start with http:// or https://\n");
                for (positive i = 6; i + 1 < count; i += 2)
                {
                        if (string_equals(arguments[i], (string_address) "--key"))
                                key = (const char address_to)arguments[i + 1];
                        else if (string_equals(arguments[i], (string_address) "--model"))
                                model = (const char address_to)arguments[i + 1];
                }
                n = ai_providers_load_file(AI_PROVIDERS_FILE, AI_TIER_EXTERNAL, list, AI_MAX_PROVIDERS);
                idx = n;
                for (positive i = 0; i < n; i++)
                        if (string_length((string_address)list[i].name) == string_length((string_address)name) &&
                            memory_compare_ascii_case(list[i].name, name, string_length((string_address)name)) == 0)
                                idx = i;
                if (idx >= AI_MAX_PROVIDERS)
                        return host_refuse("ai: too many providers\n");
                if (idx == n)
                        n++;
                memory_zero(&list[idx], sizeof(list[idx]));
                list[idx].tier = AI_TIER_EXTERNAL;
                list[idx].dialect = dialect;
                ai_sanitize_copy(list[idx].name, sizeof(list[idx].name), name);
                ai_sanitize_copy(list[idx].endpoint, sizeof(list[idx].endpoint), url);
                if (model[0] && ai_field_clean(model))
                        ai_sanitize_copy(list[idx].default_model, sizeof(list[idx].default_model), model);
                if (!ai_providers_save(list, n))
                        return host_refuse("ai: cannot save providers\n");
                if (key && ai_field_clean(key) && !ai_key_set(name, key))
                        return host_refuse("ai: cannot save key\n");
                return 0;
        }
        if (string_equals((string_address)sub, (string_address) "remove"))
        {
                struct ai_provider list[AI_MAX_PROVIDERS];
                positive n, out_n = 0;
                const char address_to name;
                if (count < 4)
                        return host_refuse("usage: moonwater ai remove NAME\n");
                name = (const char address_to)arguments[3];
                n = ai_providers_load_file(AI_PROVIDERS_FILE, AI_TIER_EXTERNAL, list, AI_MAX_PROVIDERS);
                for (positive i = 0; i < n; i++)
                {
                        if (string_length((string_address)list[i].name) == string_length((string_address)name) &&
                            memory_compare_ascii_case(list[i].name, name, string_length((string_address)name)) == 0)
                                continue;
                        if (out_n != i)
                                list[out_n] = list[i];
                        out_n++;
                }
                if (out_n == n)
                        return host_refuse("ai: provider not found\n");
                if (!ai_providers_save(list, out_n))
                        return host_refuse("ai: cannot save providers\n");
                (void)ai_key_set(name, "");
                return 0;
        }
        if (string_equals((string_address)sub, (string_address) "env"))
        {
                struct ai_policy p;
                unsigned short port;
                ai_policy_load(&p);
                port = p.gateway_port ? p.gateway_port : AI_DEFAULT_GATEWAY_PORT;
                host_say(log, "export OPENAI_BASE_URL=\"http://127.0.0.1:%u/v1\"\n", (unsigned int)port);
                host_say(log, "export OPENAI_API_KEY=\"moonwater\"\n");
                host_say(log, "export ANTHROPIC_BASE_URL=\"http://127.0.0.1:%u\"\n", (unsigned int)port);
                host_say(log, "export OLLAMA_HOST=\"http://127.0.0.1:%u\"\n", (unsigned int)port);
                if (p.default_model[0])
                        host_say(log, "export OPENAI_MODEL=\"%s\"\n", p.default_model);
                return 0;
        }
        if (string_equals((string_address)sub, (string_address) "serve"))
        {
                struct ai_policy p;
                unsigned short port;
                ai_policy_load(&p);
                port = p.gateway_port ? p.gateway_port : AI_DEFAULT_GATEWAY_PORT;
                for (positive i = 3; i + 1 < count; i += 2)
                {
                        if (string_equals(arguments[i], (string_address) "--listen"))
                        {
                                const char address_to s = (const char address_to)arguments[i + 1];
                                const char address_to colon = s;
                                positive v = 0;
                                while (*colon && *colon != ':')
                                        colon++;
                                if (*colon == ':')
                                        colon++;
                                else
                                        colon = s;
                                while (*colon >= '0' && *colon <= '9' && v < 65536)
                                        v = v * 10 + (positive)(*colon++ - '0');
                                if (v >= 1024 && v <= 65535)
                                        port = (unsigned short)v;
                        }
                }
                return ai_serve(port);
        }
        return host_refuse("usage: moonwater ai [status|list|route|add|remove|default|policy|serve]\n");
}

#endif // MOONWATER_AI_INCLUDED
