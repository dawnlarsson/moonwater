/*
        A network that asks for a sign-in, kept: whether the one the machine
        is on does, the person told, and the sign-in made.

        The watcher (ip watch, src/sh/net.c) starts the prober as a lease is
        taken, moved or renewed and ends it as the lease goes; the prober is a
        child of the watcher, root, held to the lease's link and its name
        server (net_bound_device, net_bound_resolver), and every request it
        makes is src/net/portal.c's, in a confined child of its own. It asks
        RFC 8908's API first when the lease named one (option 114), then the
        probe, and says what it found in PORTAL_STATE:

            online | captive | offline       the first line, the verdict
            link NAME                        the link it is about
            resolver A.B.C.D                 the lease's name server
            network SSID                     the Wi-Fi network, escaped
            page URL                         the sign-in page, when captive

        Captive, it reads the sign-in page into PORTAL_RECORD (the page's
        record, portal_record_page's lines, 0600) for the window and for
        moonwater wifi sign-in. A network whose portal was accepted before
        (PORTAL_KEPT: the network, the portal's host, the form's print and
        the words typed into it, none of them a password) is signed in again
        at once when the form is the one that was accepted, has no password
        or card field and every field it asks to type has a word kept for it;
        a form that changed, or a sign-in that does not let the probe
        through, is the window's again. Captive or with no answer it looks
        again, a little later each time, from PORTAL_LOOK_FIRST seconds to
        PORTAL_LOOK_MOST, and at once when PORTAL_WAKE is written (the window
        and the verb do, after a sign-in). Online, it says so and ends: the
        next lease, renewal or link change starts it again.

        While the network is captive the machine is not online to the things
        that wait for it: the clock's queries and the zone's question
        (locale_recover) wait for the verdict to change, which is
        portal_captive.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#define PORTAL_STATE NET_STATE_DIR "/portal"
#define PORTAL_RECORD NET_STATE_DIR "/portal.page"
#define PORTAL_WAKE NET_STATE_DIR "/portal.wake"
#define PORTAL_KEPT "/root/wifi.portals"
#define PORTAL_LOOK_FIRST 2
#define PORTAL_LOOK_MOST 300

static bipolar portal_prober;

/* ---- what is kept, read ---- */

//      A whole small file into a store: false when it is not there.
static bool portal_file(string_address path, byte_store address_to into)
{
        bipolar handle = system_open_at(AT_FDCWD, path, FILE_READ | O_NOFOLLOW | O_CLOEXEC);
        bipolar got;

        into->used = 0;
        if (handle < 0)
                return false;
        got = file_store_read_limit((positive)handle, into, HTTP_FETCH_MAX * 4);
        system_close((b32)handle);
        return got >= 0;
}

//      The verdict the prober last said: PORTAL_CAPTIVE, PORTAL_ONLINE, or PORTAL_OFFLINE for none.
static positive portal_verdict(void)
{
        p8 word[16];

        if (host_read_word(PORTAL_STATE, word, sizeof(word)) <= 0)
                return PORTAL_OFFLINE;
        return string_equals(word, "captive")  ? PORTAL_CAPTIVE
               : string_equals(word, "online") ? PORTAL_ONLINE
                                               : PORTAL_OFFLINE;
}

static bool portal_captive(void)
{
        return portal_verdict() == PORTAL_CAPTIVE;
}

static fn portal_wake(void)
{
        bipolar handle = system_open_at(AT_FDCWD, PORTAL_WAKE,
                                        O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        p8 one = '1';

        if (handle < 0)
                return;
        if (file_handle_is_pipe(handle))
                system_write_all((positive)handle, address_of one, 1);
        system_close(handle);
}

/* The link and resolver the state names, made this process's: a sign-in from
   the verb or the window goes over the network the prober found, and no
   other. False when the state names no link. */
static bool portal_hold_link(const byte_store address_to state)
{
        byte_store value = {0};
        bool held = false;

        net_bound_device[0] = end;
        net_bound_resolver = 0;
        if (portal_record_get(state, "link", address_of value) && value.used &&
            value.used < sizeof net_bound_device)
        {
                memory_copy(net_bound_device, value.bytes, value.used + 1);
                held = true;
        }
        if (held && portal_record_get(state, "resolver", address_of value))
        {
                bipolar host = string_to_host(value.bytes);

                net_bound_resolver = host > 0 ? (p32)host : 0;
        }
        byte_store_release(address_of value);
        return held;
}

/* ---- what was accepted, kept ---- */

/*
        PORTAL_KEPT, root's and 0600: a line a network whose portal was
        accepted, "portal NETWORK HOST PRINT", then each word typed into its
        form as "NAME VALUE", escaped, on the same line after the print as
        NAME=VALUE pairs joined by '&' and escaped once more; a password never.
        Forgetting the network (moonwater wifi remove) forgets this.
*/
static bool portal_kept_find(const byte_store address_to network, const p8 address_to host,
                             p8 address_to print, byte_store address_to values)
{
        byte_store kept = {0};
        byte_store token = {0};
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        bool found = false;

        if (!portal_file(PORTAL_KEPT, address_of kept))
                return false;
        while (!found && portal_line_next(address_of kept, address_of cursor, address_of line, address_of length))
        {
                positive at = 7;

                if (!portal_line_is(line, length, "portal") ||
                    !portal_token(line, length, address_of at, address_of token) ||
                    token.used != network->used || memory_compare(token.bytes, network->bytes, token.used) ||
                    !portal_token(line, length, address_of at, address_of token) ||
                    !string_equals(token.bytes, host) ||
                    !portal_token(line, length, address_of at, address_of token) || token.used != 64)
                        continue;
                memory_copy(print, token.bytes, 65);
                values->used = 0;
                (void)portal_put(values, "", 0);
                if (portal_token(line, length, address_of at, address_of token))
                        found = portal_put(values, token.bytes, token.used);
        }
        byte_store_release(address_of kept);
        byte_store_release(address_of token);
        return found;
}

/* The kept lines but those of network (and of its portal host, when one is
   given), and then line, when one is given, written back whole. */
static bipolar portal_kept_put(const byte_store address_to network, const p8 address_to host,
                               const byte_store address_to line_new)
{
        byte_store kept = {0};
        byte_store out = {0};
        byte_store token = {0};
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        bipolar status = 0;
        bool changed = line_new != null;

        (void)portal_file(PORTAL_KEPT, address_of kept);
        (void)portal_put(address_of out, "", 0);
        while (portal_line_next(address_of kept, address_of cursor, address_of line, address_of length))
        {
                positive at = 7;
                bool same = portal_line_is(line, length, "portal") &&
                            portal_token(line, length, address_of at, address_of token) &&
                            token.used == network->used &&
                            !memory_compare(token.bytes, network->bytes, token.used) &&
                            (!host || (portal_token(line, length, address_of at, address_of token) &&
                                       string_equals(token.bytes, host)));

                if (same)
                {
                        changed = true;
                        continue;
                }
                (void)(portal_put(address_of out, line, length) && portal_put(address_of out, "\n", 1));
        }
        if (line_new)
                (void)portal_put(address_of out, line_new->bytes, line_new->used);
        if (changed)
        {
                host_state_ready();
                status = out.used ? host_write_file(PORTAL_KEPT, out.bytes, out.used, 0600, true)
                                  : system_remove_at(AT_FDCWD, PORTAL_KEPT, 0);
                if (status == -ERROR_NO_ENTRY)
                        status = 0;
        }
        crypto_forget(kept.bytes, kept.used);
        crypto_forget(out.bytes, out.used);
        byte_store_release(address_of kept);
        byte_store_release(address_of out);
        byte_store_release(address_of token);
        return status;
}

//      A saved network forgotten (moonwater wifi remove): its portals too.
static fn portal_forget(string_address ssid)
{
        byte_store network = {0};

        (void)portal_put(address_of network, ssid, string_length(ssid));
        (void)portal_kept_put(address_of network, null, null);
        byte_store_release(address_of network);
}

/* An accepted sign-in kept: the network, the page's host, the form's print and
   the words typed, none a password's. */
static fn portal_keep_accepted(const byte_store address_to state, const byte_store address_to record,
                               const byte_store address_to values)
{
        byte_store network = {0};
        byte_store page = {0};
        byte_store line = {0};
        byte_store given = {0};
        byte_store typed = {0};
        portal_line_field field = {0};
        positive cursor = 0;
        const p8 address_to text;
        positive length;
        p8 host[256];
        p8 print[65];

        if (!portal_record_get(state, "network", address_of network) ||
            !portal_record_get(record, "page", address_of page) ||
            !portal_url_host(page.bytes, host) || !portal_form_print(record, print))
                goto done;
        while (portal_line_next(record, address_of cursor, address_of text, address_of length))
                if (portal_line_is(text, length, "field") &&
                    portal_line_field_read(text, length, address_of field) &&
                    (portal_store_is(address_of field.kind, "text") ||
                     portal_store_is(address_of field.kind, "textarea")) &&
                    portal_value_of(values, address_of field.name, address_of given))
                        (void)(portal_put_escaped(address_of typed, field.name.bytes, field.name.used) &&
                               portal_put(address_of typed, " ", 1) &&
                               portal_put_escaped(address_of typed, given.bytes, given.used) &&
                               portal_put(address_of typed, "\n", 1));
        if (portal_puts(address_of line, "portal ") &&
            portal_put_escaped(address_of line, network.bytes, network.used) &&
            portal_puts(address_of line, " ") &&
            portal_put_escaped(address_of line, host, string_length(host)) &&
            portal_puts(address_of line, " ") && portal_puts(address_of line, (const char *)print) &&
            portal_puts(address_of line, " ") &&
            portal_put_escaped(address_of line, typed.bytes, typed.used) &&
            portal_puts(address_of line, "\n"))
                (void)portal_kept_put(address_of network, host, address_of line);
done:
        portal_line_field_forget(address_of field);
        byte_store_release(address_of network);
        byte_store_release(address_of page);
        byte_store_release(address_of line);
        byte_store_release(address_of given);
        byte_store_release(address_of typed);
}

/* ---- the sign-in ---- */

#define PORTAL_SIGNED 0
#define PORTAL_NOT_SIGNED 1
#define PORTAL_NO_FORM (-1)
#define PORTAL_ELSEWHERE (-2)
#define PORTAL_REFUSED (-3)

/*
        The record's form submitted with values (lines "NAME VALUE", or none),
        then the probe asked again: PORTAL_SIGNED when it now passes,
        PORTAL_NOT_SIGNED when it does not, or why it was not sent: no form
        (PORTAL_NO_FORM), an action on another site (PORTAL_ELSEWHERE), or a
        child that said nothing to believe (PORTAL_REFUSED). The process must
        already be held to the link (portal_hold_link).
*/
static bipolar portal_submit(const byte_store address_to record, const byte_store address_to values,
                             portal_form_facts address_to facts)
{
        byte_store action = {0};
        byte_store page = {0};
        byte_store body = {0};
        byte_store answer = {0};
        byte_store token = {0};
        p8 action_host[256];
        p8 page_host[256];
        p8 where[HTTP_URL_MAX];
        portal_ask ask = {0};
        bool allowed;
        bipolar status = PORTAL_NO_FORM;

        if (!portal_record_get(record, "form", address_of action) ||
            !portal_url_web(action.bytes, action.used) ||
            !portal_record_get(record, "page", address_of page) ||
            !portal_url_host(action.bytes, action_host) || !portal_url_host(page.bytes, page_host) ||
            !portal_form_body(record, values, address_of body, facts))
                goto done;

        /* The action is the page's site's, or a host the page's redirects
           went through: a form that sends what it gathered anywhere else is
           not sent. */
        allowed = portal_same_site(action_host, page_host);
        {
                positive cursor = 0;
                const p8 address_to line;
                positive length;

                while (!allowed && portal_line_next(record, address_of cursor, address_of line, address_of length))
                {
                        positive at = 6;

                        allowed = portal_line_is(line, length, "chain") &&
                                  portal_token(line, length, address_of at, address_of token) &&
                                  string_equals(token.bytes, action_host);
                }
        }
        status = PORTAL_ELSEWHERE;
        if (!allowed)
                goto done;
        ask.url = action.bytes;
        ask.record = record;
        ask.form = address_of body;
        ask.referer = page.bytes;
        status = PORTAL_REFUSED;
        if (portal_apart(portal_submit_task, address_of ask, address_of answer))
                goto done;
        status = portal_probe(where) == PORTAL_ONLINE ? PORTAL_SIGNED : PORTAL_NOT_SIGNED;
done:
        crypto_forget(body.bytes, body.used);
        byte_store_release(address_of action);
        byte_store_release(address_of page);
        byte_store_release(address_of body);
        byte_store_release(address_of answer);
        byte_store_release(address_of token);
        return status;
}

/* ---- the prober ---- */

//      The SSID the link is joined to, asked of nl80211; empty for a wired link.
typedef struct
{
        p8 ssid[RADIO_SSID_MOST + 1];
        positive length;
} portal_iface;

static COLD bool portal_iface_seen(netlink_header address_to header, address_any context)
{
        portal_iface address_to found = context;
        positive length = 0;
        p8 address_to ssid = (p8 address_to)netlink_find(header, GENL_HEADER, NL80211_ATTR_SSID,
                                                         address_of length);

        if (ssid && length && length <= RADIO_SSID_MOST)
        {
                memory_copy(found->ssid, ssid, length);
                found->ssid[length] = end;
                found->length = length;
        }
        return true;
}

static COLD positive portal_ssid(p32 index, p8 address_to into)
{
        nl80211 session;
        netlink_buffer request = {0};
        portal_iface found = {0};
        p32 sequence = netlink_sequence_take();

        if (nl80211_open(address_of session) < 0)
                return 0;
        if (nl80211_begin(address_of request, session.family, NL80211_CMD_GET_INTERFACE,
                          NLM_REQUEST, sequence) &&
            nl80211_attribute_u32(address_of request, NL80211_ATTR_IFINDEX, index))
                (void)netlink_transact(session.handle, address_of request, sequence,
                                       portal_iface_seen, address_of found);
        netlink_forget(address_of request);
        nl80211_close(address_of session);
        memory_copy(into, found.ssid, found.length + 1);
        return found.length;
}

//      The state written whole: the verdict and what it is about.
static fn portal_say(positive verdict, string_address link, p32 resolver,
                     const p8 address_to ssid, positive ssid_length, string_address page)
{
        byte_store out = {0};
        p8 address[20];

        (void)(portal_puts(address_of out, verdict == PORTAL_CAPTIVE  ? "captive\nlink "
                                           : verdict == PORTAL_ONLINE ? "online\nlink "
                                                                      : "offline\nlink ") &&
               portal_put_escaped(address_of out, link, string_length(link)) &&
               portal_puts(address_of out, "\n"));
        if (resolver)
                (void)(portal_puts(address_of out, "resolver ") &&
                       portal_puts(address_of out, (const char *)net_host_text(address, resolver)) &&
                       portal_puts(address_of out, "\n"));
        if (ssid_length)
                (void)(portal_puts(address_of out, "network ") &&
                       portal_put_escaped(address_of out, ssid, ssid_length) &&
                       portal_puts(address_of out, "\n"));
        if (page && page[0])
                (void)(portal_puts(address_of out, "page ") &&
                       portal_put_escaped(address_of out, page, string_length(page)) &&
                       portal_puts(address_of out, "\n"));
        host_state_ready();
        (void)host_write_file(PORTAL_STATE, out.bytes, out.used, 0644, false);
        if (verdict != PORTAL_CAPTIVE)
                (void)system_remove_at(AT_FDCWD, PORTAL_RECORD, 0);
        byte_store_release(address_of out);
}

/* RFC 8908, when the lease named the API: PORTAL_ONLINE for "captive": false,
   PORTAL_CAPTIVE with its sign-in page in page (HTTP_URL_MAX) for true, or
   PORTAL_OFFLINE when it said nothing to believe, and the probe decides. */
static positive portal_api(const p8 address_to uri, p8 address_to page)
{
        portal_ask ask = {0};
        byte_store answer = {0};
        byte_store value = {0};
        positive verdict = PORTAL_OFFLINE;

        page[0] = end;
        if (!uri[0] || !memory_compare(uri, PORTAL_UNRESTRICTED, sizeof(PORTAL_UNRESTRICTED)) ||
            memory_compare_ascii_case(uri, "https://", 8))
                return PORTAL_OFFLINE;
        ask.url = (string_address)uri;
        ask.api = true;
        if (!portal_apart(portal_api_task, address_of ask, address_of answer) &&
            portal_record_get(address_of answer, "captive", address_of value) && value.used == 1)
        {
                verdict = value.bytes[0] == '1' ? PORTAL_CAPTIVE : PORTAL_ONLINE;
                if (verdict == PORTAL_CAPTIVE &&
                    portal_record_get(address_of answer, "page", address_of value) &&
                    value.used < HTTP_URL_MAX && portal_url_web(value.bytes, value.used))
                        memory_copy(page, value.bytes, value.used + 1);
        }
        byte_store_release(address_of answer);
        byte_store_release(address_of value);
        return verdict;
}

/* A sign-in again, of a portal accepted before on this network: true when it
   was made and the probe now passes. */
static bool portal_again(const byte_store address_to state, const byte_store address_to record)
{
        byte_store network = {0};
        byte_store page = {0};
        byte_store values = {0};
        byte_store body = {0};
        p8 host[256];
        p8 print[65];
        p8 was[65];
        portal_form_facts facts;
        bool signed_in = false;

        //      The kept words are the lines "NAME VALUE" the form is sent with.
        if (portal_record_get(state, "network", address_of network) &&
            portal_record_get(record, "page", address_of page) && portal_url_host(page.bytes, host) &&
            portal_form_print(record, print) &&
            portal_kept_find(address_of network, host, was, address_of values) &&
            string_equals(was, print) &&
            portal_form_body(record, address_of values, address_of body, address_of facts) &&
            !facts.password && !facts.payment && !facts.missing)
                signed_in = portal_submit(record, address_of values, address_of facts) == PORTAL_SIGNED;
        crypto_forget(values.bytes, values.used);
        crypto_forget(body.bytes, body.used);
        byte_store_release(address_of network);
        byte_store_release(address_of page);
        byte_store_release(address_of values);
        byte_store_release(address_of body);
        return signed_in;
}

static DEAD_END COLD fn portal_watch_run(string_address link, p32 index, dhcp_lease lease)
{
        p8 ssid[RADIO_SSID_MOST + 1];
        positive ssid_length;
        positive look = PORTAL_LOOK_FIRST;
        bipolar wake;

        (void)system_call_5(syscall(prctl), PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0);
        string_copy_max_end(net_bound_device, link, IFNAME_SIZE - 1);
        net_bound_resolver = lease.nameserver;
        ssid_length = portal_ssid(index, ssid);
        wake = system_call_4(syscall(mknodat), AT_FDCWD, (positive)(string_address)PORTAL_WAKE,
                             S_IFIFO | 0600, 0);
        wake = wake >= 0 || wake == -EEXIST
                   ? system_open_at(AT_FDCWD, PORTAL_WAKE, FILE_READ_WRITE | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC)
                   : -1;
        if (wake >= 0 && !file_handle_is_pipe(wake))
        {
                system_close((b32)wake);
                wake = -1;
        }
        for (;;)
        {
                p8 page[HTTP_URL_MAX];
                positive verdict = portal_api(lease.portal, page);

                if (verdict != PORTAL_ONLINE)
                {
                        p8 redirect[HTTP_URL_MAX];
                        positive probed = portal_probe(redirect);

                        //      The probe over the API's word: a network
                        //      that lets it through is online whatever its
                        //      API says, and one the API calls captive is
                        //      captive whatever the probe found.
                        if (probed == PORTAL_ONLINE)
                                verdict = PORTAL_ONLINE;
                        else if (verdict != PORTAL_CAPTIVE)
                        {
                                verdict = probed;
                                string_copy_bounded(page, redirect, sizeof page);
                        }
                        if (verdict == PORTAL_CAPTIVE && !page[0])
                                string_copy_bounded(page, (string_address)PORTAL_PROBE_URL, sizeof page);
                }
                if (verdict == PORTAL_ONLINE)
                {
                        portal_say(PORTAL_ONLINE, link, lease.nameserver, ssid, ssid_length, null);
                        system_call_1(syscall(exit_group), 0);
                }
                if (verdict == PORTAL_CAPTIVE)
                {
                        portal_ask ask = {.url = page};
                        byte_store record = {0};
                        byte_store state = {0};

                        portal_say(PORTAL_CAPTIVE, link, lease.nameserver, ssid, ssid_length, page);
                        if (!portal_apart(portal_page_task, address_of ask, address_of record) &&
                            portal_file(PORTAL_STATE, address_of state))
                        {
                                if (portal_again(address_of state, address_of record))
                                {
                                        string_format(net_out, "ip: signed in again to the network's portal\n");
                                        net_flush();
                                        portal_say(PORTAL_ONLINE, link, lease.nameserver, ssid, ssid_length, null);
                                        system_call_1(syscall(exit_group), 0);
                                }
                                (void)host_write_file(PORTAL_RECORD, record.bytes, record.used, 0600, false);
                        }
                        crypto_forget(record.bytes, record.used);
                        byte_store_release(address_of record);
                        byte_store_release(address_of state);
                }
                else
                        portal_say(PORTAL_OFFLINE, link, lease.nameserver, ssid, ssid_length, null);

                //      Again in a while, or at once when woken.
                {
                        system_poll_descriptor waited = {(b32)wake, SYSTEM_POLL_READ, 0};
                        timespec limit = {(b64)look, 0};
                        p8 drain[64];

                        if (wake >= 0)
                        {
                                if (system_poll_wait(address_of waited, 1, address_of limit, null) > 0)
                                {
                                        while (system_call_3(syscall(read), (positive)wake,
                                                             (positive)drain, sizeof drain) > 0)
                                                ;
                                        look = PORTAL_LOOK_FIRST;
                                        continue;
                                }
                        }
                        else
                                system_call_2(syscall(nanosleep), (positive)address_of limit, 0);
                        look = look * 2 > PORTAL_LOOK_MOST ? PORTAL_LOOK_MOST : look * 2;
                }
        }
}

//      The prober ended, and its word with it unless keep.
static COLD fn portal_watch_stop(bool keep)
{
        if (portal_prober > 0)
        {
                positive status = 0;

                system_call_2(syscall(kill), (positive)portal_prober, SIGKILL);
                (void)system_wait4_retry(portal_prober, address_of status, 0, null);
        }
        portal_prober = 0;
        if (!keep)
        {
                (void)system_remove_at(AT_FDCWD, PORTAL_STATE, 0);
                (void)system_remove_at(AT_FDCWD, PORTAL_RECORD, 0);
        }
}

/* A lease taken, moved or renewed on link: the prober (again) for it. The
   word it said last stays until it says another, so a renewal on a network
   that was online does not flicker to nothing. */
static COLD fn portal_watch_start(string_address link, p32 index,
                                  const dhcp_lease address_to lease)
{
        bipolar child;

        portal_watch_stop(true);
        log_flush();
        child = system_fork();
        if (!child)
                portal_watch_run(link, index, address_to lease);
        if (child > 0)
                portal_prober = child;
}

/* ---- the verb ---- */

static fn portal_show(const byte_store address_to record)
{
        byte_store value = {0};
        portal_line_field field = {0};
        positive cursor = 0;
        const p8 address_to line;
        positive length;

        if (portal_record_get(record, "title", address_of value) && value.used)
                host_say(log, host_label "%s\n", value.bytes);
        while (portal_line_next(record, address_of cursor, address_of line, address_of length))
        {
                positive at = 0;

                if (portal_line_is(line, length, "text") || portal_line_is(line, length, "terms-text"))
                {
                        at = portal_line_is(line, length, "text") ? 5 : 11;
                        if (portal_token(line, length, address_of at, address_of value))
                                string_format(log, "  %s\n", value.bytes);
                }
                else if (portal_line_is(line, length, "field") &&
                         portal_line_field_read(line, length, address_of field) &&
                         portal_field_typed_word(address_of field))
                        string_format(log, host_label "asks for %s%s%s (%s=...)\n",
                                      field.label.used ? field.label.bytes : field.name.bytes,
                                      portal_store_is(address_of field.kind, "password")
                                          ? (string_address) ", a password" : (string_address) "",
                                      portal_flag(address_of field, 'r') ? (string_address) ", required"
                                                                         : (string_address) "",
                                      field.name.bytes);
        }
        log_flush();
        portal_line_field_forget(address_of field);
        byte_store_release(address_of value);
}

//      One NAME=VALUE (length bytes, not ended) onto values as their "NAME VALUE" line: false when it has no =.
static bool portal_value_add(byte_store address_to values, const p8 address_to word, positive length)
{
        positive equal = 0;

        while (equal < length && word[equal] != '=')
                equal++;
        return equal < length && portal_put_escaped(values, word, equal) && portal_puts(values, " ") &&
               portal_put_escaped(values, word + equal + 1, length - equal - 1) && portal_puts(values, "\n");
}

/*
        moonwater wifi sign-in [show | - | NAME=VALUE...]

        Signs in to the portal of the network the machine is on, as the
        window's button does: the form the page has, its terms accepted, the
        words given for the fields it asks to type. With nothing to type it
        needs no words; show says the page and what it asks for, and -
        reads the words from standard input as the record has them, a line
        "NAME VALUE" each, escaped (portal_put_escaped). A form that
        asks for a card is not sent from here, and one built by script is
        the browser's: the page's address is said for `moonwater open`.
*/
static b32 portal_verb(string_address address_to arguments, positive count)
{
        byte_store state = {0};
        byte_store record = {0};
        byte_store values = {0};
        byte_store page = {0};
        portal_form_facts facts;
        bipolar status;
        bool show = count == 4 && string_equals(arguments[3], (string_address) "show");
        b32 failed = 1;

        if (!portal_file(PORTAL_STATE, address_of state) || portal_verdict() != PORTAL_CAPTIVE)
        {
                host_say(log, host_label "no network here asks for a sign-in\n");
                failed = 0;
                goto done;
        }
        if (!portal_file(PORTAL_RECORD, address_of record) || !portal_record_believed(address_of record))
        {
                (void)portal_record_get(address_of state, "page", address_of page);
                host_say(log_error, host_label "the sign-in page could not be read: moonwater open %s\n",
                         page.used ? page.bytes : (p8 address_to) PORTAL_PROBE_URL);
                goto done;
        }
        if (show)
        {
                portal_show(address_of record);
                failed = 0;
                goto done;
        }
        host_need_root();
        if (count == 4 && string_equals(arguments[3], (string_address) "-"))
        {
                //      The words on standard input as the record has them,
                //      a "NAME VALUE" line each, escaped: the window's way,
                //      which keeps a password out of argv.
                if (file_store_read_limit(0, address_of values, HTTP_FETCH_MAX) < 0)
                        goto done;
        }
        else
                for (positive at = 3; at < count; at++)
                        if (!portal_value_add(address_of values, arguments[at], string_length(arguments[at])))
                        {
                                failed = host_usage();
                                goto done;
                        }
        if (!portal_hold_link(address_of state))
        {
                host_say(log_error, host_label "the network's link is not known\n");
                goto done;
        }
        (void)portal_form_body(address_of record, address_of values, address_of page, address_of facts);
        if (facts.payment)
        {
                (void)portal_record_get(address_of record, "page", address_of page);
                host_say(log_error, host_label "the sign-in asks for a card: moonwater open %s\n", page.bytes);
                goto done;
        }
        if (facts.missing)
        {
                portal_show(address_of record);
                host_say(log_error, host_label "give what it asks for: moonwater wifi sign-in NAME=VALUE...\n");
                goto done;
        }
        status = portal_submit(address_of record, address_of values, address_of facts);
        if (status == PORTAL_SIGNED)
        {
                portal_keep_accepted(address_of state, address_of record, address_of values);
                host_say(log, host_label "signed in: the network lets the internet through\n");
                failed = 0;
        }
        else
        {
                (void)portal_record_get(address_of record, "page", address_of page);
                host_say(log_error, host_label "%s: moonwater open %s\n",
                         status == PORTAL_NOT_SIGNED  ? (string_address) "the network still asks for a sign-in"
                         : status == PORTAL_NO_FORM   ? (string_address) "the page has no form to send"
                         : status == PORTAL_ELSEWHERE ? (string_address) "the form sends to another site, which is refused"
                                                      : (string_address) "the sign-in could not be made",
                         page.bytes);
        }
        portal_wake();
done:
        crypto_forget(values.bytes, values.used);
        byte_store_release(address_of state);
        byte_store_release(address_of record);
        byte_store_release(address_of values);
        byte_store_release(address_of page);
        return failed;
}

//      moonwater wifi's line for it, when the network asks for a sign-in.
static fn portal_status_line(void)
{
        byte_store state = {0};
        byte_store network = {0};
        p8 shown[RADIO_SSID_MOST * 4 + 1];

        if (portal_verdict() == PORTAL_CAPTIVE && portal_file(PORTAL_STATE, address_of state))
        {
                shown[0] = end;
                if (portal_record_get(address_of state, "network", address_of network) && network.used &&
                    network.used <= RADIO_SSID_MOST)
                        radio_display(shown, sizeof(shown), network.bytes, network.used);
                host_say(log, host_label "sign-in needed: %s asks for one before the internet "
                                         "(moonwater wifi sign-in)\n",
                         shown[0] ? shown : (p8 address_to) "the network");
        }
        byte_store_release(address_of state);
        byte_store_release(address_of network);
}
