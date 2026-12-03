/*
        src/sh/host/keys.c: the verb keys.

        A run of src/sh/host.c, which includes it after page.c (the link's verbs and ssh.c's are in by then) and names
        keys_main in host_main's table. Compiled only as part of that file, with its statics and macros.

        moonwater keys [waterlink|ssh|trust|other] [ACTION ID|NAME [WORD]]

        Every key the machine keeps, an area a table, the same columns in each (src/waterlink/command.c, THE KEYS, says
        them and the link's own area): the id (the first ten hexadecimal digits of the SHA-256 of the key's bytes), the
        kind, the name, the state, the fingerprint and what may be done. Bare, the count of each area on the first line,
        which Settings' Keys row reads, then each table; with an area, that one. Nothing here keeps a key: each table is
        read from the area's own file, and each action is the area's own verb, so a key is described in one place and its
        area keeps its rules:

            waterlink   the link's: keys waterlink enable|disable|block|unblock|remove|export|import|new-group (command.c)
            ssh         the server's host key (kept, never removed here) and the keys that may log in (ssh.c's list):
                        keys ssh remove ID is ssh key remove LABEL, which ends every session
            trust       the TLS anchors added and the keys blocked (security.c's, the settings' trust and block lists;
                        the built-in anchors are moonwater security trust's): keys trust remove ID is security trust
                        remove or security block remove, and keys trust block add ID|SHA256|FILE is security block add
            other       the Bluetooth devices paired here, whose link keys the kernel is given (host/bluetooth.c's book);
                        the id is of the device's address, as its keys change with every pairing: keys other remove ID is
                        bluetooth forget

        Wi-Fi's saved passwords are the wifi verb's, and no key of the machine's own: they are not listed.
*/

static const string_address keys_areas[] = {"waterlink", "ssh", "trust", "other"};

//      The ssh area: the host key from its .pub, and the list's keys, each with ssh's own fingerprint.
static fn keys_ssh_gather(keys_area address_to area)
{
        static ssh_keys keys;
        p8 text[512];
        p8 bytes[SSH_KEY_TEXT];
        p8 id[LINK_KEYS_ID_TEXT];
        p8 fingerprint[64];
        positive size;
        bipolar got = file_slurp_regular_at(AT_FDCWD, SSH_HOST_PUB, text, sizeof(text) - 1, O_NOFOLLOW);

        if (got > 12)
        {
                string_address blob = (string_address)text + 12;
                string_address stop = blob;

                text[got] = end;
                while (*stop && *stop != ' ' && *stop != '\n')
                        stop++;
                *stop = end;
                if (host_starts((string_address)text, "ssh-ed25519 ") &&
                    ssh_key_blob("ssh-ed25519", blob, bytes, sizeof(bytes), &size))
                {
                        link_keys_id(bytes, size, id);
                        ssh_fingerprint(bytes, size, fingerprint);
                        keys_row_put(area, (string_address)id, "host", "ed25519", "kept", (string_address)fingerprint, 0);
                }
        }
        if (!ssh_keys_read(address_of keys))
        {
                (void)string_join(area->why, sizeof(area->why), SSH_KEYS, " is not the list moonwater ssh writes");
                return;
        }
        for (positive at = 0; at < keys.count; at++)
        {
                if (!ssh_key_blob((string_address)keys.keys[at].type, (string_address)keys.keys[at].blob, bytes, sizeof(bytes),
                                  &size))
                        continue;
                link_keys_id(bytes, size, id);
                ssh_fingerprint(bytes, size, fingerprint);
                keys_row_put(area, (string_address)id, "authorized", (string_address)keys.keys[at].label, "on",
                             (string_address)fingerprint, KEYS_REMOVE);
        }
}

//      An anchor's kind as a word: security_kind's column with its blanks taken off.
static fn keys_trust_kind(p8 curve, positive length, p8 address_to into, positive room)
{
        positive used;

        string_copy_bounded((string_address)into, security_kind(curve, length), room);
        used = string_length((string_address)into);
        while (used && into[used - 1] == ' ')
                into[--used] = end;
}

//      The trust area: the anchors added and the keys blocked, as the published file has them (what clients read).
static fn keys_trust_gather(keys_area address_to area)
{
        p8 id[LINK_KEYS_ID_TEXT];
        p8 hex[65];
        p8 kind[16];

        tls_overlay_load(address_of security_shown);
        if (security_shown.state == TLS_OVERLAY_BAD)
        {
                (void)string_join(area->why, sizeof(area->why), HOST_SECURITY,
                                  " does not read, so no certificate is trusted until it does");
                return;
        }
        for (positive at = 0; at < security_shown.anchors; at++)
        {
                const tls_added_anchor address_to anchor = address_of security_shown.anchor[at];

                string_copy_bounded((string_address)hex, security_hex(anchor->spki), sizeof(hex));
                string_copy_bounded((string_address)id, (string_address)hex, sizeof(id));
                keys_trust_kind(anchor->curve, anchor->key_length, kind, sizeof(kind));
                keys_row_put(area, (string_address)id, "anchor", (string_address)kind, anchor->refused ? "blocked" : "on",
                             (string_address)hex, KEYS_REMOVE | (anchor->refused ? 0 : KEYS_BLOCK));
        }
        for (positive at = 0; at < security_shown.blocks; at++)
        {
                string_copy_bounded((string_address)hex, security_hex(security_shown.block[at]), sizeof(hex));
                string_copy_bounded((string_address)id, (string_address)hex, sizeof(id));
                keys_row_put(area, (string_address)id, "block", "-", "blocked", (string_address)hex, KEYS_REMOVE);
        }
}

//      The other area: the Bluetooth devices paired here, and saved Wi-Fi networks (whose passphrases are kept on disk).
static fn keys_other_gather(keys_area address_to area)
{
        bt_book book;
        bipolar read = bt_book_read(address_of book);

        if (read < 0)
                (void)string_join(area->why, sizeof(area->why), BT_KEPT, " could not be read: ", file_reason(read));
        for (positive at = 0; read >= 0 && at < book.pads; at++)
        {
                p8 address[18];
                p8 id[LINK_KEYS_ID_TEXT];

                bt_address_text(address, book.pad[at].address, true);
                link_keys_id(book.pad[at].address, sizeof(book.pad[at].address), id);
                keys_row_put(area, (string_address)id, "bt-pairing", (string_address)address, "paired", "-", KEYS_REMOVE);
        }
        if (book.pad)
                crypto_forget(book.pad, book.pads * sizeof(book.pad[0]));
        bt_book_free(address_of book);
        {
                radio_network networks[RADIO_WIFI_MOST];
                bool cut = false;
                bipolar loaded = radio_wifi_read(networks, RADIO_WIFI_MOST, address_of cut);

                for (positive at = 0; loaded > 0 && at < (positive)loaded; at++)
                {
                        p8 id[LINK_KEYS_ID_TEXT];

                        link_keys_id(networks[at].ssid, networks[at].ssid_length, id);
                        keys_row_put(area, (string_address)id, "wifi-psk", (string_address)networks[at].ssid,
                                     networks[at].pass_length ? "saved" : "open", "-", KEYS_REMOVE);
                }
                crypto_forget(networks, sizeof(networks));
        }
}

static fn keys_gather(positive which, keys_area address_to area)
{
        if (which == 0)
                (void)link_keys_gather(area);
        else if (which == 1)
                keys_ssh_gather(area);
        else if (which == 2)
                keys_trust_gather(area);
        else
                keys_other_gather(area);
}

//      The row of an area a word names, as keys_row_pick finds it, said nothing of: how many it names, and the last.
static positive keys_row_find(const keys_area address_to area, string_address word, positive address_to at)
{
        positive length = string_length(word), found = 0;
        bool hex = length >= 4 && length <= LINK_KEYS_ID && string_span_of_set(word, "0123456789abcdef") == length;

        for (positive look = 0; look < area->count; look++)
                if ((hex && !memory_compare(area->row[look].id, word, length)) ||
                    string_equals((string_address)area->row[look].name, word))
                        address_to at = look, found++;
        return found;
}

//      An action of the ssh, trust or other area: the area's own verb, on the key its words name.
static b32 keys_act(positive which, string_address address_to words, positive count)
{
        keys_area area = {0};
        positive at = 0;
        b32 answer;
        bool remove = count == 2 && string_equals(words[0], "remove");
        bool block = which == 2 && count == 3 && string_equals(words[0], "block") && string_equals(words[1], "add");

        if (!remove && !block)
                return host_usage();
        if (which == 1)
                return_if(!ssh_machine_root(), host_refuse("moonwater ssh needs the machine's root\n"));
        keys_gather(which, address_of area);
        //      A block added is any key security block add takes: a listed anchor by its id, or a SHA-256 or a file.
        if (block)
                answer = security_change(false, true,
                                         keys_row_find(address_of area, words[2], address_of at) == 1
                                             ? (string_address)area.row[at].fingerprint
                                             : words[2]);
        else if ((answer = keys_row_pick(address_of area, keys_areas[which], words[1], address_of at)))
                ;
        else if (which == 1 && !string_equals((string_address)area.row[at].kind, "authorized"))
                answer = host_refuse("key %s is the server's own host key, made at its first on and kept: it is not "
                                     "removed here\n",
                                     (string_address)area.row[at].id);
        else if (which == 1)
                answer = ssh_key_remove((string_address)area.row[at].name);
        else if (which == 2)
                answer = security_change(string_equals((string_address)area.row[at].kind, "anchor"), false,
                                         (string_address)area.row[at].fingerprint);
        else if (string_equals((string_address)area.row[at].kind, "wifi-psk"))
                answer = radio_wifi_remove((string_address)area.row[at].name);
        else
                answer = bt_forget((string_address)area.row[at].name);
        keys_area_free(address_of area);
        return answer;
}

static b32 keys_main(string_address address_to arguments, positive count)
{
        keys_area areas[array_count(keys_areas)];
        positive which = array_count(keys_areas), total = 0;

        host_need_root();
        if (count >= 3)
        {
                which = string_table_find(arguments[2], keys_areas, sizeof(keys_areas[0]), array_count(keys_areas));
                return_if(which == array_count(keys_areas), host_usage());
                if (which == 0)
                        return link_keys_verb(arguments + 3, count - 3);
                if (count > 3)
                        return keys_act(which, arguments + 3, count - 3);
        }
        memory_zero(areas, sizeof(areas));
        for (positive at = 0; at < array_count(keys_areas); at++)
                if (which == array_count(keys_areas) || which == at)
                        keys_gather(at, address_of areas[at]), total += areas[at].count;
        string_format(log, "keys %p:", total);
        for (positive at = 0; at < array_count(keys_areas); at++)
                if (which == array_count(keys_areas) || which == at)
                        string_format(log, "%s %s %p", at && which == array_count(keys_areas) ? "," : "", keys_areas[at],
                                      areas[at].count);
        string_format(log, "\n");
        for (positive at = 0; at < array_count(keys_areas); at++)
                if (which == array_count(keys_areas) || which == at)
                {
                        keys_area_say(keys_areas[at], address_of areas[at]);
                        keys_area_free(address_of areas[at]);
                }
        link_keys_forget();
        log_flush();
        return 0;
}
