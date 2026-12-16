/*
        Experimental C standard library

        ip -- links, addresses and routes

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater

        www.dawning.dev
*/

#ifndef STANDARD_MODERN_C_SHELL_NET
#define STANDARD_MODERN_C_SHELL_NET

#include "../net/net.c"
#include "../net/portal.c"   // a network that asks for a sign-in: the probe, the page read natively, the form submitted (src/sh/host/portal.c runs it)
#include "../net/feed.c"      // the signed feeds of MWFD_BASE_URL: verified and decoded, and fetched (canvas wallpaper curated's)
#include "../net/discovery.c" // how this machine is reached; it brings host_words.h, the state words read below
#include "../net/ipp.c"       // native IPP Everywhere client and mDNS _ipp._tcp / _ipps._tcp printer discovery
#include "../net/cups_shim.c" // lightweight local CUPS Unix-socket shim (/run/moonwater/cups.sock)

#define NET_STATE_DIR "/run/moonwater"
#define NET_WAKE_PATH NET_STATE_DIR "/net.wake"
#define NET_INTERNET_RUN NET_STATE_DIR "/internet"
#define NET_INTERNET_ROOT "/root/internet"
#define NET_WIFI_LIST "/root/wifi"
#define NET_DNS_PATH "/root/dns"
#define NET_DNS_ORDER_PATH "/root/dns.order"
#define NET_DNS_DEFAULT_PATH "/root/dns.default"
#define NET_DNS_INTERNAL_PATH "/root/dns.internal"
#define NET_DNS_SUFFIXES_PATH "/root/dns.internal.suffixes"
#define NET_DNS_LEASE NET_STATE_DIR "/dns.lease"
#define NET_WIFI_POWER "/root/wifi.power"
#define NET_WIRED_POWER "/root/wired.power"
#define NET_BLUETOOTH_LIST "/root/bluetooth"
#define NET_BLUETOOTH_POWER "/root/bluetooth.power"
// Internet sharing over Bluetooth: the word that says whether it is on (absent is off), the pid of the bt-network it
// started (under the state directory, so a boot takes it away), and the bridge that network access point is joined to.
#define NET_BLUETOOTH_SHARE "/root/bluetooth.share"
#define NET_BLUETOOTH_SHARE_PID NET_STATE_DIR "/bluetooth.share.pid"
#define NET_BLUETOOTH_SHARE_BRIDGE "pan0"
// The USB gadget system.c's lifeline makes, its network function, and what the computer at the other end reads of it.
#define NET_GADGET "/sys/kernel/config/usb_gadget/moonwater"
#define NET_GADGET_NETWORK NET_GADGET "/functions/ncm.usb0"
#define NET_GADGET_VENDOR "1d6b"
#define NET_GADGET_PRODUCT "0104"
#define NET_GADGET_MAKER "Moonwater"

/*
        The words this was called with come from the process, not from the
        shell's own table.

        A utility here is reached two ways: typed at a prompt, where the shell
        points program_argument at the words it just split, and exec'd by name
        -- which is how init starts `ip watch` -- where they are the real argv
        the kernel handed over. program_argument answers both; shell_argv only
        answers the first, and a tool reading it comes up with no arguments at
        all when something execs it.
*/
#define net_words() ((positive)program_argument_count())
#define net_word(at) program_argument((b32)(at))

/*
        The subset of ip that configures a machine.

                ip link                     what interfaces there are
                ip link set NAME up         bring one up
                ip addr                     what addresses they have
                ip addr add A.B.C.D/N dev NAME
                ip route                    what routes there are
                ip route add default via A.B.C.D [dev NAME]

        iproute2 accepts abbreviations of everything and a grammar that goes
        on for a manual. This takes the words it needs in the order iproute2
        takes them, accepts the usual short forms of the objects, and refuses
        anything else rather than guessing -- a networking command that half
        understands what it was told is worse than one that says it did not.

        The output is shaped like iproute2's because scripts read it with awk,
        not because anything here parses it back.
*/


/*
        Where this says what it did.

        Typed at a prompt, ip writes to the terminal like any other command.
        Started by init, it is a service, and a service that writes to the
        console is writing into whatever else is using it -- which is a real
        problem rather than an untidy one: the boot test reads that console
        back, and an asynchronous DHCP exchange lands wherever it lands.

        So the watcher writes to /dev/kmsg instead. printk serialises whole
        records, so a line from here can never appear in the middle of a line
        from somewhere else, and it ends up in dmesg where a system message
        belongs while still reaching the console. If /dev/kmsg will not open
        -- an older image without the node -- this falls back to writing the
        same words the ordinary way, which is worse but not silent.

        A record is one write, so the bytes are gathered until a newline
        rather than passed through as string_format produces them.

        And each record is its own open. The kernel lets one open of
        /dev/kmsg write ten records in five seconds and drops the rest
        without a word -- their count is said only when it is closed, which
        the watcher never does -- and a radio coming up says more than ten:
        the lease it took was in place and its line was not in the log. The
        handle held is for a child of the watcher (a confined one may not
        open anything) and for a node that went away since.
*/
static b32 net_kmsg_handle = -1;
static bipolar net_kmsg_owner;
static p8 net_kmsg_line[512];
static positive net_kmsg_used;

static COLD fn net_kmsg_record(void)
{
        bipolar fresh = -1;

        if (system_call(syscall(getpid)) == net_kmsg_owner)
                fresh = system_open_at(AT_FDCWD, "/dev/kmsg", 1 | O_CLOEXEC | O_NOFOLLOW);
        kmsg_write(fresh >= 0 ? fresh : net_kmsg_handle, net_kmsg_line, net_kmsg_used);
        if (fresh >= 0)
                system_close((b32)fresh);
}

static COLD fn net_kmsg(address_any data, positive length)
{
        p8 address_to bytes = (p8 address_to)data;
        positive at;

        if (!length)
                length = string_length(bytes);

        for (at = 0; at < length; at++)
        {
                if (bytes[at] == '\n' || net_kmsg_used + 1 >= sizeof net_kmsg_line)
                {
                        if (net_kmsg_used)
                                net_kmsg_record();

                        net_kmsg_used = 0;

                        if (bytes[at] == '\n')
                                continue;
                }

                net_kmsg_line[net_kmsg_used++] = bytes[at];
        }
}

//      The terminal by default; the kernel log once init owns this.
static writer net_out = log;

static COLD fn net_kmsg_close(void)
{
        if (net_kmsg_used)
                net_kmsg_record();
        if (net_kmsg_handle >= 0)
                (void)system_close(net_kmsg_handle);
        net_kmsg_handle = -1;
        net_kmsg_used = 0;
        net_out = log;
}

static fn net_flush(void)
{
        if (net_out == log)
                log_flush();
}

static COLD bool net_word_is(string_address word, const char *full, positive least)
{
        if (!word)
                return false;
        positive length = string_length(word);
        positive full_length = string_length((string_address)full);
        return length >= least && length <= full_length &&
               !string_compare_max(word, (string_address)full, length);
}

/* A refusal in ip's own voice, for the cases with no errno behind them: the
   grammar it was given is not one it knows. */
static COLD b32 net_ip_refused(const char address_to why)
{
        string_format(net_out, "ip: %s\n", (string_address)why);
        net_flush();

        return 1;
}

//      The errno the kernel gave, in the words libc gives it.
static COLD b32 net_refused(string_address doing, bipolar status)
{
        string_address text = status < 0 ? system_error_message(-status) : null;

        if (text)
                string_format(net_out, "ip: %s: %s\n", doing, text);
        else
                string_format(net_out, "ip: %s: failed (%p)\n", doing, (positive)(-status));

        net_flush();

        return 1;
}

//      What a netlink request answered, as ip's status: nothing to say when it worked.
static COLD b32 net_done(string_address doing, bipolar done)
{
        return done < 0 ? net_refused(doing, done) : 0;
}

/*
        One address written into the caller's bytes as text it can hand to %s.

        host_into answers with a length and not with a string, because it also
        fills a field in the middle of a longer line. Eight places here wanted
        the other thing, and every one of them wrote the terminator itself --
        eight chances to write it one byte early or one byte late, in a buffer
        whose length only the call site knows.
*/
static COLD string_address net_host_text(p8 address_to into, p32 host)
{
        into[host_into(into, host)] = end;

        return (string_address)into;
}

/*
        A.B.C.D/N split into the two halves it is written as.

        A missing prefix is /32 for an address, which is what iproute2 does
        and is almost never what was meant -- but guessing /24 from the first
        octet is the classful arithmetic that stopped being true in 1993, so
        the answer is to be literal and let the user say.
*/
static COLD bool net_split_prefix(string_address text, p32 address_to host,
                             p8 address_to bits)
{
        string_address slash = string_first_of(text, '/');
        string_address digits;
        p8 kept[64];
        bipolar parsed;
        positive prefix;
        positive length;

        length = slash ? (positive)(slash - text) : string_length(text);

        if (length >= sizeof(kept))
                return false;

        string_copy_max_end(kept, text, length);

        parsed = string_to_host(kept);

        if (parsed < 0)
                return false;

        address_to host = (p32)parsed;

        if (!slash)
        {
                address_to bits = 32;
                return true;
        }

        if (!string_get(slash + 1))
                return false;

        /* string_to_positive deliberately reads only the trailing digits of
           a general string, so `junk24` means 24 to its other callers.  A
           network prefix is a complete grammar token: accepting that suffix
           here silently configures a different route than the user wrote. */
        digits = slash + 1;
        if (!string_digits_checked(address_of digits, 10,
                                   address_of prefix) ||
            string_get(digits) || prefix > 32)
                return false;

        address_to bits = (p8)prefix;

        return true;
}

// The flags of a link, in the shape iproute2 writes them.
static COLD fn net_say_flags(p32 flags)
{
        static const struct { p32 bit; const char address_to name; } names[] = {
            {IFF_UP, "UP"}, {IFF_BROADCAST, "BROADCAST"},
            {IFF_LOOPBACK, "LOOPBACK"}, {IFF_RUNNING, "LOWER_UP"}};
        string_address between = (string_address) "";

        string_format(net_out, "<");
        for (positive at = 0; at < array_count(names); at++)
                if (flags & names[at].bit)
                {
                        string_format(net_out, "%s%s", between,
                                      (string_address)names[at].name);
                        between = (string_address) ",";
                }
        string_format(net_out, ">");
}

/*
        Which index is which name, gathered once.

        A route names its interface by index and wants printing by name, and
        the obvious answer -- look the name up while walking the routes -- is
        the one thing netlink will not do: a dump started inside a dump is
        refused with EBUSY, because the first is still in progress on the
        socket. So the links are walked first, into a table, and the route
        walk only reads it.
*/
typedef struct
{
        p32 index;
        p8 name[IFNAME_SIZE];
} net_name;

static netlink_buffer net_names;

static COLD bool net_name_seen(netlink_header address_to header, address_any context)
{
        netlink_buffer address_to names =
            (netlink_buffer address_to)context;
        netlink_link address_to link;
        string_address found = netlink_link_name(header, address_of link);
        net_name address_to entry;
        positive count = names->used / sizeof(net_name);

        if (!found)
                return true;

        if (names->used > positive_max - sizeof(net_name))
        {
                names->failed = true;
                return false;
        }
        if (!net_room(names, names->used + sizeof(net_name)))
                return false;

        entry = ((net_name address_to)names->bytes) + count;
        entry->index = link->index;
        string_copy_max_end(entry->name, found, IFNAME_SIZE - 1);
        names->used += sizeof(net_name);

        return true;
}

static COLD bool net_names_commit(netlink_buffer address_to next, bipolar status)
{
        if (status < 0 || next->failed)
        {
                netlink_forget(next);
                return false;
        }

        netlink_forget(address_of net_names);
        net_names = *next;
        memory_fill(next, 0, sizeof(*next));
        return true;
}

static COLD bipolar net_names_gather(b32 handle)
{
        netlink_buffer next = {0};
        bipolar status = netlink_dump(
            handle, RTM_GETLINK, sizeof(netlink_link), AF_UNSPEC,
            net_name_seen, address_of next);

        if (net_names_commit(address_of next, status))
                return 0;
        return status < 0 ? status : -ERROR_NO_MEMORY;
}

static PURE COLD string_address net_name_of(p32 index)
{
        positive at;
        positive count = net_names.used / sizeof(net_name);

        for (at = 0; at < count; at++)
        {
                net_name address_to entry = ((net_name address_to)net_names.bytes) + at;

                if (entry->index == index)
                        return entry->name;
        }

        return null;
}

//      The one interface `ip link show NAME` and `ip addr show [dev] NAME`
//      are asked about, as its index; 0 is every interface.
static p32 net_show_only;

static COLD bool net_link_line(netlink_header address_to header, address_any context)
{
        netlink_link address_to link;
        string_address name = netlink_link_name(header, address_of link);
        (void)context;

        if (!name || (net_show_only && link->index != net_show_only))
                return true;

        string_format(net_out, "%p: %w: ", (positive)link->index, writer_terminal_name, name);
        net_say_flags(link->flags);
        return string_report(net_out, true, " state %s\n",
                      (link->flags & IFF_UP) ? (string_address) "UP"
                                             : (string_address) "DOWN");
}

//      An address line wants the interface's name, and the address dump gives
//      only its index, so the name is looked up once per line rather than the
//      whole link table being held.
static COLD bool net_address_line(netlink_header address_to header, address_any context)
{
        netlink_address address_to body =
            netlink_message_body(header, sizeof(netlink_address));
        positive size = 0;
        positive label_size = 0;
        p8 address_to held;
        string_address label;
        p8 written[32];
        p32 host;

        if (!body)
                return true;

        held = (p8 address_to)netlink_find(header, sizeof(netlink_address),
                                           IFA_LOCAL, address_of size);
        label = (string_address)netlink_find(header, sizeof(netlink_address),
                                             IFA_LABEL,
                                             address_of label_size);
        if (!label_size || !label || !memory_first_of(label, 0, label_size))
                label = null;

        if (!held || size != 4 || body->family != AF_INET ||
            (net_show_only && body->index != net_show_only))
                return true;

        host = network_load_32(held);

        string_format(net_out, "%p: %w    inet %s/%p\n", (positive)body->index,
                      writer_terminal_name, label ? label : (string_address) "?",
                      net_host_text(written, host), (positive)body->prefix);

        (void)context;

        return true;
}

static COLD bool net_route_line(netlink_header address_to header, address_any context)
{
        netlink_route address_to body =
            netlink_message_body(header, sizeof(netlink_route));
        positive gateway_size = 0;
        positive destination_size = 0;
        positive out_size = 0;
        p8 address_to gateway;
        p8 address_to destination;
        p8 address_to out;
        p8 written[32];
        (void)context;

        if (!body)
                return true;

        gateway = (p8 address_to)netlink_find(
            header, sizeof(netlink_route), RTA_GATEWAY,
            address_of gateway_size);
        destination = (p8 address_to)netlink_find(
            header, sizeof(netlink_route), RTA_DST,
            address_of destination_size);
        out = (p8 address_to)netlink_find(
            header, sizeof(netlink_route), RTA_OIF, address_of out_size);

        if (body->family != AF_INET || body->table != RT_TABLE_MAIN)
                return true;

        /* Every IPv4 route value used below is exactly one p32.  A shorter
           attribute would read into padding or the next attribute; a longer
           one is not the route shape this formatter understands. */
        if ((gateway && gateway_size != 4) ||
            (destination && destination_size != 4) ||
            (out && out_size != 4))
                return true;

        if (destination)
                string_format(net_out, "%s/%p",
                              net_host_text(written, network_load_32(destination)),
                              (positive)body->destination_bits);
        else
                string_format(net_out, "default");

        if (gateway)
                string_format(net_out, " via %s",
                              net_host_text(written, network_load_32(gateway)));

        if (out)
        {
                p32 index = memory_load_unaligned(p32, out);
                string_address name = net_name_of(index);

                if (name)
                {
                        string_format(net_out, " dev %w", writer_terminal_name, name);
                }
                else
                        string_format(net_out, " dev %p", (positive)index);
        }

        return string_report(net_out, true, "\n");
}

//      The index of the link the user named.
static COLD bipolar net_index_of(b32 handle, string_address name)
{
        netlink_search search = {.wanted = name};
        bipolar status = netlink_link_find(handle, address_of search);

        return status < 0 ? status : (bipolar)search.index;
}


/*
        host NAME [SERVER]

        The server is normally the nameservers of /etc/resolv.conf, in order.
        It can be given instead, which is the only way to ask anything on a
        machine that has no resolv.conf -- which the boot image does not, and
        which is exactly when someone is trying to find out whether the
        network works at all.
*/
static COLD b32 net_host(void)
{
        p32 found = 0;
        p8 written[32];
        bipolar server;
        bipolar status;

        if (net_words() < 2)
        {
                string_format(net_out, "usage: host NAME [SERVER]\n");
                net_flush();
                return 1;
        }

        if (net_words() > 2)
        {
                server = string_to_host(net_word(2));

                if (server < 0)
                {
                        string_format(net_out, "host: %w is not an address\n",
                                      writer_terminal_quoted_name, net_word(2));
                        net_flush();
                        return 1;
                }
        }
        else
                server = -1;
        //      The answer is read in a confined child (net_apart), as wget's is.
        status = dns_resolve_apart(server, net_word(1), address_of found);

        switch (status)
        {
        case DNS_OK:
                string_format(net_out, "%w has address ", writer_terminal_quoted_name, net_word(1));
                string_format(net_out, "%s\n", net_host_text(written, found));
                break;
        case DNS_NO_SUCH_NAME:
                string_format(net_out, "host: %w: no such name\n", writer_terminal_quoted_name,
                              net_word(1));
                break;
        case DNS_NO_ADDRESS:
                string_format(net_out, "host: %w exists but has no address\n",
                              writer_terminal_quoted_name, net_word(1));
                break;
        case DNS_NO_REPLY:
                string_format(net_out, "host: no reply from the nameserver\n");
                break;
        case DNS_NO_SERVER:
                //      Not a bad answer -- no way to ask at all. Before an
                //      address exists there is no route to a nameserver, and
                //      saying the reply made no sense would send somebody
                //      looking at the wrong end of it.
                string_format(net_out, "host: cannot reach a nameserver; "
                                   "is the network up? try: ip auto\n");
                break;
        case DNS_REFUSED:
                string_format(net_out, "host: the nameserver refused the question\n");
                break;
        case DNS_NO_RANDOM:
                string_format(net_out, "host: secure randomness is not ready\n");
                break;
        case DNS_CONFINE:
                string_format(net_out, "host: cannot confine the lookup of %w "
                                       "here; nothing was asked\n",
                              writer_terminal_quoted_name, net_word(1));
                break;
        case DNS_APART:
                string_format(net_out, "host: the confined lookup died\n");
                break;
        default:
                string_format(net_out, "host: the reply made no sense\n");
                break;
        }

        net_flush();

        return status == DNS_OK ? 0 : 1;
}


/*
        fetch URL

        The body goes to standard output, so it redirects into a file or pipes
        into anything else the way every other tool here does. What went wrong
        goes to the log, which is where a script looking only at the bytes
        will not mistake it for content.
*/
static b32 net_fetch(void)
{
        p8 name[256];
        http_buffer body = {0};
        string_address path;
        p16 port;
        bool tls;
        bipolar status;
        b32 code = 0;

        if (net_words() < 2)
        {
                string_format(net_out, "usage: fetch http://host[:port]/path\n");
                goto failed;
        }

        status = http_split_into(net_word(1), name, sizeof name, address_of port,
                                 address_of path, address_of tls);

        //      A url that did not come apart is not a url whose scheme is
        //      worth reporting, so the shape is answered before the scheme.
        if (status < 0)
        {
                string_format(net_out, "fetch: %w is not a url this understands\n",
                              writer_terminal_quoted_name, net_word(1));
                goto failed;
        }

        if (tls)
        {
                string_format(net_out, "fetch: https is not implemented; this speaks "
                                   "http only. use wget\n");
                goto failed;
        }

        //      The url is handed over whole rather than the pieces above: the
        //      client resolves it, and a literal address needs no resolver,
        //      which is what makes the test able to fetch from a socket on
        //      loopback with no nameserver anywhere in sight. The exchange
        //      runs in a confined child (net_apart), and the body comes back
        //      to be written here.
        status = http_get_apart(net_word(1), address_of body, address_of code);

        static const struct { bipolar code; string_address fmt; } fetch_errors[] = {
            {HTTP_CONFINE, "fetch: cannot confine the download from %w here; nothing was fetched\n"},
            {HTTP_APART, "fetch: the confined download from %w died\n"},
            {HTTP_NO_HOST, "fetch: cannot resolve %w\n"},
            {HTTP_NO_ROUTE, "fetch: cannot reach %w\n"},
            {HTTP_NO_REPLY, "fetch: no reply from %w\n"},
            {HTTP_REBOUND, "fetch: refused %w: the name resolved to this machine or its link-local network\n"},
            {HTTP_PLAIN, "fetch: refused %w: plain http is off (moonwater security http)\n"},
        };
        for (positive at = 0; at < array_count(fetch_errors); at++)
                if (status == fetch_errors[at].code)
                {
                        string_format(net_out, fetch_errors[at].fmt,
                                      writer_terminal_quoted_name, name);
                        goto failed;
                }
        if (status == HTTP_STATUS)
                string_format(net_out, http_response_is_redirect(code)
                                           ? "fetch: %p, which is a redirect this does not follow\n"
                                           : "fetch: the server answered %p\n",
                              (positive)code);
        else if (status < 0)
                string_format(net_out, "fetch: the reply made no sense\n");
        else
        {
                bool short_write = body.used &&
                    system_write_all(1, body.bytes, body.used) != body.used;

                http_forget(address_of body);
                return short_write ? string_report(log_error, 1,
                                         "fetch: write error on standard output\n")
                                   : 0;
        }

failed:
        net_flush();
        http_forget(address_of body);
        return 1;
}


static const argument_option wget_options[] = {
    {"output-document", 'O', ARGUMENT_REQUIRED},
    {"quiet", 'q'},
    {"help", 'h'},
    {"version", 'V'},
    {"no-check-certificate", 'K'},
    {"spider", 's', ARGUMENT_LONG_ONLY},
    {null},
};

/* The way out that ends every certificate refusal, in GNU wget's words. */
#define NET_WGET_INSECURE "To connect to %w insecurely, use `--no-check-certificate'.\n"

/* wget's exit statuses are GNU wget's: 1 anything else, 2 a command line
   it cannot parse, 3 a file it cannot write, 4 the network, 6 a server
   refusing credentials, 8 a server answering with an error. */
#define WGET_GENERIC 1
#define WGET_USAGE 2
#define WGET_FILE 3
#define WGET_NETWORK 4
#define WGET_SSL 5
#define WGET_AUTH 6
#define WGET_SERVER 8

/* -O through a link: GNU wget writes wherever the link points, so -O
   /dev/stdout reaches the terminal, pipe or file behind it. Here the link
   is followed only where it and what it names belong to root or to the
   caller, and only to a character device, a FIFO, or the file already open
   as standard output -- which is then written through that descriptor, at
   its offset. Any other link to a regular file stays replaced rather than
   written through: planted in a shared directory it would aim a download
   at somebody's file. */
static COLD bipolar net_wget_stream_link(string_address output)
{
        file_facts link;
        file_facts target;
        file_facts standard;
        p32 me;
        positive kind;

        if (file_look_code(AT_FDCWD, output, AT_SYMLINK_NOFOLLOW,
                           address_of link) < 0 ||
            (link.mode & MODE_FORMAT) != MODE_LINK)
                return -1;
        me = (p32)system_call(syscall(geteuid));
        if ((link.owner && link.owner != me) ||
            file_look_code(AT_FDCWD, output, 0, address_of target) < 0)
                return -1;
        kind = target.mode & MODE_FORMAT;
        if (kind == MODE_FILE &&
            file_look_code(1, (string_address) "", AT_EMPTY_PATH,
                           address_of standard) >= 0 &&
            file_same_identity(address_of target, address_of standard))
                return 1;
        if ((kind != MODE_CHARACTER && kind != MODE_PIPE) ||
            (target.owner && target.owner != me))
                return -1;
        return file_open_same(AT_FDCWD, output, address_of target,
                              O_WRONLY | O_NOCTTY | O_CLOEXEC);
}

//      Why a download failed, in GNU wget's words where it has them.
static COLD b32 net_wget_failed(bipolar status, b32 code, p8 address_to where,
                                string_address output)
{
        p8 host[256];
        string_address path;
        p16 port;
        bool tls;

        if (http_split_into(where, host, sizeof host, address_of port,
                            address_of path, address_of tls))
                host[0] = end;
        switch (status)
        {
        case HTTP_SCHEME:
                return string_report(log_error, WGET_GENERIC,
                                     "%w: Unsupported scheme.\n",
                                     writer_terminal_quoted_name, where);
        case HTTP_BAD_URL:
                return string_report(log_error, WGET_GENERIC,
                                     "wget: %w is not a url this understands\n",
                                     writer_terminal_quoted_name, where);
        case HTTP_NO_HOST:
                return string_report(log_error, WGET_NETWORK,
                                     "wget: unable to resolve host address '%w'\n",
                                     writer_terminal_quoted_name, host);
        case HTTP_NO_ROUTE:
                return string_report(log_error, WGET_NETWORK,
                                     "wget: cannot reach %w\n",
                                     writer_terminal_quoted_name, host);
        case HTTP_NO_REPLY:
                return string_report(log_error, WGET_NETWORK,
                                     "wget: no reply from %w\n",
                                     writer_terminal_quoted_name, host);
        case HTTP_MALFORMED:
                return string_report(log_error, WGET_NETWORK,
                                     "wget: %w sent a reply this cannot read\n",
                                     writer_terminal_quoted_name, host);
        case HTTP_TLS:
                return string_report(log_error, WGET_NETWORK,
                                     "wget: TLS handshake with %w failed\n",
                                     writer_terminal_quoted_name, host);
        //      GNU wget's status 5, its line for each reason, and its hint
        //      for the way out.
        case HTTP_UNTRUSTED:
                return string_report(log_error, WGET_SSL,
                                     "ERROR: The certificate of '%w' is not trusted.\n"
                                     NET_WGET_INSECURE,
                                     writer_terminal_quoted_name, host,
                                     writer_terminal_quoted_name, host);
        case HTTP_MISMATCH:
                return string_report(log_error, WGET_SSL,
                                     "The certificate's owner does not match "
                                     "hostname '%w'\n" NET_WGET_INSECURE,
                                     writer_terminal_quoted_name, host,
                                     writer_terminal_quoted_name, host);
        case HTTP_EXPIRED:
        case HTTP_NOT_YET:
                return string_report(log_error, WGET_SSL,
                                     "ERROR: The certificate of '%w' %s.\n"
                                     NET_WGET_INSECURE,
                                     writer_terminal_quoted_name, host,
                                     status == HTTP_EXPIRED
                                         ? "has expired" : "is not yet activated",
                                     writer_terminal_quoted_name, host);
        //      GNU wget's line for a revoked certificate (its GnuTLS build's,
        //      which says the others above too); then one GNU wget has no
        //      equivalent for, for a status that could not be checked where
        //      it is required: must-staple without a good staple, or the
        //      tight tier's unreachable, stale or unreadable source.
        case HTTP_REVOKED:
                return string_report(log_error, WGET_SSL,
                                     "ERROR: The certificate of '%w' has been revoked.\n"
                                     NET_WGET_INSECURE,
                                     writer_terminal_quoted_name, host,
                                     writer_terminal_quoted_name, host);
        case HTTP_UNCHECKED:
                return string_report(log_error, WGET_SSL,
                                     "ERROR: Whether the certificate of '%w' is "
                                     "revoked could not be checked.\n"
                                     NET_WGET_INSECURE,
                                     writer_terminal_quoted_name, host,
                                     writer_terminal_quoted_name, host);
        //      Not a wrong clock but an unset one: it reads earlier than the
        //      system's own build, or than the last time the machine was sure,
        //      so no certificate date can be judged.
        case HTTP_CLOCK:
                return string_report(log_error, WGET_SSL,
                                     "ERROR: The system clock has not been set "
                                     "(it reads before this system was built), "
                                     "so the certificate of '%w' cannot be "
                                     "checked.\nRun `moonwater time sync`, or "
                                     "set it with `date -s`. To connect to %w "
                                     "insecurely, use `--no-check-certificate'.\n",
                                     writer_terminal_quoted_name, host,
                                     writer_terminal_quoted_name, host);
        //      The tight tier's: a public certificate that carries no proof
        //      it was logged, which is what a certificate issued in secret
        //      looks like.
        case HTTP_UNLOGGED:
                return string_report(log_error, WGET_SSL,
                                     "ERROR: The certificate of '%w' was not "
                                     "logged as Certificate Transparency asks "
                                     "(SCTs from two log operators).\n" NET_WGET_INSECURE,
                                     writer_terminal_quoted_name, host,
                                     writer_terminal_quoted_name, host);
        //      What `moonwater security` published does not read, so what
        //      it refuses is not known and no certificate is believed; the
        //      command writes it again.
        case HTTP_OVERLAY:
                return string_report(log_error, WGET_SSL,
                                     "ERROR: The certificate of '%w' cannot be "
                                     "checked: " TLS_OVERLAY_PATH " does not "
                                     "read. `moonwater security` says why.\n",
                                     writer_terminal_quoted_name, host);
        case HTTP_PLAIN:
                return string_report(log_error, WGET_GENERIC,
                                     "wget: refused %w: plain http is off "
                                     "(moonwater security http)\n",
                                     writer_terminal_quoted_name, where);
        case HTTP_PRIVATE:
                return string_report(log_error, WGET_GENERIC,
                                     "wget: refused a redirect to %w, an address "
                                     "that is not public\n",
                                     writer_terminal_quoted_name, where);
        case HTTP_REBOUND:
                return string_report(log_error, WGET_GENERIC,
                                     "wget: refused %w: the name resolved to this "
                                     "machine or its link-local network\n",
                                     writer_terminal_quoted_name, host);
        case HTTP_UNDECLARED:
                return string_report(log_error, WGET_GENERIC,
                                     "wget: %w sent more than %p bytes with no "
                                     "length declared; refused\n",
                                     writer_terminal_quoted_name, host,
                                     (positive)HTTP_UNDECLARED_MOST);
        case HTTP_DOWNGRADE:
                return string_report(log_error, WGET_GENERIC,
                                     "wget: refused an HTTPS to HTTP redirect "
                                     "to %w\n",
                                     writer_terminal_quoted_name, where);
        case HTTP_REDIRECTS:
                return string_report(log_error, WGET_SERVER,
                                     "%p redirections exceeded.\n",
                                     (positive)(HTTP_HOPS - 1));
        //      The network half runs in a confined child (net_apart): a
        //      kernel that cannot filter it fetches nothing, and a child
        //      killed by its filter or anything else is said apart.
        case HTTP_CONFINE:
                return string_report(log_error, WGET_GENERIC,
                                     "wget: cannot confine the download from "
                                     "%w here; nothing was fetched\n",
                                     writer_terminal_quoted_name, host);
        case HTTP_APART:
                if (!net_apart_signal)
                        return string_report(log_error, WGET_NETWORK,
                                             "wget: the confined download "
                                             "from %w gave no answer\n",
                                             writer_terminal_quoted_name, host);
                return string_report(log_error, WGET_NETWORK,
                                     "wget: the confined download from %w "
                                     "died (signal %p)\n",
                                     writer_terminal_quoted_name, host,
                                     (positive)net_apart_signal);
        //      GNU wget's own line, and its file I/O status.
        case HTTP_WRITE:
                return string_report(log_error, WGET_FILE,
                                     "Cannot write to '%w' (%s).\n",
                                     writer_terminal_quoted_name, output,
                                     file_reason(http_write_failure));
        case HTTP_STATUS:
                refuse_if(code == 401, WGET_AUTH, "Username/Password Authentication Failed.\n");
                //      --spider names output null, and says GNU wget's line.
                if (!output && !http_response_is_redirect(code))
                        return string_report(log_error, WGET_SERVER,
                                             "Remote file does not exist -- "
                                             "broken link!!!\n");
                //      wget follows every redirect it is given a place for.
                if (http_response_is_redirect(code))
                        return string_report(log_error, WGET_SERVER,
                                             "ERROR: Redirection (%p) without "
                                             "location.\n", (positive)code);
                return string_report(log_error, WGET_SERVER,
                                     "wget: %w returned %p\n",
                                     writer_terminal_quoted_name, host,
                                     (positive)code);
        }
        return string_report(log_error, WGET_GENERIC, "wget: download failed\n");
}

/*
        wget [ -q ] [ -O FILE ] [ --no-check-certificate ] URL

        BusyBox's subset of GNU wget, with GNU's defaults: save the body under
        the URL's last component -- as NAME.1, NAME.2 and on when that name is
        taken -- or under -O, which replaces; follow redirects; exit with
        GNU's statuses. HTTPS is the reason this exists; fetch remains the
        small plaintext tool.
*/
static b32 net_wget(void)
{
        file_taking taking = {
            .program = (string_address) "wget",
            .options = wget_options,
        };
        string_address url;
        string_address output;
        p8 name[256];
        p8 leaf[256];
        p8 numbered[256 + 24];
        static p8 where[HTTP_URL_MAX];
        static p8 escaped[HTTP_URL_MAX];
        string_address path;
        p16 port;
        bool tls;
        bool quiet;
        bool check_cert;
        bipolar dest = -1;
        bipolar status;
        b32 code = 0;
        bool own_file = false;
        bool own_stream = false;
        file_staged_name staged;

        if (!file_take(address_of taking))
                return WGET_USAGE;

        if (file_meta(address_of taking,
                      (string_address) "[-q] [-O FILE] [--no-check-certificate] "
                                       "[--spider] URL",
                      log))
        {
                log_flush();
                return 0;
        }

        if (taking.first >= (positive)program_argument_count())
        {
                string_format(log_error, "wget: missing URL\n");
                return string_report(log_error, WGET_GENERIC,
                                     "Usage: wget [-q] [-O FILE] "
                                     "[--no-check-certificate] [--spider] URL\n");
        }

        if (taking.first + 1 < (positive)program_argument_count())
        {
                return string_report(log_error, WGET_GENERIC,
                                     "wget: extra operand '%w'\n",
                                     writer_terminal_quoted_name,
                                     program_argument((b32)(taking.first + 1)));
        }

        url = program_argument((b32)taking.first);
        /* A space, a backslash or a byte past ASCII in the URL is fetched
           escaped, as GNU wget and curl fetch it; one too long to escape is
           named as it was typed. */
        if (!http_url_escape(url, string_length(url), true, escaped,
                             sizeof escaped))
                url = (string_address)escaped;
        if (string_length(url) >= sizeof where)
                return string_report(log_error, WGET_GENERIC, "wget: URL too long\n");
        quiet = (taking.flags & FILE_FLAG('q')) != 0;
        check_cert = (taking.flags & FILE_FLAG('K')) == 0;
        output = file_option_value(address_of taking, 'O');

        status = http_split_into(url, name, sizeof name, address_of port,
                                 address_of path, address_of tls);
        return_if(status, net_wget_failed(status, 0, url, null));

        /* --spider asks HEAD at every hop, as GNU wget does, and keeps
           nothing; GNU wget still makes an -O file, empty, and so does this
           (on success: a failed fetch publishes no file here). */
        if ((taking.flags & FILE_FLAG('s')) && !output)
        {
                if (!quiet)
                        string_format(log_error, "Spider mode enabled. Check if "
                                                 "remote file exists.\n%w\n",
                                      writer_terminal_quoted_name, url);
                string_copy_bounded(where, url, sizeof where);
                status = http_run_apart(url, address_of http_manners_spider, check_cert, -1, null, address_of code, where, null);
                if (status)
                        return net_wget_failed(status, code, where, null);
                if (!quiet)
                        string_format(log_error, "Remote file exists.\n");
                log_flush();
                return 0;
        }

        if (output && string_equals(output, (string_address) "-"))
                dest = 1;
        else if (output && (dest = net_wget_stream_link(output)) >= 0)
                own_stream = dest != 1;
        else
        {
                /* A device or FIFO is written into, as GNU wget does, never
                   replaced: as root, -O /dev/null would otherwise put a
                   regular file where the device was. Without -O a name that
                   is taken is left alone for the next number, and a
                   directory there is GNU's "Is a directory"; publication
                   refuses to replace a name that appears meanwhile. */
                bool named = output != null;

                if (!named)
                        http_url_leaf(path, leaf, sizeof leaf);
                output = named ? output : leaf;
                for (positive copy = 1;; copy++)
                {
                        file_facts taken;

                        dest = file_staged_name_open(
                            address_of staged, output, 0666 & ~file_umask(),
                            FILE_STAGED_STREAM_SPECIAL |
                                (named ? 0 : FILE_STAGED_NO_REPLACE));
                        if (named || dest != -ERROR_EXISTS || copy > 999999)
                                break;
                        if (file_look_code(AT_FDCWD, output, 0,
                                           address_of taken) >= 0 &&
                            (taken.mode & MODE_FORMAT) == MODE_DIRECTORY)
                        {
                                dest = -ERROR_IS_DIRECTORY;
                                break;
                        }
                        positive used = string_length(leaf);

                        memory_copy(numbered, leaf, used);
                        numbered[used++] = '.';
                        numbered[used + positive_into(numbered + used, copy)] = end;
                        output = numbered;
                }
                if (dest < 0)
                        return named ? string_report(log_error, WGET_GENERIC,
                                                     "%w: %s\n",
                                                     writer_terminal_quoted_name,
                                                     output, file_reason(dest))
                                     : string_report(log_error, WGET_FILE,
                                                     "Cannot write to '%w' (%s).\n",
                                                     writer_terminal_quoted_name,
                                                     output, file_reason(dest));
                own_file = true;
        }

        if (!quiet)
        {
                string_format(log_error, "%w\nSaving to: '%w'\n", writer_terminal_quoted_name, url,
                              writer_terminal_quoted_name, output);
        }

        string_copy_bounded(where, url, sizeof where);
        status = taking.flags & FILE_FLAG('s')
                     ? http_run_apart(url, address_of http_manners_spider, check_cert, -1, null, address_of code, where, null)
                     : http_fetch_to_apart(url, dest, check_cert,
                                           address_of code, where);
        if (own_stream)
                system_close((positive)dest);

        if (status)
        {
                if (own_file)
                        file_staged_name_abort(address_of staged);
                return net_wget_failed(status, code, where, output);
        }

        if (own_file)
        {
                //      A downloaded image has to survive the power that may
                //      go straight after it.
                bipolar published = file_staged_name_publish(address_of staged,
                                                            true);

                if (published < 0)
                        return string_report(log_error, WGET_FILE,
                                             "Cannot write to '%w' (%s).\n",
                                             writer_terminal_quoted_name,
                                             output, file_reason(published));
        }

        return 0;
}


/*
        /etc/resolv.conf: what the network handed out, or what was kept.

        Since the owner's order of 2026-11-16 the file names the default
        list, Cloudflare's 1.1.1.1 and 1.0.0.1 unless `moonwater dns default
        ADDRESS...` kept another in /root/dns.default, and then the resolver
        the DHCP server gave, the fallback (net_resolver_choose_at);
        `moonwater dns ADDRESS...` keeps
        servers in /root/dns, which are written instead, in the order they
        were given, whatever a lease says; and `moonwater dns auto` asks for
        the order below, the network's resolver and nothing behind it. A
        name of the network's own goes to the network's resolver first in
        every order, unless `moonwater dns internal off` was said
        (dns_name_internal in net.c). What follows is why auto
        is network first, and it holds for anyone who chooses it:

        This replaces two orders. Public resolver first cost every machine on
        every network one name in the clear per lookup, to a third party,
        before the network's own resolver (which knows the names inside the
        network and is the only one that should be told them) was asked at
        all. Public resolver second, which came after it, was better but still
        sent every name the network's resolver gave no answer to on to
        Cloudflare, on a private or split-horizon network, which is a third
        party told what the machine looked for whenever the router was down.
        A machine that wants a second resolver says so with moonwater dns.

        Order is the whole of the policy. Putting it here rather than in the
        resolver means changing which server is preferred is one line in a
        file, not a rebuild.
*/
static COLD bipolar net_write_resolv_servers(string_address path,
                                             const p32 address_to servers,
                                             positive count)
{
        p8 line[32 * DNS_SERVERS_MAX];
        positive used = 0;

        for (positive at = 0; at < count && at < DNS_SERVERS_MAX; at++)
        {
                memory_copy(line + used, "nameserver ", 11);
                used += 11 + host_into(line + used + 11, servers[at]);
                line[used++] = '\n';
        }

        //      The file a lease writes survives the power going with it. It is
        //      the machine's, read by every user: 0644 whatever the umask of the
        //      shell that set the servers (0600 under 077, and no lookup of any
        //      user's had a server to ask).
        return file_publish_with(path, line, used, 0644, true, FILE_STAGED_EXACT_MODE);
}

static COLD bipolar net_write_resolv_to(string_address path, p32 nameserver)
{
        const p32 server = nameserver ? nameserver : DNS_FALLBACK;

        return net_write_resolv_servers(path, address_of server, 1);
}

/*
        /root/dns: the servers `moonwater dns` kept, one line of up to
        DNS_SERVERS_MAX dotted addresses. A file that has anything else on
        it -- a fourth address, a word that is no address, one a lease could
        not hand out (none, a group's, everybody's) -- is no choice at all,
        and the lease's resolver is used as if the file were not there: a
        hand edit that misspells an address must not leave a machine with a
        half of the servers it meant.
*/
static COLD bool net_dns_usable(bipolar host)
{
        return host > 0 && (host >> 24) && host < 0xe0000000;
}

static COLD positive net_dns_kept_at(string_address path, p32 address_to into)
{
        p8 text[96];
        bipolar got = host_read_state(path, text, sizeof(text));
        positive count = 0;
        positive at = 0;

        if (got < 0)
                got = 0;
        //      A file that fills the buffer may be longer than it, and what
        //      the cut keeps is not the whole of the file.
        if (got >= (bipolar)sizeof(text) - 1)
                return 0;
        got = host_word_end(text, got);

        while (got > 0 && at < (positive)got)
        {
                p8 word[24];
                positive length = 0;
                bipolar host;

                at += string_span_max(text + at, (positive)got - at,
                                      string_set_blanks);
                while (at + length < (positive)got && text[at + length] != ' ' &&
                       text[at + length] != '\t')
                        length++;
                if (!length)
                        break;
                if (length >= sizeof(word) || count == DNS_SERVERS_MAX)
                        return 0;

                memory_copy(word, text + at, length);
                word[length] = end;
                host = string_to_host(word);
                if (!net_dns_usable(host))
                        return 0;
                into[count++] = (p32)host;
                at += length;
        }

        return count;
}

/*
        The servers a lease is written as. The person's own list, kept, wins.
        Without one, Moonwater's default: the default list (Cloudflare's
        1.1.1.1 and 1.0.0.1 unless /root/dns.default, which `moonwater dns
        default ADDRESS...` keeps as /root/dns is kept, names others), and
        the lease's own server behind them while there is room for it, the
        fallback when they give no answer. `moonwater dns auto`
        (network_first, /root/dns.order holding network) is the order before
        it: the lease's server, else the public one, alone.

        A public resolver first is told every name, and says "no such name"
        of one only the network knows, which the walk believes; so a name of
        the network's own (dns_name_internal in net.c: one label, or under
        one of the suffixes) is asked of the lease's server first, whatever
        this order is, unless `moonwater dns internal off` was said.
*/
#define NET_DNS_DEFAULT_FIRST 0x01010101u
#define NET_DNS_DEFAULT_SECOND 0x01000001u

//      The default list: the one kept at path, or 1.1.1.1 and 1.0.0.1.
static COLD positive net_dns_defaults_at(string_address path, p32 address_to into)
{
        positive count = net_dns_kept_at(path, into);

        if (count)
                return count;
        into[0] = NET_DNS_DEFAULT_FIRST;
        into[1] = NET_DNS_DEFAULT_SECOND;
        return 2;
}

static COLD positive net_resolver_choose_at(string_address path, string_address defaults,
                                            bool network_first, p32 nameserver,
                                            p32 address_to into)
{
        positive count = net_dns_kept_at(path, into);
        bool named = false;

        if (count)
                return count;
        if (network_first)
        {
                into[count++] = nameserver ? nameserver : DNS_FALLBACK;
                return count;
        }
        count = net_dns_defaults_at(defaults, into);
        for (positive at = 0; at < count; at++)
                named |= into[at] == nameserver;
        if (nameserver && !named && count < DNS_SERVERS_MAX)
                into[count++] = nameserver;
        return count;
}

/*
        The suffixes of the network's own names, as `moonwater dns internal
        suffixes` takes them: one to NET_DNS_SUFFIXES of them, a blank
        apart, each a dot and labels of letters, digits and dashes (1 to 63
        bytes each, 63 in all), named once; into into as the line a lookup
        reads (small letters, a blank apart). The count, or 0 for anything
        else.
*/
#define NET_DNS_SUFFIXES 8
#define NET_DNS_SUFFIXES_ROOM 520

static COLD positive net_dns_suffixes_normal(const p8 address_to text, positive length,
                                             p8 address_to into)
{
        positive at = 0, used = 0, count = 0;

        into[0] = end;
        while (at < length)
        {
                positive size = 0, label = 0;

                while (at < length && (text[at] == ' ' || text[at] == '\t'))
                        at++;
                while (at + size < length && text[at + size] != ' ' && text[at + size] != '\t')
                        size++;
                if (!size)
                        break;
                if (count == NET_DNS_SUFFIXES || size < 2 || size > 63 || text[at] != '.' ||
                    used + size + 2 > NET_DNS_SUFFIXES_ROOM)
                        return 0;
                if (count)
                        into[used++] = ' ';
                for (positive c = 0; c < size; c++)
                {
                        p8 letter = text[at + c];

                        letter = letter >= 'A' && letter <= 'Z' ? (p8)(letter + 32) : letter;
                        if (letter == '.')
                        {
                                if (c && !label)
                                        return 0;
                                label = 0;
                        }
                        else if ((letter >= 'a' && letter <= 'z') ||
                                 (letter >= '0' && letter <= '9') || letter == '-')
                                label++;
                        else
                                return 0;
                        if (label > 63)
                                return 0;
                        into[used + c] = letter;
                }
                if (!label)
                        return 0;
                into[used + size] = end;
                //      Named once.
                for (positive before = 0, word = 0; before < used; before += word + 1)
                {
                        word = 0;
                        while (into[before + word] != ' ')
                                word++;
                        if (word == size && !memory_compare(into + before, into + used, size))
                                return 0;
                }
                used += size;
                count++;
                at += size;
        }
        into[used] = end;
        return count;
}

/*
        The two lines a lookup reads (DNS_INTERNAL_PATH, net.c's
        dns_name_internal): routing on with its suffixes, or off; and the
        default list's servers, which are public as the table's are. Into
        text, which has DNS_INTERNAL_ROOM bytes; its length.
*/
static COLD positive net_dns_internal_compose(bool on, string_address suffixes,
                                              const p32 address_to defaults,
                                              positive count, p8 address_to text)
{
        p8 host[24];

        text[0] = end;
        if (on)
        {
                string_append_bounded((string_address)text, "suffixes ", DNS_INTERNAL_ROOM);
                string_append_bounded((string_address)text, suffixes, DNS_INTERNAL_ROOM);
        }
        else
                string_append_bounded((string_address)text, "off", DNS_INTERNAL_ROOM);
        string_append_bounded((string_address)text, "\npublic", DNS_INTERNAL_ROOM);
        for (positive at = 0; at < count; at++)
        {
                string_append_bounded((string_address)text, " ", DNS_INTERNAL_ROOM);
                string_append_bounded((string_address)text, net_host_text(host, defaults[at]),
                                      DNS_INTERNAL_ROOM);
        }
        string_append_bounded((string_address)text, "\n", DNS_INTERNAL_ROOM);
        return string_length((string_address)text);
}

//      Whether `moonwater dns auto` asked for the network's server first.
static COLD bool net_dns_network_first(void)
{
        p8 word[16];

        return host_read_word(NET_DNS_ORDER_PATH, word, sizeof(word)) > 0 &&
               string_equals((string_address)word, "network");
}

static COLD positive net_resolver_choose(p32 nameserver, p32 address_to into)
{
        return net_resolver_choose_at(NET_DNS_PATH, NET_DNS_DEFAULT_PATH,
                                      net_dns_network_first(), nameserver, into);
}

static COLD bipolar net_write_resolv(p32 nameserver)
{
        p32 chosen[DNS_SERVERS_MAX];
        positive count = net_resolver_choose(nameserver, chosen);

        return net_write_resolv_servers((string_address) "/etc/resolv.conf",
                                        chosen, count);
}

/*
        The resolver the lease named, kept for `moonwater dns auto`, which is
        asked from another process and has to write the file the next lease
        would. Not a setting: it is gone with the power, as the lease is.
*/
static COLD fn net_dns_lease_note(p32 nameserver)
{
        p8 text[24];
        positive length = nameserver ? host_into(text, nameserver) : 0;

        if (length)
                text[length++] = '\n';
        (void)file_publish_bytes((string_address)NET_DNS_LEASE, text, length,
                                 0644 & ~file_umask(), false);
}

static COLD p32 net_dns_lease(void)
{
        p8 text[24];
        bipolar got = host_read_word(NET_DNS_LEASE, text, sizeof(text));
        bipolar host = got > 0 ? string_to_host(text) : -1;

        return net_dns_usable(host) ? (p32)host : 0;
}

/*
        ip auto -- the whole thing, without being told anything.

        Find a link that is not loopback, bring it up, ask for a lease, and
        apply what comes back. This is what "the network just works" means in
        practice, and it is deliberately userspace rather than kernel: the
        kernel's own IP_PNP runs once, before init, for one interface, and
        cannot write a resolv.conf or try again when a cable is plugged in.

        Every step says what it did, because the failure that matters is not
        an error code but the machine coming up silently unreachable.
*/

/*
        What this machine is holding, and since when.

        A lease has a renewal boundary (T1), a rebinding boundary (T2), and an
        expiry.  Failed requests are retried within the remaining interval;
        the address is kept until a server rejects it or expiry is reached.
        Nothing else here needs a clock, so this is the only place one is read.
*/
typedef struct
{
        p32 index;
        p8 name[IFNAME_SIZE];
        p8 hardware[6];
        dhcp_lease lease;
        positive taken;
        p32 retry;
        bool address_owned;
        bool route_owned;
        bool lost;
        //      The link's count of carrier losses when the lease was asked
        //      for, where the kernel keeps one.
        bool carrier_counted;
        p32 carrier_downs;
} net_holding;

/* The lease clock is CLOCK_BOOTTIME: a lease runs out on the server's clock
   while this machine sleeps, and the monotonic clock stops for a suspend, so
   an hour's lease taken before a night asleep still looked half new in the
   morning and the address stayed on the wire after the server had given it
   to somebody else. */
static positive net_seconds(void)
{
        timespec stamp = {0, 0};
        positive now = 0;

        if (clock_gettime(CLOCK_BOOTTIME, address_of stamp) >= 0 &&
            stamp.tv_sec >= 0)
                now = (positive)stamp.tv_sec * NETWORK_NANOSECONDS +
                      (positive)stamp.tv_nsec;

        //      A clock that will not answer leaves every lease looking
        //      expired, so an address is never kept beyond an unknown
        //      deadline. Zero is that answer, and the clock's first second
        //      is when a boot takes its lease, so it reads 1.
        return now ? now / NETWORK_NANOSECONDS + 1 : 0;
}

/*
        Discovery, when the network has changed (src/net/discovery.c): as
        the watcher starts, at a lease that is new or has moved, and when a
        link comes or goes, which is asked at most once a
        NET_DISCOVERY_LINK_EVERY. The gather is a child's child, so neither
        the lease nor the watcher's loop waits on it and init reaps it; each
        lookup has its time limit (about a second, and three for the
        trace), so it ends of itself. With discovery off, or both its
        lookups off, nothing is started and nothing leaves
        (discovery_auto_wanted).
*/
#define NET_DISCOVERY_LINK_EVERY 30

static COLD fn net_discovery_soon(bool link)
{
        static positive link_last;
        discovery_settings settings;
        positive now = net_seconds();
        bipolar child;

        if (link && link_last && now - link_last < NET_DISCOVERY_LINK_EVERY)
                return;
        discovery_settings_read(address_of settings);
        if (!discovery_auto_wanted(address_of settings))
                return;
        if (link)
                link_last = now;
        child = system_fork();
        if (!child)
        {
                if (!system_fork())
                {
                        discovery_found found;
                        discovery_here here;

                        discovery_gather(address_of settings, address_of found,
                                         address_of here);
                }
                system_call_1(syscall(exit_group), 0);
        }
        if (child > 0)
        {
                positive status = 0;

                (void)system_wait4_retry(child, address_of status, 0, null);
        }
}

/* Deleting state which the kernel already discarded is the same outcome as
   deleting it ourselves. A vanished interface reports ENODEV; absent
   routes are reported as ESRCH or ENOENT, and an absent address as
   EADDRNOTAVAIL, which is what the kernel's own lifetime check leaves
   behind when it removes a leased address at expiry. */
static COLD bool net_change_gone(bipolar status)
{
        return status >= 0 || status == -ERROR_NO_ENTRY ||
               status == -ERROR_NO_PROCESS || status == -ERROR_NO_DEVICE ||
               status == -EADDRNOTAVAIL;
}

static COLD bool net_holds_address(const net_holding address_to held, p32 index,
                              const dhcp_lease address_to lease)
{
        return held && held->index == index &&
               held->lease.address == lease->address &&
               dhcp_prefix_of(held->lease.mask) == dhcp_prefix_of(lease->mask);
}

static COLD bool net_holds_route(const net_holding address_to held, p32 index,
                            const dhcp_lease address_to lease)
{
        if (!held)
                return !lease->router;

        return held->lease.router == lease->router &&
               (!lease->router || held->index == index);
}

/* Kernel objects are removed only when an exclusive create, or a transition
   from an object already owned here, established that right.  A matching
   address or route discovered at process start remains somebody else's. */
static COLD bool net_owns_address(const net_holding address_to held)
{
        return held && held->index && held->lease.address &&
               held->address_owned;
}

static COLD bool net_owns_route(const net_holding address_to held)
{
        return held && held->index && held->lease.router && held->route_owned;
}

static COLD bool net_ownership_next(bool owned, bool changed, bool installed,
                               bool exists)
{
        return exists && (changed ? installed : owned);
}

/* Unsigned subtraction deliberately treats a clock failure or regression as
   an expired lease: keeping an address past the server's deadline can create
   an address collision, while releasing it merely requires reacquisition. */
static COLD bool net_lease_expired_at(const net_holding address_to held,
                                 positive now)
{
        if (!held || !held->index || !held->lease.seconds)
                return false;

        return !now || !held->taken || now < held->taken ||
               now - held->taken >= held->lease.seconds;
}

/* A server picks T1 and T2 for the lease it hands out, and a T1 of a second on
   a lease of an hour makes a client fork, ask, rewrite resolv.conf and log every
   second for as long as the server says so. The renewal is not scheduled sooner
   than ten seconds after the lease was taken, or than half the lease where that
   is shorter (a lease of three seconds is renewed at one, as it says): the lease
   is taken as it was given and the interval is the client's own. */
#define NET_RENEW_FLOOR_SECONDS 10

static COLD positive net_lease_due_in(const net_holding address_to held,
                                 positive now)
{
        positive gone;
        positive retry;
        positive floor;

        if (!held || !held->index || !held->lease.seconds)
                return 0;
        if (held->lost || net_lease_expired_at(held, now))
                return 1;

        gone = now - held->taken;
        retry = held->retry ? held->retry : held->lease.renewal;
        floor = min(held->lease.seconds / 2, (positive)NET_RENEW_FLOOR_SECONDS);
        if (retry && retry < floor)
                retry = floor;
        if (!retry || retry > held->lease.seconds)
                retry = held->lease.seconds;
        return gone >= retry ? 1 : retry - gone;
}

static COLD bool net_lease_rebinding_at(const net_holding address_to held,
                                   positive now)
{
        return held && held->index && held->taken && held->lease.rebinding &&
               now >= held->taken &&
               now - held->taken >= held->lease.rebinding;
}

/* A request never waits beyond the next state boundary.  This is observable
   for very short but legal leases: a four-second socket deadline must not keep
   using an address after T2 or expiry. */
static COLD positive net_lease_attempt_time(const net_holding address_to held,
                                       positive now, bool rebinding)
{
        positive gone;
        positive boundary;
        positive remaining;

        if (!held || net_lease_expired_at(held, now))
                return 0;
        gone = now - held->taken;
        boundary = rebinding ? held->lease.seconds : held->lease.rebinding;
        if (!boundary || gone >= boundary)
                return 0;
        remaining = boundary - gone;
        return remaining < 4 ? remaining : 4;
}

/* RFC 2131 retries half way to the next state boundary, with sixty seconds as
   the normal floor.  A short remaining lease clamps that floor at the boundary
   so RENEWING cannot run past T2 and REBINDING cannot run past expiry. */
static COLD fn net_lease_retry_after(net_holding address_to held, positive now,
                                bool attempted_rebinding)
{
        positive gone;
        positive boundary;
        positive remaining;
        positive delay;

        if (!held || net_lease_expired_at(held, now))
                return;

        gone = now - held->taken;
        if (!attempted_rebinding &&
            (!held->lease.rebinding || gone >= held->lease.rebinding))
        {
                held->retry = (p32)gone;
                return;
        }

        boundary = attempted_rebinding ? held->lease.seconds
                                       : held->lease.rebinding;
        remaining = boundary - gone;
        delay = remaining / 2;
        if (delay < 60)
                delay = 60;
        if (delay > remaining)
                delay = remaining;
        held->retry = (p32)(gone + delay);
}

/* A lease's default route. The router is on the leased prefix, or the lease
   is a /32 whose router is off it, which dhcp_lease_usable allows because
   the clouds hand them out: then the kernel is told the router is on the
   link, as dhclient's script and systemd-networkd do, since it refuses a
   gateway no address covers ("Nexthop has invalid gateway"), and that
   refusal rolled the whole lease back. */
static COLD bipolar net_lease_route(b32 handle, const dhcp_lease address_to lease,
                                    p32 index, bool exclusive)
{
        p32 mask = lease->mask ? lease->mask : 0xffffff00u;

        return netlink_route_change(
            handle, RTM_NEWROUTE,
            NLM_REQUEST | NLM_ACK | NLM_CREATE |
                (exclusive ? NLM_EXCLUSIVE : NLM_REPLACE),
            0, 0, lease->router, index,
            (lease->router & mask) != (lease->address & mask)
                ? NETLINK_ROUTE_ONLINK
                : 0);
}

static COLD fn net_rollback_record(bipolar status,
                              bipolar address_to first)
{
        if (!net_change_gone(status) && !*first)
                *first = status;
}

/* host/portal.c's prober: started for a lease the watcher holds, ended with
   it. */
static COLD fn portal_watch_start(string_address link, p32 index,
                                  const dhcp_lease address_to lease);
static COLD fn portal_watch_stop(bool keep);

static COLD bipolar net_holding_release(b32 handle, net_holding address_to held)
{
        bipolar failed = 0;

        if (!held || !held->index)
                return 0;
        //      The network the prober asked about is let go of with it.
        portal_watch_stop(false);

        /* Each object is let go of once: what is deleted is no longer owned,
           so a release that stopped part way (the next step refused, the
           kernel having taken the address back at expiry) resumes with what
           is left instead of failing again on what is already done. */
        if (net_owns_route(held))
        {
                bipolar status = netlink_route_delete(
                    handle, 0, 0, held->lease.router, held->index);

                net_rollback_record(status, address_of failed);
                if (net_change_gone(status))
                        held->route_owned = false;
        }

        if (net_owns_address(held))
        {
                bipolar status = netlink_address_delete(
                    handle, held->index, held->lease.address,
                    dhcp_prefix_of(held->lease.mask));

                net_rollback_record(status, address_of failed);
                if (net_change_gone(status))
                        held->address_owned = false;
        }

        /* Once the address is no longer ours, a DHCP-provided resolver is no
           longer ours either.  Keep the servers moonwater dns kept, or the
           always-available fallback, as the complete resolver file, using
           the same checked atomic publication path as lease installation. A
           file that cannot be written is said and left: holding the lease
           for the sake of a name server would leave a machine that has let
           go of its address with neither. */
        {
                bipolar status = net_write_resolv(0);

                net_dns_lease_note(0);

                if (status < 0)
                        (void)net_refused((string_address) "write resolv.conf",
                                          status);
        }

        if (!failed)
                memory_fill(held, 0, sizeof(*held));
        return failed;
}

/* Put the kernel back on the previous lease after any later step fails. The
   old address is restored before its route; a new route is removed before
   its address. Failures are remembered, but every independent cleanup is
   still attempted so one refusal cannot strand the rest. */
static COLD bipolar net_lease_rollback(
    b32 handle, const net_holding address_to previous,
    p32 index, const dhcp_lease address_to lease,
    bool address_changed, bool route_installed, bool route_removed)
{
        bipolar failed = 0;

        if (address_changed && net_owns_address(previous))
        {
                bipolar status = netlink_address_lease(
                    handle, previous->index, previous->lease.address,
                    dhcp_prefix_of(previous->lease.mask),
                    previous->lease.seconds, false);
                if (status < 0 && !failed)
                        failed = status;
        }

        if (route_installed || route_removed)
        {
                bool same = false;

                if (net_owns_route(previous))
                {
                        bipolar status = net_lease_route(
                            handle, address_of previous->lease,
                            previous->index, false);
                        if (status < 0 && !failed)
                                failed = status;
                        same = lease->router == previous->lease.router &&
                               index == previous->index;
                }

                //      The new route goes unless restoring the old one
                //      already put back that very route.
                if (route_installed && lease->router && !same)
                        net_rollback_record(
                            netlink_route_delete(handle, 0, 0,
                                                 lease->router, index),
                            address_of failed);
        }

        /* address_changed includes a prefix-only replacement.  The newly
           installed address is therefore always distinct from the previous
           kernel object and must be removed on rollback. */
        if (address_changed)
                net_rollback_record(
                    netlink_address_delete(handle, index, lease->address,
                                           dhcp_prefix_of(lease->mask)),
                    address_of failed);

        return failed;
}

static COLD b32 net_apply_lease(b32 handle, p32 index, string_address name,
                           p8 address_to hardware,
                           const dhcp_lease address_to lease,
                           net_holding address_to held, bool announce)
{
        net_holding previous_value = {0};
        const net_holding address_to previous =
            held && held->index ? address_of previous_value : null;
        bool address_changed;
        bool route_changed;
        bool address_applied = false;
        p32 servers[DNS_SERVERS_MAX];
        positive named;
        bool route_applied = false;
        bool route_removed = false;
        string_address doing = null;
        bipolar status = 0;
        p8 written[32];

        if (previous)
                previous_value = *held;

        address_changed = !net_holds_address(previous, index, lease);
        route_changed = !net_holds_route(previous, index, lease);

        /* A watcher's address carries the lease's lifetimes, so the kernel
           drops it at expiry even with no watcher left, and a renewal of
           the same address puts the new lease's on it; a one-shot ip auto,
           which nothing renews, installs it as it always did. EEXIST from
           the exclusive create is the address already there: an operator's
           stays theirs, present and not owned, but one this client leased
           -- a watcher's before init restarted this one -- is taken back,
           so that a NAK or expiry removes it as it would have. A watcher's
           first lease also removes any other lease left on the link: the
           server that handed out a new address may hand the old one to
           somebody else. */
        if (address_changed || net_owns_address(previous))
        {
                p8 prefix = dhcp_prefix_of(lease->mask);
                p32 seconds = held ? lease->seconds : 0;
                netlink_lease_search found = {.index = index,
                                              .host = lease->address,
                                              .prefix = prefix};

                status = netlink_address_lease(
                    handle, index, lease->address, prefix, seconds,
                    !net_owns_address(previous));
                if (held && !previous &&
                    (status >= 0 || status == -EEXIST) &&
                    netlink_leases_on(handle, address_of found) >= 0)
                {
                        for (positive at = 0; at < found.others; at++)
                                (void)netlink_address_delete(
                                    handle, index, found.other_host[at],
                                    found.other_prefix[at]);
                        if (status == -EEXIST && found.leased)
                                status = netlink_address_lease(
                                    handle, index, lease->address, prefix,
                                    seconds, false);
                }
                address_applied = address_changed && status >= 0;
                if (status < 0 && status != -EEXIST)
                {
                        doing = (string_address) "addr add";
                        goto failed;
                }
        }

        if (route_changed && lease->router)
        {
                status = net_lease_route(handle, lease, index,
                                         !net_owns_route(previous));
                route_applied = status >= 0;
                if (status < 0 && status != -EEXIST)
                {
                        doing = (string_address) "route add";
                        goto failed;
                }
        }

        if (route_changed && net_owns_route(previous))
        {
                status = netlink_route_delete(handle, 0, 0,
                                              previous->lease.router,
                                              previous->index);
                if (!net_change_gone(status))
                {
                        doing = (string_address) "old route delete";
                        goto failed;
                }
                /* Removing our old route changes rollback work, but grants
                   no ownership of a new route whose create said EEXIST. */
                route_removed = true;
        }

        /* A prefix is part of an address object's identity.  Since
           address_changed compares index, host and prefix, every previous
           object in this branch must be removed, including an otherwise
           identical address whose mask changed. */
        if (address_changed && net_owns_address(previous))
        {
                status = netlink_address_delete(
                    handle, previous->index, previous->lease.address,
                    dhcp_prefix_of(previous->lease.mask));
                if (!net_change_gone(status))
                {
                        doing = (string_address) "old addr delete";
                        goto failed;
                }
        }

        /* The lease is valid and held whether or not the resolver file
           could be written: the resolver walks to DNS_FALLBACK when the
           file names nothing, and a renewal writes it again. Rolling a
           working address and route back over a file left the machine with
           no network at all. */
        named = net_resolver_choose(lease->nameserver, servers);
        net_dns_lease_note(lease->nameserver);
        status = net_write_resolv_servers((string_address) "/etc/resolv.conf",
                                          servers, named);
        if (status < 0)
                (void)net_refused((string_address) "write resolv.conf", status);

        if (announce)
        {
                string_format(net_out, "ip: %s/%p on %w\n", net_host_text(written, lease->address),
                              (positive)dhcp_prefix_of(lease->mask), writer_terminal_name, name);

                if (lease->router)
                        string_format(net_out, "ip: default via %s\n",
                                      net_host_text(written, lease->router));

                string_format(net_out, "ip: nameserver");
                for (positive at = 0; at < named; at++)
                        string_format(net_out, "%s %s", at ? "," : "",
                                      net_host_text(written, servers[at]));
                string_format(net_out, "\n");
        }

        if (held)
        {
                net_holding next = {
                    .index = index,
                    .lease = *lease,
                    .taken = net_seconds(),
                    .retry = lease->renewal,
                    .address_owned = net_ownership_next(
                        net_owns_address(previous), address_changed,
                        address_applied, lease->address != 0),
                    .route_owned = net_ownership_next(
                        net_owns_route(previous), route_changed,
                        route_applied, lease->router != 0),
                    .carrier_counted = previous && previous->carrier_counted,
                    .carrier_downs = previous ? previous->carrier_downs : 0,
                };
                string_copy_max_end(next.name, name, IFNAME_SIZE - 1);
                memory_copy(next.hardware, hardware, 6);
                *held = next;
                //      A lease that is new or moved is a way out that may
                //      have changed: discovery looks again, apart.
                if (address_changed || route_changed)
                        net_discovery_soon(false);
                /* Whether this network asks for a sign-in, at every lease
                   taken, moved or renewed (host/portal.c): a sign-in
                   that expired with the old lease is found again. */
                portal_watch_start(name, index, lease);
        }

        net_flush();
        return 0;

failed:
        {
                bipolar rollback = net_lease_rollback(
                    handle, previous, index, lease,
                    address_applied, route_applied, route_removed);

                if (rollback < 0)
                {
                        if (held)
                                held->lost = true;
                        net_refused((string_address) "lease rollback",
                                    rollback);
                }
        }

        return net_refused(doing, status);
}

/* Whether `moonwater wired off` was said: no wired link is then one a lease
   is asked on, and the walk goes to whatever else has carrier. */
static COLD bool net_wired_off(void)
{
        p8 text[8];

        return host_read_word(NET_WIRED_POWER, text, sizeof(text)) >= 0 &&
               string_equals(text, "off");
}

static COLD p8 net_internet_prefer(void)
{
        p8 text[16];

        if (host_read_word(NET_INTERNET_RUN, text, sizeof(text)) < 0 &&
            host_read_word(NET_INTERNET_ROOT, text, sizeof(text)) < 0)
                return NETLINK_PREFER_WIRED;
        return string_equals(text, "wifi") ? NETLINK_PREFER_WIFI
                                           : NETLINK_PREFER_WIRED;
}

/*
        A lease exchange, apart from the process that applies it.

        The child confines itself once its socket is open (dhcp_confine) and
        hands back one fixed-size answer. That answer is judged here the way
        a reply is: a usable lease with its timers in RFC 2131's order, and on
        renewal the address already held -- the child can say only what a
        server could have. A child that says nothing within the exchange's
        own schedule is killed rather than waited for. Before its answer an
        acquiring child also says when a REQUEST of its goes out and when
        that REQUEST's ACK window ends unanswered (dhcp_say), in the same
        shape.
*/
typedef dhcp_answer net_dhcp_answer;

/*
        The watcher's exchange is not allowed to be deaf.

        dhcp_ask is a twenty-attempt schedule, about seventy-six seconds when
        nobody answers, and the watcher sat in it: a boot whose first pass
        found a wired port with no cable, or a wifi station not yet joined,
        heard nothing of the join, the cable, or any moonwater command until
        the schedule ran out, so the internet came up at exactly seventy-six
        seconds whatever the machine had ready sooner. While the watcher runs,
        an acquisition therefore waits on the exchange, the wake pipe and the
        link news together, gives a link twelve seconds to answer, and is cut
        the moment either of the others has something to say; the loop reads
        that at once and asks again.
*/
static bipolar net_wake_watch = -1;
static bipolar net_events_watch = -1;
static bool net_exchange_cut;

#define NET_DHCP_WATCH_SECONDS 12
#define NET_DHCP_TIMED_OUT (-10)
#define NET_DHCP_INTERRUPTED (-11)

/*
        But not between a REQUEST and its ACK.

        Once the REQUEST is out a server holds the offered address for this
        client, and the ACK is a round trip away. A cut there threw the
        exchange away all the same, and the next pass began a new transaction
        whose DISCOVER the server had to answer again (measured in KVM with
        a server that acknowledges a second after the REQUEST and a carrier
        toggle on another NIC at 4.7 s: the exchange was killed, a second
        DISCOVER went out at 5.2 s and the lease came at 6.47 s). So news,
        the wake pipe, or the budget running out, while a REQUEST of the
        child's is in its ACK window, wait NET_DHCP_ACK_GRACE_SECONDS more for
        the child's answer, the news left unread to be acted on as soon as the
        exchange ends; a window that ends unanswered ends the wait. When the
        grace runs out the child is cut as before, and the address it asked
        for is given back with a DHCPRELEASE, which nothing here will use.
*/
#define NET_DHCP_ACK_GRACE_SECONDS 2

/*
        Link news may cut an exchange, but not again at once.

        Every carrier change on any link is news while no lease is held, so
        a second port whose cable flaps (or a radio whose association an
        attacker keeps dropping) cut each exchange as it started, and a
        server whose round trip was longer than the flap's period never got
        to finish one: the good link's lease waited for the flapping to
        stop. After a cut the link news is left unread for
        NET_NEWS_HOLDOFF_SECONDS, which is longer than any round trip worth
        waiting for, and read when it ends. The wake pipe is the operator's
        and always cuts.
*/
#define NET_NEWS_HOLDOFF_SECONDS 4
static positive net_news_holdoff_until;

static bool net_news_may_cut(positive now)
{
        return now >= net_news_holdoff_until;
}

//      An exchange the wake pipe or the link news cut: the loop asks again
//      at once, and the news is left unread for the hold-off.
static COLD bipolar net_exchange_was_cut(void)
{
        net_exchange_cut = true;
        net_news_holdoff_until = net_seconds() + NET_NEWS_HOLDOFF_SECONDS;
        return NET_DHCP_INTERRUPTED;
}

/* 1 when the exchange spoke, 0 when the budget ran out, -2 when the wake
   pipe or the link news did, negative for a broken descriptor. */
static COLD bipolar net_exchange_wait(bipolar answer,
                                      const network_deadline address_to deadline)
{
        for (;;)
        {
                positive seconds;
                positive nanoseconds;
                timespec limit;
                system_poll_descriptor waited[3];
                positive count = 1;
                positive now = net_seconds();
                bool news = net_events_watch >= 0 && net_news_may_cut(now);
                bipolar ready;

                if (!network_deadline_left(deadline, address_of seconds,
                                           address_of nanoseconds))
                        return 0;
                //      While the news is held off, wake up when it ends.
                if (net_events_watch >= 0 && !news &&
                    seconds >= net_news_holdoff_until - now)
                {
                        seconds = net_news_holdoff_until - now;
                        nanoseconds = 0;
                }
                limit.tv_sec = (b64)seconds;
                limit.tv_nsec = (b64)nanoseconds;
                waited[0].descriptor = (b32)answer;
                waited[0].events = SYSTEM_POLL_READ;
                waited[0].returned = 0;
                if (net_wake_watch >= 0)
                {
                        waited[count].descriptor = (b32)net_wake_watch;
                        waited[count].events = SYSTEM_POLL_READ;
                        waited[count++].returned = 0;
                }
                if (news)
                {
                        waited[count].descriptor = (b32)net_events_watch;
                        waited[count].events = SYSTEM_POLL_READ;
                        waited[count++].returned = 0;
                }
                ready = system_poll_wait(waited, count, address_of limit, null);
                if (ready == NETWORK_INTERRUPTED)
                        continue;
                if (ready == 0 && !news)
                        continue;
                if (ready <= 0)
                        return ready;
                if (waited[0].returned & SYSTEM_POLL_INVALID)
                        return -9;
                if (waited[0].returned)
                        return 1;
                return -2;
        }
}

/* What the child is asked to do: discover, renew with the server that gave
   the lease, rebind with any, or decline or release the lease it names.
   `wait` is a renewal's own wait, and for the watcher's discovery the
   seconds the link is given to answer (NET_DHCP_WATCH_SECONDS when zero). */
#define NET_DHCP_DISCOVER 0
#define NET_DHCP_RENEW 1
#define NET_DHCP_REBIND 2
#define NET_DHCP_DECLINE 3
#define NET_DHCP_RELEASE 4

static COLD bipolar net_dhcp_apart(string_address device, p8 address_to hardware,
                                   dhcp_lease address_to lease, p8 exchange,
                                   positive wait)
{
        b32 ends[2];
        net_dhcp_answer answer = {DHCP_NO_SOCKET, *lease};
        net_dhcp_answer requested = {DHCP_NO_SOCKET, {0}};
        network_deadline deadline;
        network_deadline grace;
        bool renew = exchange == NET_DHCP_RENEW || exchange == NET_DHCP_REBIND;
        bool giving = exchange == NET_DHCP_DECLINE || exchange == NET_DHCP_RELEASE;
        bool heard = false;
        bool pending = false;
        //      What ended the wait: 1 nothing yet, 0 the budget, -2 the
        //      wake pipe or link news.
        bipolar ended = 1;

        bipolar child = system_child_fork(ends, O_CLOEXEC);

        if (child < 0)
                return DHCP_NO_SOCKET;
        if (child == 0)
        {
                dhcp_apart = ends[1];
                answer.status =
                    renew ? dhcp_reacquire(device, hardware,
                                           address_of answer.lease,
                                           exchange == NET_DHCP_REBIND, wait)
                    : giving ? dhcp_give_back(device, hardware,
                                              address_of answer.lease,
                                              exchange == NET_DHCP_DECLINE
                                                  ? DHCP_DECLINE
                                                  : DHCP_RELEASE)
                             : dhcp_ask(device, hardware, address_of answer.lease);
                system_write_all((positive)dhcp_apart, address_of answer,
                                 sizeof answer);
                system_call_1(syscall(exit_group), 0);
        }

        //      dhcp_ask's twenty attempts can each wait out a DISCOVER
        //      and a REQUEST, 150 s in all, after a CSPRNG that may take
        //      a second; a renewal is its own wait, and a DECLINE or a
        //      RELEASE is one send after the same CSPRNG.
        bool watching = exchange == NET_DHCP_DISCOVER && net_wake_watch >= 0;

        if (network_deadline_begin(address_of deadline,
                                   renew ? wait + 5
                                   : giving ? 5
                                   : watching ? (wait ? wait
                                                      : NET_DHCP_WATCH_SECONDS)
                                              : 180, 0))
                for (;;)
                {
                        bipolar ready =
                            ended <= 0 ? network_wait_readable_until(
                                             ends[0], address_of grace)
                            : watching ? net_exchange_wait(ends[0],
                                                           address_of deadline)
                                       : network_wait_readable_until(
                                             ends[0], address_of deadline);

                        if (ended > 0 && (ready == 0 || ready == -2))
                        {
                                ended = ready;
                                if (pending &&
                                    network_deadline_begin(
                                        address_of grace,
                                        NET_DHCP_ACK_GRACE_SECONDS, 0))
                                        continue;
                                break;
                        }
                        if (ready <= 0 ||
                            system_read_retry((positive)ends[0], address_of answer,
                                              sizeof answer) !=
                                (bipolar)sizeof answer)
                                break;
                        //      Only an acquisition says how far it got.
                        if (exchange == NET_DHCP_DISCOVER &&
                            (answer.status == DHCP_REQUESTED ||
                             answer.status == DHCP_UNANSWERED))
                        {
                                pending = answer.status == DHCP_REQUESTED;
                                requested = answer;
                                if (!pending && ended <= 0)
                                        break;
                                continue;
                        }
                        heard = true;
                        break;
                }
        system_child_reap(child, ends[0], true);

        if (!heard && pending)
                (void)net_dhcp_apart(device, hardware,
                                     address_of requested.lease,
                                     NET_DHCP_RELEASE, 0);
        //      News that waited for the ACK waits for the conflict probe too
        //      (net_arp_conflict), or it would cut that at once and throw the
        //      lease away after all: the loop reads it as soon as the lease
        //      is in place. Whether this wait saw it or not -- a watcher slow
        //      to be scheduled finds the answer and the news ready together,
        //      and reads the answer first.
        if (heard && pending && answer.status == DHCP_OK && watching &&
            net_events_watch >= 0)
        {
                system_poll_descriptor news = {(b32)net_events_watch,
                                               SYSTEM_POLL_READ, 0};
                timespec now = {0, 0};

                if (ended == -2 ||
                    system_poll_wait(address_of news, 1, address_of now, null) > 0)
                        net_news_holdoff_until =
                            net_seconds() + NET_NEWS_HOLDOFF_SECONDS;
        }
        if (!heard)
        {
                if (watching && ended == -2)
                        return net_exchange_was_cut();
                return watching && ended == 0 ? NET_DHCP_TIMED_OUT
                                              : DHCP_NO_SOCKET;
        }
        if (giving)
                return answer.status == DHCP_OK ? DHCP_OK : DHCP_NO_SOCKET;
        if (answer.status != DHCP_OK)
                return answer.status == DHCP_NO_OFFER ||
                               answer.status == DHCP_REFUSED ||
                               answer.status == DHCP_NO_RANDOM
                           ? answer.status
                           : DHCP_NO_SOCKET;
        if (!dhcp_lease_usable(address_of answer.lease) ||
            !dhcp_lease_timers(address_of answer.lease) ||
            (renew && answer.lease.address != lease->address))
                return DHCP_NO_OFFER;
        *lease = answer.lease;
        return DHCP_OK;
}

static COLD fn radio_links_unleased(netlink_search address_to search);

/*
        A link that declined an address waits before it asks again.

        RFC 2131 4.4.1: after a DHCPDECLINE the client waits at least ten
        seconds before it starts over, so that a server with nothing else to
        offer, or a station that answers for every address, does not turn
        the link into a DISCOVER, REQUEST and probe as fast as the watcher
        can loop. The wait is the declined link's: the watcher still asks on
        any other link, and link news and the wake pipe do not end it. A
        handful of links is kept; one more takes the slot whose wait is
        nearest its end.
*/
#define NET_DECLINE_HOLDOFF_SECONDS 10
#define NET_DECLINE_LINKS 4

static struct
{
        p32 index;
        network_deadline until;
} net_declined[NET_DECLINE_LINKS];

/* The milliseconds left of a link's wait (of the wait nearest its end when
   index is zero), and 0 when there is none. */
static COLD positive net_decline_left(p32 index)
{
        positive least = 0;

        for (positive at = 0; at < NET_DECLINE_LINKS; at++)
        {
                positive seconds;
                positive nanoseconds;
                positive left;

                if (!net_declined[at].index ||
                    (index && net_declined[at].index != index))
                        continue;
                if (!network_deadline_left(address_of net_declined[at].until,
                                           address_of seconds,
                                           address_of nanoseconds))
                {
                        net_declined[at].index = 0;
                        continue;
                }
                left = seconds * 1000 + nanoseconds / 1000000 + 1;
                if (!least || left < least)
                        least = left;
        }
        return least;
}

static COLD bool net_decline_waiting(p32 index)
{
        return index && net_decline_left(index) != 0;
}

static COLD fn net_decline_hold(p32 index)
{
        positive slot = NET_DECLINE_LINKS;

        for (positive at = 0; at < NET_DECLINE_LINKS; at++)
                if (net_declined[at].index == index)
                        slot = at;
        for (positive at = 0; slot == NET_DECLINE_LINKS && at < NET_DECLINE_LINKS;
             at++)
                if (!net_declined[at].index)
                        slot = at;
        //      Every slot taken: the wait that began first ends first.
        if (slot == NET_DECLINE_LINKS)
        {
                slot = 0;
                for (positive at = 1; at < NET_DECLINE_LINKS; at++)
                        if (net_declined[at].until.began <
                            net_declined[slot].until.began)
                                slot = at;
        }
        net_declined[slot].index =
            network_deadline_begin(address_of net_declined[slot].until,
                                   NET_DECLINE_HOLDOFF_SECONDS, 0)
                ? index
                : 0;
}

/*
        What the watcher remembers of a link that said nothing.

        A link is given NET_DHCP_WATCH_SECONDS to answer, and the seconds
        count whether or not they came in one piece: an exchange the link
        news or the wake pipe cut adds what it waited to `waited`, and the
        next exchange on that link is given only the rest. They were thrown
        away, each cut began the twelve again and a cut may come every
        NET_NEWS_HOLDOFF_SECONDS, so while news kept coming a wired port
        with carrier and no server was asked for good and the wifi behind
        it never (measured in a network namespace: news every eight
        seconds, 37 exchanges on the port 4.01 s apart in 145 s, none on
        the link whose server was answering).

        A link that has been given its twelve seconds is silent until
        `until`: the walk asks the others first, and while another link
        holds a lease it is not asked at all before then. It was asked once
        and never again, so a cable into a port that forwards after thirty
        seconds of spanning tree, or whose server came up a minute late,
        stayed unused for as long as the wifi kept its lease. It is asked
        again NET_QUIET_FIRST_SECONDS after it fell silent and then at
        twice the gap each time, NET_QUIET_MOST_SECONDS at most. A carrier
        change on the link ends the schedule (the link is asked at once, as
        news), but not the seconds already waited, or a port whose carrier
        flaps would keep its place ahead of every other link; an answer
        ends both.
*/
#define NET_QUIET_LINKS 8
#define NET_QUIET_FIRST_SECONDS 30
#define NET_QUIET_MOST_SECONDS 600

typedef struct
{
        p32 index;
        //      Seconds of the twelve already waited, in exchanges that
        //      were cut.
        positive waited;
        //      The gap before it is asked again, 0 when it is not silent.
        positive step;
        positive until;
} net_quiet_link;

static net_quiet_link net_quiet[NET_QUIET_LINKS];

static COLD net_quiet_link address_to net_quiet_of(p32 index, bool make)
{
        net_quiet_link address_to spare = null;

        for (positive at = 0; at < NET_QUIET_LINKS; at++)
        {
                if (index && net_quiet[at].index == index)
                        return net_quiet + at;
                //      A free slot, or else the one asked again soonest.
                if (!spare || (spare->index && (!net_quiet[at].index ||
                                                net_quiet[at].until < spare->until)))
                        spare = net_quiet + at;
        }
        if (!make || !index)
                return null;
        memory_fill(spare, 0, sizeof address_to spare);
        spare->index = index;
        return spare;
}

//      The seconds a link is given to answer now.
static COLD positive net_quiet_budget(p32 index)
{
        net_quiet_link address_to link = net_quiet_of(index, false);

        return link && link->waited < NET_DHCP_WATCH_SECONDS
                   ? NET_DHCP_WATCH_SECONDS - link->waited
                   : NET_DHCP_WATCH_SECONDS;
}

//      Whether the link is passed over at `now`.
static COLD bool net_quiet_waiting(p32 index, positive now)
{
        net_quiet_link address_to link = net_quiet_of(index, false);

        return link && link->step && now < link->until;
}

//      The link was given its seconds and said nothing. The gap doubles
//      only when the ask was the schedule's own: a pass with no lease
//      anywhere asks every link, due or not.
static COLD fn net_quiet_silent(p32 index, positive now)
{
        net_quiet_link address_to link = net_quiet_of(index, true);

        if (!link)
                return;
        link->waited = 0;
        if (link->step && now < link->until)
                return;
        link->step = !link->step ? NET_QUIET_FIRST_SECONDS
                     : link->step > NET_QUIET_MOST_SECONDS / 2
                         ? NET_QUIET_MOST_SECONDS
                         : link->step * 2;
        link->until = now + link->step;
}

//      An exchange on the link was cut after `seconds` of nothing.
static COLD fn net_quiet_cut(p32 index, positive seconds, positive now)
{
        net_quiet_link address_to link = net_quiet_of(index, true);

        if (!link)
                return;
        link->waited += seconds ? seconds : 1;
        if (link->waited >= NET_DHCP_WATCH_SECONDS)
                net_quiet_silent(index, now);
}

static COLD fn net_quiet_answered(p32 index)
{
        net_quiet_link address_to link = net_quiet_of(index, false);

        if (link)
                link->index = 0;
}

static COLD fn net_quiet_carrier(p32 index)
{
        net_quiet_link address_to link = net_quiet_of(index, false);

        if (link)
                link->step = link->until = 0;
}

//      The seconds until a silent link is asked again, at least one, and
//      0 when no link is silent.
static COLD positive net_quiet_due_in(positive now)
{
        positive least = 0;

        for (positive at = 0; at < NET_QUIET_LINKS; at++)
        {
                positive left;

                if (!net_quiet[at].index || !net_quiet[at].step)
                        continue;
                left = now < net_quiet[at].until ? net_quiet[at].until - now : 1;
                if (!least || left < least)
                        least = left;
        }
        return least;
}

//      After a pass: a link still due was not one the walk reached (the
//      lease is on a better link, or the link has no carrier), and is due
//      again a gap later, or the watcher's wait would end at once for good.
static COLD fn net_quiet_passed(positive now)
{
        for (positive at = 0; at < NET_QUIET_LINKS; at++)
                if (net_quiet[at].index && net_quiet[at].step &&
                    now >= net_quiet[at].until)
                        net_quiet[at].until = now + net_quiet[at].step;
}

//      The silent links not yet due, added to a walk's skip list: how many.
static COLD positive net_quiet_skip(netlink_search address_to search, positive now)
{
        positive added = 0;

        for (positive at = 0; at < NET_QUIET_LINKS && search->skip_count < 8; at++)
                if (net_quiet[at].index &&
                    net_quiet_waiting(net_quiet[at].index, now))
                {
                        search->skip[search->skip_count++] = net_quiet[at].index;
                        added++;
                }
        return added;
}

/* RFC 5227-style probes before installing a newly leased address.  DHCP is
   not proof that the address is unused: a stale lease, a broken server, or a
   hostile responder can hand out an address already active on the link. */
#define NET_ARP_PACKET 28
#define NET_ARP_PROBES 3

/* An ARP packet (cooked: the link header is the kernel's) that says another
   station holds the address: it sends from it, or probes for it as this one
   does (RFC 5227 2.1.1). Ethernet's frame minimum pads the 28 bytes, so a
   longer packet is the same packet. */
static bool net_arp_claims(const p8 address_to packet, positive size,
                           const p8 address_to hardware, p32 address)
{
        byte_reader reader = byte_reader_open(packet, size);
        p16 medium = (p16)byte_reader_uint(address_of reader, 2, true);
        p16 protocol = (p16)byte_reader_uint(address_of reader, 2, true);
        p8 hardware_length = byte_reader_u8(address_of reader);
        p8 protocol_length = byte_reader_u8(address_of reader);
        p16 operation = (p16)byte_reader_uint(address_of reader, 2, true);
        const p8 address_to sender = byte_reader_take(address_of reader, 6);
        p32 sender_address = (p32)byte_reader_uint(address_of reader, 4, true);
        p32 target_address = byte_reader_skip(address_of reader, 6)
                                 ? (p32)byte_reader_uint(address_of reader, 4, true)
                                 : 0;

        return byte_reader_ok(address_of reader) && medium == 1 &&
               protocol == ETH_P_IP && hardware_length == 6 &&
               protocol_length == 4 && (operation == 1 || operation == 2) &&
               (sender_address == address ||
                (!sender_address && target_address == address)) &&
               memory_compare(sender, hardware, 6);
}

/* An ARP request for target from sender (cooked, 28 bytes): a probe asks
   from 0.0.0.0, an announcement from the address itself (RFC 5227 2.1.1,
   2.3). */
static COLD fn net_arp_request(p8 address_to into, const p8 address_to hardware,
                               p32 sender, p32 target)
{
        memory_zero(into, NET_ARP_PACKET);
        network_store_16(into, 1);
        network_store_16(into + 2, ETH_P_IP);
        into[4] = 6;
        into[5] = 4;
        network_store_16(into + 6, 1);
        memory_copy(into + 8, hardware, 6);
        network_store_32(into + 14, sender);
        network_store_32(into + 24, target);
}

/* A packet socket of one ethertype on one interface: the cooked link header
   is the kernel's, the payload is ours. */
static COLD bipolar net_packet_open(p32 index, p16 protocol)
{
        socket_address_packet self = {
            .family = AF_PACKET,
            .protocol = network_order_16(protocol),
            .index = index};
        //      Made with no protocol, so it hears nothing until the bind
        //      names the protocol and the interface together: made with the
        //      protocol, it queued that protocol's frames from every
        //      interface until it was bound, and an ARP from another link
        //      for the offered address read as a conflict on this one.
        bipolar handle = socket_new(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, 0);

        if (handle >= 0 &&
            socket_bind((b32)handle, address_of self, sizeof self) < 0)
        {
                socket_close((b32)handle);
                return -1;
        }
        return handle;
}

/* 0 means quiet, 1 means another station claims the address, -1 means the
   probe could not be performed, and -2 that the wake pipe or the link news
   cut it, as they cut an exchange (net_exchange_wait): a cable pulled during
   the probe is not a quiet link.  Failure is not permission to configure an
   address whose ownership was never checked. */
static COLD bipolar net_arp_conflict(p32 index, p8 address_to hardware,
                                     p32 address)
{
        p8 probe[NET_ARP_PACKET] = {0};
        p8 reply[64];
        socket_address_packet all = {
            .family = AF_PACKET,
            .protocol = network_order_16(ETH_P_ARP),
            .index = index,
            .halen = 6};
        bipolar handle = net_packet_open(index, ETH_P_ARP);

        if (handle < 0)
                return -1;
        memory_fill(all.addr, 0xff, 6);
        net_arp_request(probe, hardware, 0, address);

        for (positive attempt = 0; attempt < NET_ARP_PROBES; attempt++)
        {
                network_deadline deadline;

                if (socket_send((b32)handle, probe, sizeof probe, 0,
                                address_of all, sizeof all) != sizeof probe ||
                    !network_deadline_begin(address_of deadline, 0, 200000000))
                        goto failed;
                for (;;)
                {
                        bipolar ready = net_exchange_wait(
                            handle, address_of deadline);
                        bipolar got;

                        if (ready == -2)
                        {
                                socket_close((b32)handle);
                                return -2;
                        }
                        if (ready < 0)
                                goto failed;
                        if (!ready)
                                break;
                        //      Readiness is a hint: the frame can be gone by
                        //      the time it is read, and a blocking receive
                        //      would then sleep past the probe's deadline.
                        got = socket_receive((b32)handle, reply, sizeof reply,
                                             MSG_DONTWAIT, 0, 0);
                        if (got == NETWORK_INTERRUPTED || got == NETWORK_TRY_AGAIN)
                                continue;
                        if (got < 0)
                                goto failed;
                        if (net_arp_claims(reply, (positive)got, hardware,
                                           address))
                        {
                                socket_close((b32)handle);
                                return 1;
                        }
                }
        }
        socket_close((b32)handle);
        return 0;

failed:
        socket_close((b32)handle);
        return -1;
}

/*
        Telling the neighbours (RFC 5227 2.3).

        Once a new address is in place, two ARP announcements -- a request
        for it, from it -- refresh every cache on the link that still maps it
        to a station that held it before. The kernel's own (arp_notify) go
        out when a link comes up or changes its hardware address, not when an
        address is added. RFC 5227 spaces the two by two seconds, which the
        watcher does not wait: the second follows a tenth of a second after
        the first. A link that takes neither loses nothing it had.
*/
static COLD fn net_arp_announce(p32 index, const p8 address_to hardware,
                                p32 address)
{
        p8 announcement[NET_ARP_PACKET];
        socket_address_packet all = {
            .family = AF_PACKET,
            .protocol = network_order_16(ETH_P_ARP),
            .index = index,
            .halen = 6};
        timespec apart = {0, 100000000};
        bipolar handle = net_packet_open(index, ETH_P_ARP);

        if (handle < 0)
                return;
        memory_fill(all.addr, 0xff, 6);
        net_arp_request(announcement, hardware, address, address);
        for (positive at = 0; at < 2; at++)
        {
                if (at)
                        system_call_2(syscall(nanosleep), (positive)address_of apart,
                                      0);
                (void)socket_send((b32)handle, announcement, sizeof announcement,
                                  0, address_of all, sizeof all);
        }
        socket_close((b32)handle);
}

//      "directory/name/leaf" into `to`, an empty part left out, or the empty
//      path when it would not fit: the open of that path then fails, and
//      nothing is read or written.
static COLD fn net_kernel_path(p8 address_to to, positive size,
                               string_address directory, string_address name,
                               string_address leaf)
{
        string_address parts[3] = {directory, name, leaf};
        positive at = 0;

        for (positive part = 0; part < 3; part++)
        {
                positive length = string_length(parts[part]);

                if (!parts[part][0])
                        continue;
                if (at + length + 2 > size)
                {
                        to[0] = 0;
                        return;
                }
                if (at)
                        to[at++] = '/';
                memory_copy(to + at, parts[part], length);
                at += length;
        }
        to[at] = 0;
}

/*
        A USB cable to another Moonwater machine, and the addresses its two
        ends take with no server and no step of anybody's.

        One end is the gadget: a phone (or any machine with a USB device
        controller) whose network function is ncm.usb0 of NET_GADGET, which
        system.c's lifeline makes, an interface of its own (usb0). The other
        is the computer it is plugged into, which sees a USB device that is
        that gadget -- vendor 1d6b, product 0104, maker Moonwater -- and whose
        kernel gives it an interface too (cdc_ncm). Nothing raised that one
        or addressed it, and nothing served a lease on the cable, so the
        gadget asked for one and nobody answered.

        Both ends know one hardware address, the computer's end's: the gadget
        makes it (host_addr) and hands it to the computer in its descriptors,
        and the computer's interface takes it. The pair of addresses is picked
        from it: a /30 in 169.254/16, the link-local range (RFC 3927), out of
        its first and last /24; the gadget is the first host of it and the
        computer the second. Neither end asks the other or waits for it, the
        gadget is always the address below the computer's, and two gadgets on
        one computer are two /30s, two routes that do not overlap. The address
        is added exclusively: one already there is left as it is, and the
        line saying what the cable is comes when the address is new.

        The gadget still asks for a lease on its end, so a computer that
        shares its connection (serves DHCP on the cable, as a Mac's or
        Windows' internet sharing does) gives it one, router and all, and it
        reaches out through that computer. A Moonwater computer serves none
        and forwards nothing, so the gadget reaches the computer and nothing
        past it, and the computer never asks the gadget for a lease
        (net_auto): the gadget serves none, and the cable is no way to the
        internet. The link-local range is not routed past a link, so neither
        address is seen beyond the cable. At the tight tier a cable gets no
        address of its own, as it gets no shell (system.c's lifeline): a
        charger is a computer too.
*/
#define NET_CABLE_NONE 0
#define NET_CABLE_GADGET 1
#define NET_CABLE_COMPUTER 2
#define NET_CABLE_PREFIX 30

//      A word of a kernel file, directory/name/leaf: false when it is not
//      there or says nothing.
static COLD bool net_cable_read(string_address directory, string_address name,
                                string_address leaf, p8 address_to into,
                                positive room)
{
        p8 path[160];

        net_kernel_path(path, sizeof path, directory, name, leaf);
        return host_read_kernel((string_address)path, into, room) > 0;
}

//      "xx:xx:xx:xx:xx:xx", as the kernel writes a hardware address, as its
//      six bytes.
static COLD bool net_cable_hardware(string_address text, p8 address_to into)
{
        for (positive at = 0; at < 6; at++)
        {
                positive high = digit_known((p8)text[at * 3], 16);
                positive low;

                if (high >= 16)
                        return false;
                low = digit_known((p8)text[at * 3 + 1], 16);
                if (low >= 16 || text[at * 3 + 2] != (at == 5 ? end : ':'))
                        return false;
                into[at] = (p8)(high << 4 | low);
        }
        return true;
}

//      Which end of a Moonwater cable the link is, if it is one, and the
//      computer's end's hardware address, which the pair is picked from.
static COLD p8 net_cable_end(string_address name, p8 address_to hardware)
{
        p8 text[64];

        if (net_cable_read(NET_GADGET_NETWORK, "ifname", "", text, sizeof text) &&
            string_equals((string_address)text, name))
                return net_cable_read(NET_GADGET_NETWORK, "host_addr", "", text,
                                      sizeof text) &&
                               net_cable_hardware((string_address)text, hardware)
                           ? NET_CABLE_GADGET
                           : NET_CABLE_NONE;
        if (!net_cable_read("/sys/class/net", name, "device/../idVendor", text,
                            sizeof text) ||
            !string_equals((string_address)text, NET_GADGET_VENDOR) ||
            !net_cable_read("/sys/class/net", name, "device/../idProduct", text,
                            sizeof text) ||
            !string_equals((string_address)text, NET_GADGET_PRODUCT) ||
            !net_cable_read("/sys/class/net", name, "device/../manufacturer",
                            text, sizeof text) ||
            !string_equals((string_address)text, NET_GADGET_MAKER) ||
            !net_cable_read("/sys/class/net", name, "address", text, sizeof text))
                return NET_CABLE_NONE;
        return net_cable_hardware((string_address)text, hardware)
                   ? NET_CABLE_COMPUTER
                   : NET_CABLE_NONE;
}

#if MOONWATER_STRICT_NET < STRICT_TIGHT
//      The /30 a cable's hardware address picks: 169.254.1.0 to
//      169.254.254.252, the four addresses of one of them.
static COLD p32 net_cable_pair(const p8 address_to hardware)
{
        p32 mixed = 2166136261u;

        for (positive at = 0; at < 6; at++)
                mixed = (mixed ^ hardware[at]) * 16777619u;
        mixed %= 254u * 64u;
        return 0xa9fe0000u | (mixed / 64u + 1u) << 8 | (mixed % 64u) << 2;
}

//      A link raised and given its end's address, when it is a Moonwater
//      cable; anything else is left as it is.
static COLD fn net_cable_take(b32 handle, p32 index, p32 flags,
                              string_address name)
{
        p8 hardware[6];
        p8 kind = net_cable_end(name, hardware);
        p8 here[16];
        p8 there[16];
        p32 pair;
        bipolar status;

        if (kind == NET_CABLE_NONE)
                return;
        if (!(flags & IFF_UP))
        {
                status = netlink_link_up(handle, index);
                if (status < 0)
                {
                        (void)net_refused((string_address) "cable link up", status);
                        return;
                }
        }
        pair = net_cable_pair(hardware);
        status = netlink_address_lease(handle, index, pair + kind,
                                       NET_CABLE_PREFIX, 0, true);
        if (status == -EEXIST)
                return;
        if (status < 0)
        {
                (void)net_refused((string_address) "cable address", status);
                return;
        }
        string_format(net_out, "ip: %w is a cable to %s: %s here, %s there\n",
                      writer_terminal_quoted_name, name,
                      kind == NET_CABLE_GADGET ? "a computer" : "a Moonwater device",
                      net_host_text(here, pair + kind),
                      net_host_text(there, pair + (NET_CABLE_GADGET +
                                                   NET_CABLE_COMPUTER - kind)));
        net_flush();
}

//      Every wired link that is a Moonwater cable, raised and addressed.
static COLD fn net_cables(b32 handle)
{
        netlink_wired wired = {0};

        if (netlink_wired_list(handle, address_of wired) >= 0)
                for (positive at = 0; at < wired.count; at++)
                        net_cable_take(handle, wired.link[at].index,
                                       wired.link[at].flags,
                                       (string_address)wired.link[at].name);
        netlink_wired_forget(address_of wired);
}
#endif

static COLD b32 net_auto(b32 handle, net_holding address_to held)
{
        netlink_search search;
        dhcp_lease lease = {0};
        bipolar status;
        positive tried;
        //      The skips that are not this pass's own, the links this pass
        //      asked, and how many silent links it is passing over.
        positive fixed;
        p32 asked[8];
        positive asked_count = 0;
        positive passed_over = 0;

        memory_fill(address_of search, 0, sizeof search);
        search.skip_loopback = true;
        search.prefer = net_internet_prefer();
        search.skip_wired = net_wired_off();
        search.shunned = NET_BLUETOOTH_SHARE_BRIDGE;
        radio_links_unleased(address_of search);
        fixed = search.skip_count;
        if (held)
                passed_over = net_quiet_skip(address_of search, net_seconds());

        /*
                The best link first, and when it stays silent the next one.

                A wired port with no cable, or one whose switch never answers,
                is the best link by preference and a dead end: without this
                the wifi that had joined was never asked while the port kept
                its place. Only the watcher does it (held is its state); `ip
                auto` asks the one link, as it always has. Each failed link is
                added to the skip list for the rest of this pass. The next
                pass starts with the links that are not known to be silent
                (net_quiet), and comes to the silent ones only when no link
                holds a lease and the others have been asked.
        */
        for (tried = 0;; tried++)
        {
                if (netlink_link_find(handle, address_of search) < 0)
                {
                        if (passed_over && !(held->index && !held->lost))
                        {
                                passed_over = 0;
                                search.skip_count = (p8)fixed;
                                for (positive at = 0; at < asked_count &&
                                                      search.skip_count < 8; at++)
                                        search.skip[search.skip_count++] = asked[at];
                                tried--;
                                continue;
                        }
                        return tried ? 1 : net_ip_refused("no interface to configure");
                }

                if (held && held->index == search.index && !held->lost)
                        return 0;

                if (held && net_decline_waiting(search.index))
                {
                        if (search.skip_count >= 8)
                                return 1;
                        search.skip[search.skip_count++] = search.index;
                        continue;
                }

                //      The computer's end of a Moonwater cable is no way
                //      out: the device at the other end serves no lease.
                {
                        p8 cable[6];

                        if (net_cable_end((string_address)search.name, cable) ==
                            NET_CABLE_COMPUTER)
                        {
                                if (search.skip_count >= 8)
                                        return tried ? 1 : net_ip_refused("no interface to configure");
                                search.skip[search.skip_count++] = search.index;
                                tried--;
                                continue;
                        }
                }

                if (!search.has_hardware)
                {
                        string_format(net_out, "ip: %w has no hardware address\n",
                                      writer_terminal_quoted_name, search.name);
                        net_flush();
                        return 1;
                }

                string_format(net_out, "ip: using %w\n", writer_terminal_quoted_name,
                              search.name);

                if (!(search.flags & IFF_UP))
                {
                        status = netlink_link_up(handle, search.index);

                        return_if(status < 0, net_refused((string_address) "link up", status));
                }

                string_format(net_out, "ip: asking for a lease\n");
                net_flush();

                {
                        positive began = net_seconds();

                        status = net_dhcp_apart(search.name, search.hardware,
                                                address_of lease, NET_DHCP_DISCOVER,
                                                held ? net_quiet_budget(search.index)
                                                     : 0);
                        if (held && status == NET_DHCP_INTERRUPTED)
                                net_quiet_cut(search.index, net_seconds() - began,
                                              net_seconds());
                        else if (held && status == NET_DHCP_TIMED_OUT)
                                net_quiet_silent(search.index, net_seconds());
                        else if (held && (status == DHCP_OK || status == DHCP_REFUSED))
                                net_quiet_answered(search.index);
                }

                if (status == NET_DHCP_INTERRUPTED)
                        return 1;
                if (status == NET_DHCP_TIMED_OUT && held && tried < 3 &&
                    search.skip_count < 8)
                {
                        string_format(net_out, "ip: nobody answered on %w\n",
                                      writer_terminal_quoted_name, search.name);
                        net_flush();
                        search.skip[search.skip_count++] = search.index;
                        if (asked_count < 8)
                                asked[asked_count++] = search.index;
                        continue;
                }
                if (status == NET_DHCP_TIMED_OUT)
                        status = DHCP_NO_OFFER;
                break;
        }

        if (status != DHCP_OK)
                return net_ip_refused(
                    status == DHCP_REFUSED ? "the server refused the request"
                    : status == DHCP_NO_OFFER ? "nobody offered a lease"
                    : status == DHCP_NO_RANDOM ? "kernel randomness is unavailable"
                                               : "could not ask for a lease");

        status = net_arp_conflict(search.index, search.hardware, lease.address);
        if (status == -2)
        {
                (void)net_exchange_was_cut();
                return 1;
        }
        if (status > 0)
        {
                bipolar declined = net_dhcp_apart(search.name, search.hardware,
                                                  address_of lease,
                                                  NET_DHCP_DECLINE, 0);

                if (held)
                        net_decline_hold(search.index);
                return net_ip_refused(declined == DHCP_OK
                                          ? "the offered address is already in use; declined"
                                          : "the offered address is already in use");
        }
        if (status)
                return net_ip_refused("could not check the offered address");

        if (net_apply_lease(handle, search.index, search.name,
                            search.hardware, address_of lease, held, true))
                return 1;
        net_arp_announce(search.index, search.hardware, lease.address);
        /* Counted once the lease is taken, not before the exchange:
           bringing a link up can itself cost a carrier loss -- a PHY that
           starts by dropping the carrier it was registered with -- which
           is no reason to doubt a lease taken after it. */
        if (held)
        {
                netlink_search now = {.wanted = (string_address)search.name};

                if (netlink_link_find(handle, address_of now) >= 0 &&
                    now.index == search.index)
                {
                        held->carrier_counted = now.carrier_counted;
                        held->carrier_downs = now.carrier_downs;
                }
        }
        return 0;
}

//      Whatever cut the last exchange has its pass in this one: a cut that
//      an acted piece of news answered was still owed one, and a second pass
//      ran straight after the first.
static COLD b32 net_reconfigure(b32 handle, net_holding address_to held)
{
        net_exchange_cut = false;
        if (held && held->lost)
        {
                bipolar status = net_holding_release(handle, held);

                return_if(status < 0, net_refused((string_address) "lease release", status));
        }
#if MOONWATER_STRICT_NET < STRICT_TIGHT
        net_cables(handle);
#endif

        return net_auto(handle, held);
}


/*
        ip watch -- configure now, and again whenever the wires change.

        The kernel will tell you when a link gains or loses carrier if you ask
        it to: a netlink socket bound to the RTNLGRP_LINK multicast group
        receives an RTM_NEWLINK every time an interface changes state. A
        machine that boots with a cable in is configured before the first
        event, and a cable that moves is followed without anybody typing.

        What counts as "something" is deliberately narrow. An RTM_NEWLINK
        arrives for changes nobody cares about here, so only a change in
        IFF_RUNNING on a link that is not loopback causes anything: that is
        the kernel saying a cable was plugged in or pulled out. Everything
        else is read and dropped.

        On such a change the whole of ip auto runs again, which re-picks the
        best link rather than assuming the one that changed is the one to use.
        Pull the cable, the wired link loses carrier, the walk picks whatever
        else has it. Plug a cable in while wifi is up, and prefer (wired by
        default, or wifi if `moonwater priority internet wifi` said so) is
        what breaks the tie. A second live link is therefore worth a look,
        not ignored because a lease is already held.

        Preference can change without a carrier event, so the watcher also
        reads /run/moonwater/net.wake. moonwater writes a byte there after
        it changes the radio or the preference file. If the fifo is missing
        at start, the watcher opens it again on the next idle pass.

        With no lease, idle is a few seconds and grows to ten, so a DHCP
        server that comes back, or a wireless interface that appears after
        firmware, is configured without waiting for a cable event.

        Re-running is safe to do at any time. Adding an address uses REPLACE
        and adding a route is idempotent, so a spurious run costs a DHCP
        exchange and changes nothing else. If the preferred link is already
        the one with the lease, auto does not ask again.
*/
typedef struct
{
        p32 index;
        p32 flags;
} net_state;

static netlink_buffer net_states;

static COLD net_state address_to net_state_of(p32 index)
{
        net_state address_to states = (net_state address_to)net_states.bytes;

        for (positive at = 0; at < net_states.used / sizeof(net_state); at++)
                if (states[at].index == index)
                        return states + at;
        return null;
}

/* Whether the held link lost its carrier since the lease was asked for, by
   the kernel's count: a cable pulled and put back while the watcher was
   busy -- into another network, perhaps -- leaves the link looking as it
   did, and only the count says otherwise. Only a count that went up does;
   news queued from before the lease carries an older one. */
static COLD bool net_link_bounced(const net_holding address_to held,
                                  bool counted, p32 downs)
{
        return held->carrier_counted && counted &&
               (b32)(downs - held->carrier_downs) > 0;
}

/* News without IFF_RUNNING is also what the kernel sends the moment a link
   is brought up; linkwatch says RUNNING up to a second later, and the lease
   is taken between the two, so every boot released a lease a millisecond
   old and asked again. The held link is asked as it is now: carrier
   (IFF_LOWER_UP) counts, and so does a carrier lost and found since. */
static COLD bool net_link_carrier_kept(const net_holding address_to held)
{
        netlink_search now = {.wanted = (string_address)held->name};
        bipolar handle = netlink_open_groups(0);
        bool carrier = handle >= 0 &&
                       netlink_link_find((b32)handle, address_of now) >= 0 &&
                       now.index == held->index &&
                       (now.flags & (IFF_RUNNING | IFF_LOWER_UP)) &&
                       !net_link_bounced(held, now.carrier_counted,
                                         now.carrier_downs);

        if (handle >= 0)
                socket_close((b32)handle);
        return carrier;
}

/* Remember every carrier transition, and reconfigure when no lease is
   active, when its interface loses carrier, or when another link gains it:
   the preference may favour that one, and auto keeps the lease when the
   preferred link is the one holding it. A newly probed down link is
   actionable while unconfigured. */
static COLD bool net_link_news(p32 index, p32 flags, net_holding address_to held)
{
        net_state address_to entry = net_state_of(index);

        if (entry && ((entry->flags ^ flags) & IFF_RUNNING) == 0)
                return false;

        if (!entry)
        {
                if (net_states.used > positive_max - sizeof(net_state) ||
                    !net_room(address_of net_states,
                              net_states.used + sizeof(net_state)))
                        return false;
                entry = (net_state address_to)(net_states.bytes +
                                               net_states.used);
                entry->index = index;
                net_states.used += sizeof(net_state);
        }
        entry->flags = flags;
        net_quiet_carrier(index);

        if (held && held->index == index && !(flags & IFF_RUNNING) &&
            !net_link_carrier_kept(held))
                held->lost = true;
        if (!held || held->index == 0 || held->lost)
                return true;
        return (flags & IFF_RUNNING) != 0 && index != held->index;
}

static COLD bool net_link_removed(p32 index, net_holding address_to held)
{
        net_state address_to state = net_state_of(index);

        /* Forget the carrier snapshot as well as the lease.  Interface
           indexes may be reused, and retaining the deleted device's flags
           could suppress the replacement device's first event. */
        net_quiet_answered(index);
        if (state)
        {
                net_states.used -= sizeof(net_state);
                *state = *(net_state address_to)(net_states.bytes +
                                                 net_states.used);
        }

        if (!held || held->index != index)
                return false;
        held->lost = true;
        return true;
}

/* Link multicast records are untrusted variable-length netlink messages.
   DELLINK needs only the fixed interface index; it must not consult flags or
   optional attributes from a device which no longer exists. */
static COLD bool net_link_event(netlink_header address_to header,
                           net_holding address_to held)
{
        netlink_link address_to link =
            header ? netlink_message_body(header, sizeof(netlink_link)) : null;

        if (!link || header->port)
                return false;
        if (header->type == RTM_DELLINK)
                return net_link_removed(link->index, held);
        if (header->type != RTM_NEWLINK || (link->flags & IFF_LOOPBACK))
                return false;
#if MOONWATER_STRICT_NET < STRICT_TIGHT
        //      A cable that appears while a lease is held is no news to the
        //      lease, and is taken here: its link is raised and addressed.
        {
                netlink_link address_to named;
                string_address name = netlink_link_name(header, address_of named);
                bipolar route = name ? netlink_open_groups(0) : -1;

                if (route >= 0)
                {
                        net_cable_take((b32)route, link->index, link->flags, name);
                        socket_close((b32)route);
                }
        }
#endif
        {
                p32 downs = 0;
                bool counted = netlink_link_carrier_downs(header,
                                                          address_of downs);

                if (held && held->index == link->index && !held->lost &&
                    net_link_bounced(held, counted, downs))
                {
                        (void)net_link_news(link->index, link->flags, held);
                        held->lost = true;
                        return true;
                }
        }
        return net_link_news(link->index, link->flags, held);
}

//      Discovery again, on a routing socket of its own, if one will open.
static COLD fn net_reconfigure_fresh(net_holding address_to held)
{
        bipolar handle = netlink_open_groups(0);

        if (handle >= 0)
        {
                net_reconfigure((b32)handle, held);
                socket_close((b32)handle);
        }
}

static COLD bipolar net_wake_listen(void)
{
        system_make_directory_at(AT_FDCWD, "/run", 0755);
        system_make_directory_at(AT_FDCWD, NET_STATE_DIR, 0755);
        system_call_4(syscall(mknodat), AT_FDCWD,
                      (positive)(string_address)NET_WAKE_PATH,
                      S_IFIFO | 0600, 0);
        // The FIFO itself, never what a link standing there names.
        bipolar handle = system_open_at(AT_FDCWD, NET_WAKE_PATH,
                                        FILE_READ_WRITE | O_NONBLOCK |
                                            O_NOFOLLOW | O_CLOEXEC);
        if (handle >= 0 && !file_handle_is_pipe(handle))
        {
                system_close((positive)handle);
                return -ERROR_INVALID;
        }
        return handle;
}

static COLD fn net_wake_drain(b32 handle)
{
        p8 sink[64];
        bipolar got;

        for (;;)
        {
                got = system_call_3(syscall(read), (positive)handle,
                                    (positive)sink, sizeof(sink));
                if (got <= 0)
                        return;
        }
}

/* The link news that is waiting, all of it, and then one pass: 1 when it
   reconfigured, 0 when nothing in it mattered, negative when the socket
   failed for good. One datagram was read and a pass run for every record in
   it that mattered, so a burst (a dock's links appearing, a radio's scan)
   was as many exchanges begun and cut as it had datagrams, each of them
   NET_NEWS_HOLDOFF_SECONDS long. News that came faster than it was read is
   dropped by the kernel with ENOBUFS, which is not the end of the socket:
   what it would have said is asked instead. Every carrier snapshot is
   forgotten, so each link's next news counts, no link is taken as silent,
   the held link is asked whether it kept its carrier since the lease, and
   the best link is picked again. */
#define NET_NEWS_BURST 256

typedef struct
{
        net_holding address_to held;
        bipolar acted;
} net_event_turn;

static COLD bool net_watch_event_take(netlink_header address_to header,
                                      address_any context)
{
        net_event_turn address_to turn = (net_event_turn address_to)context;

        if (net_link_event(header, turn->held))
                turn->acted = 1;
        return true;
}

//      1 when a pass is owed, 0 when none is, negative for a dead socket.
static COLD bipolar net_watch_drain(b32 events, netlink_buffer address_to message,
                                    net_holding address_to held)
{
        net_event_turn turn = {.held = held};

        for (positive taken = 0; taken < NET_NEWS_BURST; taken++)
        {
                system_poll_descriptor more = {events, SYSTEM_POLL_READ, 0};
                timespec none = {0, 0};
                bipolar got = netlink_receive(events, message, null);

                /* Interrupted or vanished readiness leaves no event to act
                   on. The caller recomputes the lease deadline before
                   waiting again. */
                if (got == NETWORK_INTERRUPTED || got == NETWORK_TRY_AGAIN)
                        break;
                if (got == -ENOBUFS)
                {
                        netlink_forget(address_of net_states);
                        memory_fill(net_quiet, 0, sizeof net_quiet);
                        if (held->index && !held->lost &&
                            !net_link_carrier_kept(held))
                                held->lost = true;
                        turn.acted = 1;
                }
                else if (got < 0)
                        return got;
                else
                        netlink_each(message, net_watch_event_take,
                                     address_of turn);
                if (system_poll_wait(address_of more, 1, address_of none, null) <= 0 ||
                    !(more.returned & SYSTEM_POLL_READ))
                        break;
        }
        return turn.acted;
}

static COLD bipolar net_watch_events(b32 events, netlink_buffer address_to message,
                                     net_holding address_to held)
{
        bipolar acted = net_watch_drain(events, message, held);

        if (acted > 0)
                net_reconfigure_fresh(held);
        return acted;
}

/*
        What the image asks of the kernel's network stack, once, when the
        watcher starts (before any link is brought up, so before the first
        frame of a lease).

        Nothing else in the image writes the network's /proc/sys, so a
        machine ran on Linux's own defaults: ICMP redirects accepted from
        whoever sits on the link (a host that does not forward takes one when
        EITHER the interface or `all` allows it, so both are written, and
        `default` reaches every interface not set by hand, wlan0 as it
        appears included), the per-interface source-route switch on for new
        interfaces, TIME-WAIT assassination by a forged RST allowed, and IPv6
        router advertisements and SLAAC on although nothing here speaks IPv6
        (waterlink's dual-stack sockets and link-local addresses stay: only
        what a neighbour can push at the machine is refused). IPv6 has no
        copy from `default` to the interfaces already there, so each
        directory under net/ipv6/conf is written.

        The filesystem and kernel-pointer settings that were written with
        these are init's now (system_kernel_defaults): they were applied by
        whichever process happened to be the network watcher, so a machine
        whose watcher was never started or gave up (a build without `ip`, a
        watcher that died three times) ran without them, and they are not the
        network's.

        The reference tier (STRICT_REFERENCE) keeps the kernel's own values,
        the rest write the table below. Reverse-path filtering is loose
        (rp_filter 2: a packet whose source this machine has no route to at
        all is dropped) and strict at the tight tier (1: no route back out of
        the interface it came in on). It was left at the kernel's 0 while the
        DHCP client read its OFFER from a UDP socket, which either setting
        starves: the OFFER comes from an address with no route yet (measured:
        OFFERs sent, no REQUEST, in a KVM guest booted with either). The
        client reads it from a packet socket now (dhcp_frames_open). ARP is
        answered only for an address of the interface asked on (arp_ignore
        1), only when the asker is routed out of it (arp_filter 1), asked
        with the best local source (arp_announce 2), and announced when a
        link comes up (arp_notify 1; a new address is announced by
        net_arp_announce).

        At the tight tier a closed port gives nothing away:
        net.ipv4.moonwater_silent 1 (kernel/kernel.c, mw_net_silent_gate)
        has the kernel drop a TCP segment or a UDP datagram for a port
        nothing listens on without the reset or the ICMP port unreachable,
        unless it came over loopback; IPv6 too. The default tier does not
        write it, so it stays at the kernel's 0 and a hand that sets it keeps
        it across a watcher's restart: traceroute over UDP reads the port
        unreachable of its last hop. A kernel built MOONWATER_STOCK has no
        such file, and the write is refused as the others would be.
*/
#if MOONWATER_STRICT_NET >= STRICT_SAFE
//      leaf, written in `all`, `default` and every interface the directory
//      lists, or only the first two for the IPv4 switches the kernel copies.
//      The listing is read to its end, however many interfaces there are:
//      one read of a small buffer left the later ones on the kernel's value.
static COLD fn net_sysctl_family(string_address directory, string_address leaf,
                                 string_address value, bool each)
{
        p8 path[128];
        static const string_address wide[] = {"all", "default", null};

        for (positive at = 0; wide[at]; at++)
        {
                net_kernel_path(path, sizeof path, directory, wide[at], leaf);
                system_sysctl((string_address)path, value);
        }
        if (each)
        {
                p8 names[1024];
                struct linux_dirent64 address_to entry;
                positive have = 0;
                positive at = 0;
                bipolar error = 0;
                bipolar handle = system_open_at(AT_FDCWD, directory,
                                                O_DIRECTORY | O_CLOEXEC);

                if (handle < 0)
                        return;
                while ((entry = file_directory_next(handle, names, sizeof names,
                                                    address_of have,
                                                    address_of at,
                                                    address_of error)))
                {
                        string_address name = (string_address)entry->d_name;

                        if (name[0] == '.' || string_equals(name, "all") ||
                            string_equals(name, "default"))
                                continue;
                        net_kernel_path(path, sizeof path, directory, name,
                                        leaf);
                        system_sysctl((string_address)path, value);
                }
                system_close((positive)handle);
        }
}

static COLD fn net_kernel_defaults(void)
{
        static const string_address quiet[] = {
            "accept_redirects", "secure_redirects", "accept_source_route",
            "send_redirects", null};
        static const string_address quiet_v6[] = {
            "accept_ra", "autoconf", "accept_redirects", null};

        static const string_address arp[][2] = {
            {"arp_ignore", "1\n"}, {"arp_filter", "1\n"},
            {"arp_announce", "2\n"}, {"arp_notify", "1\n"}};

        for (positive at = 0; quiet[at]; at++)
                net_sysctl_family("/proc/sys/net/ipv4/conf", quiet[at], "0\n",
                                  false);
        net_sysctl_family("/proc/sys/net/ipv4/conf", "rp_filter",
                          MOONWATER_STRICT_NET >= STRICT_TIGHT ? "1\n" : "2\n",
                          false);
        for (positive at = 0; at < array_count(arp); at++)
                net_sysctl_family("/proc/sys/net/ipv4/conf", arp[at][0],
                                  arp[at][1], false);
        for (positive at = 0; quiet_v6[at]; at++)
                net_sysctl_family("/proc/sys/net/ipv6/conf", quiet_v6[at],
                                  "0\n", true);
        system_sysctl("/proc/sys/net/ipv4/tcp_rfc1337", "1\n");
        system_sysctl("/proc/sys/net/ipv4/tcp_syncookies", "1\n");
#if MOONWATER_STRICT_NET >= STRICT_TIGHT
        system_sysctl("/proc/sys/net/ipv4/moonwater_silent", "1\n");
#endif
}
#endif

#define NET_RESUME_LOOK_SECONDS 60

/*
        The loopback interface, which the kernel leaves down: nothing at
        boot raises it, so a machine had no 127.0.0.1 and no ::1 (the kernel
        gives lo its addresses when it comes up) and a program that talked
        to itself over TCP or resolved localhost found the network
        unreachable. Interface 1 is lo in the first network namespace, the
        one the machine runs in.
*/
static COLD fn net_loopback_up(void)
{
        bipolar route = netlink_open_groups(0);

        if (route < 0)
                return;
        netlink_link_up((b32)route, 1);
        socket_close((b32)route);
}

static COLD b32 net_watch(void)
{
        netlink_buffer message = {0};
        net_holding held;
        bipolar events;
        bipolar wake;
        bipolar handle;
        positive retry_seconds = 4;

        /* A watcher may return to the hosting shell after a descriptor
           failure and later be started again.  Its carrier snapshots belong
           to the former event stream; retaining them can suppress the
           replacement stream's first transition while no lease is held. */
        netlink_forget(address_of net_states);

        //      O_WRONLY. A failure leaves the handle at -1 and net_out at
        //      log, which is exactly the old behaviour.
        net_kmsg_handle = (b32)system_open_at(
            AT_FDCWD, "/dev/kmsg", 1 | O_CLOEXEC | O_NOFOLLOW);

        if (net_kmsg_handle >= 0)
        {
                net_kmsg_owner = system_call(syscall(getpid));
                net_kmsg_used = 0;
                net_out = net_kmsg;
        }

        events = netlink_open_groups(RTNLGRP_LINK_MASK);

        if (events < 0)
        {
                (void)net_ip_refused("cannot listen for link changes");
                net_kmsg_close();
                return 1;
        }

#if MOONWATER_STRICT_NET >= STRICT_SAFE
        net_kernel_defaults();
#endif
        net_loopback_up();
        wake = net_wake_listen();
        net_wake_watch = wake;
        net_events_watch = events;
        net_exchange_cut = false;
        net_news_holdoff_until = 0;
        memory_fill(net_quiet, 0, sizeof net_quiet);

        //      Configure whatever is already plugged in before waiting for
        //      anything to change, or a machine that boots with its cable in
        //      would wait forever for an event that already happened.
        memory_fill(address_of held, 0, sizeof held);
        net_reconfigure_fresh(address_of held);
        //      And how the machine is reached, as it is at the start.
        net_discovery_soon(false);

        for (;;)
        {
                bipolar got;
                bool link_ready = false;
                bool woken = false;

                /*
                        Wait for a link to change, for moonwater to say the
                        preferred internet changed, or for the lease to reach
                        the point where it should be renewed, whichever comes
                        first. Without the second, a machine that nobody
                        touches keeps an address the server has long since
                        considered free, and the first sign of trouble is
                        somebody else being handed it.
                */
                {
                        positive due = 0;
                        bipolar ready;
                        timespec limit;
                        system_poll_descriptor waited[2];
                        positive count = 1;

                        positive declined = 0;
                        bool looking = false;
                        //      The wait ends for a silent link that is
                        //      asked again while another holds the lease.
                        bool asking = false;

                        if (held.index && held.lease.seconds)
                        {
                                due = net_lease_due_in(address_of held,
                                                       net_seconds());
                                /* The wait below is the monotonic clock's
                                   and sleeps through a suspend, so a lease
                                   due in an hour is looked at every
                                   NET_RESUME_LOOK_SECONDS: a machine that
                                   woke past its lease's end finds out
                                   within that, not an hour of being awake
                                   later. */
                                if (due > NET_RESUME_LOOK_SECONDS)
                                {
                                        due = NET_RESUME_LOOK_SECONDS;
                                        looking = true;
                                }
                                {
                                        positive quiet =
                                            net_quiet_due_in(net_seconds());

                                        if (quiet && quiet <= due)
                                        {
                                                due = quiet;
                                                looking = false;
                                                asking = true;
                                        }
                                }
                        }
                        else
                        {
                                due = retry_seconds;
                                declined = net_decline_left(0);
                        }

                        waited[0].descriptor = (b32)events;
                        waited[0].events = SYSTEM_POLL_READ;
                        waited[0].returned = 0;
                        if (wake >= 0)
                        {
                                waited[1].descriptor = (b32)wake;
                                waited[1].events = SYSTEM_POLL_READ;
                                waited[1].returned = 0;
                                count = 2;
                        }

                        limit.tv_sec = (b64)(due ? due : retry_seconds);
                        limit.tv_nsec = 0;
                        //      With no lease, the next pass moves by up to a
                        //      second either way, as dhcp_ask's backoff does:
                        //      machines whose server went away together do
                        //      not come back to it in step.
                        if (!held.index || !held.lease.seconds)
                        {
                                p16 draw = 0;

                                if (!system_random_fill(address_of draw,
                                                        sizeof draw, 1))
                                {
                                        positive ms = retry_seconds * 1000 -
                                                      1000 + draw % 2001;

                                        limit.tv_sec = (b64)(ms / 1000);
                                        limit.tv_nsec = (b64)(ms % 1000 * 1000000);
                                }
                        }
                        //      A declined link is asked when its wait ends,
                        //      not a backoff step later.
                        if (declined && declined < (positive)limit.tv_sec * 1000)
                        {
                                limit.tv_sec = (b64)(declined / 1000);
                                limit.tv_nsec = (b64)(declined % 1000 * 1000000);
                        }
                        ready = system_poll_wait(waited, count, address_of limit,
                                                 null);
                        if (ready < 0)
                        {
                                /* A signal does not turn the following
                                   receive into an unbounded wait: recompute
                                   the lease deadline and poll again. Other
                                   descriptor failures terminate the watcher. */
                                if (ready == NETWORK_INTERRUPTED)
                                        continue;
                                break;
                        }

                        if (ready > 0)
                        {
                                if (waited[0].returned & SYSTEM_POLL_INVALID)
                                        break;
                                link_ready = (waited[0].returned &
                                              SYSTEM_POLL_READ) != 0;
                                if (count == 2 &&
                                    (waited[1].returned & SYSTEM_POLL_READ))
                                {
                                        net_wake_drain((b32)wake);
                                        woken = true;
                                }
                        }

                        if (!ready)
                        {
                                if (wake < 0)
                                {
                                        wake = net_wake_listen();
                                        net_wake_watch = wake;
                                }

                                if (looking)
                                        continue;

                                /* The better link that was silent: the walk
                                   asks it and comes back to the lease that
                                   is held when it says nothing again. */
                                if (asking)
                                {
                                        net_reconfigure_fresh(address_of held);
                                        //      A pass that was cut has not
                                        //      passed anything: it goes on
                                        //      when what cut it is read,
                                        //      with the link's seconds kept.
                                        if (!net_exchange_cut)
                                                net_quiet_passed(net_seconds());
                                        continue;
                                }

                                if (!held.index || !held.lease.seconds)
                                {
                                        net_reconfigure_fresh(address_of held);
                                        if (declined)
                                                continue;
                                        if (!held.index || !held.lease.seconds)
                                        {
                                                retry_seconds *= 2;
                                                if (retry_seconds > 10)
                                                        retry_seconds = 10;
                                        }
                                        else
                                                retry_seconds = 4;
                                        continue;
                                }

                                /* A renewal timeout must not extend a lease.
                                   At the actual deadline first remove the old
                                   address, route and resolver, then discover
                                   from a clean state. */
                                if (net_lease_expired_at(address_of held,
                                                         net_seconds()))
                                {
                                        held.lost = true;
                                        net_reconfigure_fresh(address_of held);
                                        continue;
                                }

                                positive now = net_seconds();
                                bool rebinding = net_lease_rebinding_at(
                                    address_of held, now);
                                positive attempt = net_lease_attempt_time(
                                    address_of held, now, rebinding);
                                dhcp_lease renewed = held.lease;
                                bipolar renewal = net_dhcp_apart(
                                    held.name, held.hardware,
                                    address_of renewed,
                                    rebinding ? NET_DHCP_REBIND : NET_DHCP_RENEW,
                                    attempt);

                                if (renewal == DHCP_OK)
                                {
                                        bool applied = false;

                                        handle = netlink_open_groups(0);

                                        if (handle >= 0)
                                        {
                                                if (!net_apply_lease(
                                                        (b32)handle,
                                                        held.index, held.name,
                                                        held.hardware,
                                                        address_of renewed,
                                                        address_of held,
                                                        false))
                                                {
                                                        applied = true;
                                                        string_format(net_out, "ip: lease %s on %w\n",
                                                                      rebinding ? (string_address)"rebound"
                                                                                : (string_address)"renewed",
                                                                      writer_terminal_quoted_name,
                                                                      held.name);
                                                        net_flush();
                                                }
                                                socket_close((b32)handle);
                                        }
                                        if (applied)
                                                continue;
                                }

                                {
                                        positive now = net_seconds();

                                        if (renewal != DHCP_REFUSED &&
                                            !net_lease_expired_at(
                                                address_of held, now))
                                        {
                                                net_lease_retry_after(
                                                    address_of held, now,
                                                    rebinding);
                                                continue;
                                        }
                                        held.lost = true;
                                }

                                net_reconfigure_fresh(address_of held);
                                continue;
                        }
                }

                if (link_ready)
                {
                        got = net_watch_events((b32)events,
                                               address_of message,
                                               address_of held);
                        if (got < 0)
                                break;
                        if (got > 0)
                        {
                                retry_seconds = 4;
                                woken = false;
                                net_discovery_soon(true);
                        }
                }

                if (woken)
                {
                        retry_seconds = 4;
                        net_reconfigure_fresh(address_of held);
                }
                else if (net_exchange_cut)
                {
                        /* An exchange was cut for news that turned out to
                           matter to nobody: it asks again at once, not after
                           the idle wait. */
                        net_exchange_cut = false;
                        net_reconfigure_fresh(address_of held);
                }
        }

        net_wake_watch = -1;
        net_events_watch = -1;
        netlink_forget(address_of message);
        socket_close((b32)events);
        if (wake >= 0)
                system_close((b32)wake);
        net_kmsg_close();
        netlink_forget(address_of net_states);

        return 1;
}

//      One table dumped, one line per entry; routes print interface names.
static COLD b32 net_show(b32 handle, p16 type, positive body, p8 family,
                    netlink_visitor line, const char address_to doing)
{
        bipolar shown = type == RTM_GETROUTE ? net_names_gather(handle) : 0;

        if (shown >= 0)
                shown = netlink_dump(handle, type, body, family, line, null);
        return shown < 0 ? net_refused((string_address)doing, shown) : 0;
}

//      The interface a show names, after an optional "dev": none names
//      all of them, and one that is not there is an error and not a table
//      of every other.
static COLD b32 net_show_device(b32 handle)
{
        string_address name = net_words() > 3 ? net_word(3) : null;
        bipolar index;

        net_show_only = 0;
        if (name && net_word_is(name, "dev", 3))
                name = net_words() > 4 ? net_word(4) : null;
        if (!name)
                return 0;
        index = net_index_of(handle, name);
        if (index < 0)
        {
                string_format(net_out, "ip: Device \"%w\" does not exist.\n",
                              writer_terminal_quoted_name, name);
                net_flush();
                return 1;
        }
        net_show_only = (p32)index;
        return 0;
}

static COLD b32 net_ip(void)
{
        bipolar handle;
        string_address object = net_words() > 1 ? net_word(1) : null;
        string_address verb = net_words() > 2 ? net_word(2) : null;
        bool show = !verb || net_word_is(verb, "show", 1) ||
                    net_word_is(verb, "list", 1);
        b32 status = 0;

        if (!object || net_word_is(object, "help", 4) ||
            string_equals(object, "-h") || string_equals(object, "--help"))
        {
                string_format(log, "usage: ip auto | link | addr | route\n"
                                   "       ip auto   find a link, bring it up, "
                                   "take a lease\n"
                                   "       ip watch  the same, now and whenever "
                                   "a cable changes\n"
                                   "       ip link set NAME up|down\n"
                                   "       ip addr add|del A.B.C.D/N dev NAME\n"
                                   "       ip route add|del default|A.B.C.D/N via A.B.C.D [dev NAME]\n");
                log_flush();
                return object ? 0 : 1;
        }

        handle = netlink_open_groups(0);

        return_if(handle < 0, net_ip_refused("cannot open a netlink socket"));

        //      auto ------------------------------------------------------
        if (net_word_is(object, "auto", 2))
        {
                status = net_auto((b32)handle, null);
        }
        //      watch -----------------------------------------------------
        else if (net_word_is(object, "watch", 1))
        {
                socket_close((b32)handle);
                return net_watch();
        }
        //      link ------------------------------------------------------
        else if (net_word_is(object, "link", 1))
        {
                if (show)
                        status = net_show_device((b32)handle) ? 1
                                 : net_show((b32)handle, RTM_GETLINK, sizeof(netlink_link),
                                            AF_UNSPEC, net_link_line, "link show");
                else if (net_word_is(verb, "set", 3) && net_words() == 5 &&
                         (net_word_is(net_word(4), "up", 2) ||
                          net_word_is(net_word(4), "down", 4)))
                {
                        bool up = net_word_is(net_word(4), "up", 2);
                        bipolar index = net_index_of((b32)handle, net_word(3));

                        status = net_done("link set", index < 0 ? index
                                          : netlink_link_flag_up((b32)handle, (p32)index, up));
                }
                else
                        status = net_ip_refused(
                            "link: only 'show' and 'set NAME up|down'");
        }
        //      addr ------------------------------------------------------
        else if (net_word_is(object, "address", 1))
        {
                bool del = verb && net_word_is(verb, "delete", 3);

                if (show)
                        status = net_show_device((b32)handle) ? 1
                                 : net_show((b32)handle, RTM_GETADDR, sizeof(netlink_address),
                                            AF_INET, net_address_line, "addr show");
                else if ((net_word_is(verb, "add", 1) || del) && net_words() == 6 &&
                         net_word_is(net_word(4), "dev", 3))
                {
                        p32 host = 0;
                        p8 bits = 32;
                        bipolar index;

                        if (!net_split_prefix(net_word(3), address_of host,
                                              address_of bits))
                                status = net_ip_refused(
                                    del ? "addr del: not an address"
                                        : "addr add: not an address");
                        else
                        {
                                index = net_index_of((b32)handle, net_word(5));
                                status = net_done(del ? "addr del" : "addr add",
                                    index < 0 ? index
                                    : del ? netlink_address_delete((b32)handle, (p32)index, host, bits)
                                          : netlink_address_add((b32)handle, (p32)index, host, bits));
                        }
                }
                else
                        status = net_ip_refused(
                            "addr: only 'show' and 'add|del A.B.C.D/N dev NAME'");
        }
        //      route -----------------------------------------------------
        else if (net_word_is(object, "route", 1))
        {
                bool del = verb && net_word_is(verb, "delete", 3);

                if (show)
                        status = net_show((b32)handle, RTM_GETROUTE, sizeof(netlink_route),
                                          AF_INET, net_route_line, "route show");
                else if ((net_word_is(verb, "add", 1) || del) && net_words() >= 4)
                {
                        p32 dest = 0;
                        p8 bits = 0;
                        bipolar gateway = 0;
                        bipolar index = 0;
                        bool ok = net_word_is(net_word(3), "default", 3) ||
                                  net_split_prefix(net_word(3), address_of dest, address_of bits);
                        positive at = 4;

                        if (ok && at + 1 < net_words() && net_word_is(net_word(at), "via", 3))
                        {
                                gateway = string_to_host(net_word(at + 1));
                                at += 2;
                        }
                        if (ok && gateway >= 0 && at + 1 < net_words() &&
                            net_word_is(net_word(at), "dev", 3))
                        {
                                index = net_index_of((b32)handle, net_word(at + 1));
                                at += 2;
                        }
                        if (!ok || gateway < 0)
                                status = net_ip_refused(
                                    del ? "route del: not an address"
                                        : "route add: not an address");
                        else if (at != net_words() || (!del && !gateway && !index))
                                status = net_ip_refused(
                                    "route: only 'show' and 'add|del default|A.B.C.D/N via A.B.C.D [dev NAME]'");
                        else
                                status = net_done(del ? "route del" : "route add",
                                    index < 0 ? index
                                    : del ? netlink_route_delete((b32)handle, dest, bits, (p32)gateway, (p32)index)
                                          : netlink_route_add((b32)handle, dest, bits, (p32)gateway, (p32)index));
                }
                else
                        status = net_ip_refused(
                            "route: only 'show' and 'add|del default|A.B.C.D/N via A.B.C.D [dev NAME]'");
        }
        else
                status = net_ip_refused(
                    "unknown object; try link, addr or route");

        log_flush();
        socket_close((b32)handle);

        return status;
}

#endif // STANDARD_MODERN_C_SHELL_NET
