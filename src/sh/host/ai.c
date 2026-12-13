#ifndef MOONWATER_AI_INCLUDED
#define MOONWATER_AI_INCLUDED

/*
        src/sh/host/ai.c: universal local AI discovery and routing.

        Discovers local AI inference servers, cached/installed models, and AI
        applications in a single bounded, non-blocking pass, and resolves the
        preferred local server endpoint and model for any Moonwater component.
*/

#define AI_MAX_SERVERS 16
#define AI_MAX_MODELS 48
#define AI_MAX_APPS 32
#define AI_MAX_DIR 64
#define AI_MAX_PROCS 512
#define AI_NAME_MAX 96
#define AI_PATH_MAX 256

struct ai_server
{
        char name[AI_NAME_MAX];
        char bin[AI_PATH_MAX];
        char endpoint[64];
        unsigned short port;
        b32 running;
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
        struct ai_model models[AI_MAX_MODELS];
        positive model_count;
        struct ai_app apps[AI_MAX_APPS];
        positive app_count;
};

struct ai_route
{
        b32 ready;
        b32 server_running;
        unsigned short port;
        char server_name[AI_NAME_MAX];
        char endpoint[64];
        char model[AI_NAME_MAX];
        char model_source[32];
};

static b32 ai_path_join(char address_to dst, positive cap, const char address_to a, const char address_to b)
{
        positive alen, blen;
        if (!dst || !cap || !a || !a[0] || !b || !b[0])
                return false;
        alen = string_length((string_address)a);
        blen = string_length((string_address)b);
        if (alen >= cap || blen >= cap || alen + 1 + blen >= cap)
                return false;
        memory_copy(dst, a, alen);
        dst[alen] = '/';
        memory_copy(dst + alen + 1, b, blen);
        dst[alen + 1 + blen] = 0;
        return true;
}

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
        if (!ai_path_join(path, sizeof(path), dir, name))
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
        if (home && home[0] == '/' && ai_path_join(dir, sizeof(dir), home, ".local/bin"))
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
                        if (!ai_path_join(sub, sizeof(sub), base, (const char address_to)rec->d_name))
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

static fn ai_scan_files(const char address_to base, struct ai_inventory address_to out)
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
                        if (!gguf && !(nlen >= 12 && memory_compare_ascii_case(rec->d_name + nlen - 12, ".safetensors", 12) == 0))
                                continue;
                        ai_add_model(out, (const char address_to)rec->d_name, gguf ? "GGUF" : "Model", "installed", base);
                }
        }
        system_close(dir);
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
        };
        static const struct { const char address_to label, address_to bin; } cli_apps[] = {
            {"Aider", "aider"}, {"Claude Code", "claude"}, {"Codex", "codex"}, {"Goose", "goose"}, {"Mods", "mods"},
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
                b32 up = (running & (1u << s)) != 0;
                b32 found = ai_bin_find(servers[s].bin, home, path, sizeof(path));
                struct ai_server address_to sv;
                if (!up && !found)
                        continue;
                sv = &out->servers[out->server_count++];
                string_copy_bounded((string_address)sv->name, (string_address)servers[s].label, sizeof(sv->name));
                string_copy_bounded((string_address)sv->bin, (string_address)(found ? path : "/proc"), sizeof(sv->bin));
                string_copy_bounded((string_address)sv->endpoint, (string_address)servers[s].endpoint, sizeof(sv->endpoint));
                sv->port = servers[s].port;
                sv->running = up;
        }

        if (home && home[0] == '/' && string_length((string_address)home) < AI_PATH_MAX)
        {
                if (ai_path_join(path, sizeof(path), home, ".ollama/models/manifests/registry.ollama.ai/library"))
                        ai_scan_ollama(path, out);
                if (ai_path_join(path, sizeof(path), home, ".cache/huggingface/hub"))
                        ai_scan_hf(path, out);
                if (ai_path_join(path, sizeof(path), home, "models"))
                        ai_scan_files(path, out);
        }
        ai_scan_ollama("/var/lib/ollama/.ollama/models/manifests/registry.ollama.ai/library", out);
        ai_scan_files("/var/lib/ollama/models", out);

#if MOONWATER_UI_ANY
        {
                static const char address_to const app_terms[] = {
                    "lmstudio", "lm studio", "jan", "gpt4all", "ollama", "open-webui", "anythingllm",
                    "msty", "kobold", "comfyui", "automatic1111", "aider", "claude", "chatgpt", "cursor", "windsurf",
                };
                if (!ui_apps.read)
                        ui_apps_read();
                for (int a = 0; a < ui_apps.count && out->app_count < AI_MAX_APPS; a++)
                {
                        const struct ui_app_entry address_to app = &ui_apps.app[a];
                        b32 match = false;
                        struct ai_app address_to dst;
                        if (app->kit)
                                continue;
                        for (positive t = 0; t < sizeof(app_terms) / sizeof(app_terms[0]); t++)
                        {
                                positive tlen = string_length((string_address)app_terms[t]);
                                if (memory_search_ascii_case(app->id, string_length((string_address)app->id), app_terms[t], tlen) ||
                                    memory_search_ascii_case(app->name, string_length((string_address)app->name), app_terms[t], tlen) ||
                                    memory_search_ascii_case(app->words, string_length((string_address)app->words), app_terms[t], tlen))
                                {
                                        match = true;
                                        break;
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
}

static b32 ai_route_pick(const struct ai_inventory address_to inv, const char address_to want_model, struct ai_route address_to out)
{
        const struct ai_server address_to srv = null;
        const struct ai_model address_to mdl = null;
        positive scount, mcount;
        if (!out)
                return false;
        memory_zero(out, sizeof(*out));
        if (!inv)
                return false;

        scount = inv->server_count > AI_MAX_SERVERS ? AI_MAX_SERVERS : inv->server_count;
        mcount = inv->model_count > AI_MAX_MODELS ? AI_MAX_MODELS : inv->model_count;

        for (positive s = 0; s < scount; s++)
        {
                if (inv->servers[s].running)
                {
                        srv = &inv->servers[s];
                        break;
                }
        }
        if (!srv && scount > 0)
                srv = &inv->servers[0];

        if (want_model && want_model[0])
        {
                positive wlen = string_length((string_address)want_model);
                for (positive m = 0; m < mcount; m++)
                {
                        positive mlen = string_length((string_address)inv->models[m].name);
                        if (mlen == wlen && memory_compare_ascii_case(inv->models[m].name, want_model, wlen) == 0)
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
                                if (memory_search_ascii_case(inv->models[m].name, mlen, want_model, wlen))
                                {
                                        mdl = &inv->models[m];
                                        break;
                                }
                        }
                }
        }
        if (!mdl && mcount > 0)
                mdl = &inv->models[0];

        if (srv)
        {
                out->server_running = srv->running;
                out->port = srv->port;
                string_copy_bounded((string_address)out->server_name, (string_address)srv->name, sizeof(out->server_name));
                string_copy_bounded((string_address)out->endpoint, (string_address)srv->endpoint, sizeof(out->endpoint));
        }
        if (mdl)
        {
                string_copy_bounded((string_address)out->model, (string_address)mdl->name, sizeof(out->model));
                string_copy_bounded((string_address)out->model_source, (string_address)mdl->source, sizeof(out->model_source));
        }
        else if (want_model && want_model[0])
        {
                ai_sanitize_copy(out->model, sizeof(out->model), want_model);
        }
        out->ready = (srv != null || mdl != null);
        return out->ready;
}

#endif // MOONWATER_AI_INCLUDED
