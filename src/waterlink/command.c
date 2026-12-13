/*
        `moonwater link`: the verbs.

                link                    who this machine is linked with and
                                        what each may do
                link on | off           the listener, kept across boots
                link on | off NAME      the machine called NAME switched on or
                                        off, kept with its grants either way
                link pair [NAME]        a code, and wait for a machine to use it
                link cancel             end every wait for a code
                link NAME CODE [HOST[:PORT]]   link to the machine called NAME;
                                        HOST, its address, greeted directly
                                        where multicast and the sweep do not
                                        reach (another subnet or /24)
                link transport [network|tcp|auto|modem]   how machines reach each other
                link public [on|off]    the public route: tell and dial public addresses [off]
                link modem key          the modem's key, made on first use, in hex
                link modem send FILE    FILE over the sound card, to the receiver
                link NAME [COMMAND...]  a terminal on NAME, or one command
                link push NAME FILE PATH   a file there, whole or not at all
                link pull NAME PATH FILE   and back
                link sync NAME DIR PATH [--exclude PATTERN]... [--watch]
                                        [--dry-run] [--full]   PATH there made
                                        the same as DIR, what changed alone,
                                        and with --watch kept so (sync.c)
                link NAME --sync DIR:PATH COMMAND...   the sync, then the
                                        command in PATH, in one session
                link bench NAME [--size MB] [--keys N]   random bytes and
                                        zeros each way, and what the link
                                        did with them (sync.c)
                link log NAME           follow the far kernel log
                link pad NAME [DEVICE]  this machine's game pad played on
                                        NAME, as if plugged in there (pad.c)
                link pad stop           and no more
                link pad                the pads sent from here and made here
                link add NAME KEY [HOST[:PORT]]   link by key, with no code
                link remove NAME
                link allow NAME GRANT...
                link deny NAME GRANT...
                link group ...          machines on one network that link
                                        themselves; new, key, add and stamp
                                        are the group a stick carries (below,
                                        before link_group_leave)
                link doctor             the listener, port, addresses, subnets,
                                        route, discovery and the machines linked:
                                        each pass, fail or warn, and the fix; each
                                        group's key fingerprint; then how this
                                        machine is reached
                link paths              the ways in this machine has, and where
                                        each machine linked was last heard

        `key` and `serve` are not in the page: the key is in the status, and
        `serve` is how the listener starts itself.

        Linking is by key and both ways, as WireGuard's is: each machine is
        told the other's key, and a machine answers only a key it was told.
        A new machine may do everything a grant names until it is denied one
        by name: a code, a key added and a group give the two a terminal, a
        command, files, the log and input, in both directions.

        A machine is known by the name it gave when it was paired, and what
        the record is, is its key. Renamed (`moonwater name NEW`, or the
        hostname of a Mac), the machine says the new name in every session
        and every greeting it makes -- a listener within a second, a client at
        its start -- and the record that has its key takes it, with one line
        saying so, so that `link NEW` reaches it and `link OLD` no longer
        does. A name given with link add is the person's, and is left alone.
        A name another machine has here is not taken: the one that was renamed
        is kept under it with its key's suffix, as when it is paired.

        The grants: shell is a terminal, run is one command, log follows the
        kernel log, and files is push and pull of any file root has. files is
        root: it is as powerful as shell, since a file pushed over anything
        root runs is a command, and a person grants it knowing that. A few
        paths are left out of it (the link's own files, /root/rules,
        /lib/moonwater and /run/moonwater, link_path_is_own) as a guard
        against a push that lands somewhere by accident, not to keep a peer
        with files from root.

        The switch, the key and the machines live in /root, beside the
        wireless networks, so install carries them to the disk and wipe keeps
        them. On a Mac they live in the user's ~/Library/Application Support/
        moonwater instead (host_darwin.c), and nothing on a Mac is root's.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#ifndef WATERLINK_COMMAND_INCLUDED
#define WATERLINK_COMMAND_INCLUDED

#include "service.c"

static fn link_grants_text(p32 may, p8 address_to text, positive room)
{
        text[0] = 0;
        for (positive at = 0; at < array_count(link_grants); at++)
                if (may & link_grants[at].bit)
                {
                        if (text[0])
                                string_append_bounded(text, " ", room);
                        string_append_bounded(text, link_grants[at].name, room);
                }
        if (!text[0])
                string_copy_bounded(text, "nothing", room);
}

/*
        Where a machine is, against where this one is.

        Multicast discovery reaches the machines on this machine's own links
        and no further: a router does not pass 224.0.0.251, and an mDNS packet
        that crossed one is not believed (its TTL is short of 255). Within one
        subnet it reaches as far as the network passes it, which is not always
        all of it: a router that hands Wi-Fi and the cable a /24 each out of
        one /22 often keeps multicast on the side it came from. A code's sweep
        greets the hosts of the waiting machine's subnets, a /24 at the most
        around each address (nearby.c, link_sweep_fill). So a machine outside
        every /24 around this machine's addresses is not swept for, one on no
        subnet of this machine's is found by neither, and both are reached
        for certain only at their address: link NAME CODE HOST for a code,
        link add NAME KEY HOST by key. The subnets are this machine's IPv4
        ones as the network setup walks them (discovery_interfaces_each),
        loopback left out.
*/
#define LINK_SUBNETS DISCOVERY_LAN_INTERFACES // as many as the network setup walks
#define LINK_SUBNET_TEXT 21 // a.b.c.d/NN and a blank

typedef struct
{
        p32 address[LINK_SUBNETS]; // host order
        p32 mask[LINK_SUBNETS];    // host order; all ones when none was said
        positive count;
} link_subnets;

static fn link_subnets_add(address_any context, b32 index, p32 host, p32 mask)
{
        link_subnets address_to subnets = context;

        (void)index;
        if (!host || (host >> 24) == 127 || subnets->count == LINK_SUBNETS)
                return;
        for (positive at = 0; at < subnets->count; at++)
                if (subnets->address[at] == host)
                        return;
        subnets->address[subnets->count] = host;
        subnets->mask[subnets->count++] = mask ? mask : 0xffffffffu;
}

static fn link_subnets_read(link_subnets address_to subnets)
{
        memory_zero(subnets, sizeof(address_to subnets));
        discovery_interfaces_each(link_subnets_add, subnets);
}

//      What the sweep greets of a subnet: a /24 at the most (link_sweep_fill).
static p32 link_swept_mask(p32 mask)
{
        return mask < 0xffffff00u ? 0xffffff00u : mask;
}

//      The ones of a mask from the top, which is a subnet's prefix length.
static positive link_mask_bits(p32 mask)
{
        positive bits = 0;

        while (bits < 32 && (mask & (0x80000000u >> bits)))
                bits++;
        return bits;
}

//      a.b.c.d/N, of an address and a mask: the address as it is with
//      address_too, else the subnet's first address. Up to 18 bytes and the end.
static positive link_subnet_text(p32 host, p32 mask, p8 address_too,
                                 p8 address_to text)
{
        positive used = host_into(text, address_too ? host : host & mask);

        text[used++] = '/';
        used += positive_into(text + used, link_mask_bits(mask));
        text[used] = 0;
        return used;
}

/*      Every subnet, after one another with a blank, LINK_SUBNET_TEXT bytes
        each at most: the addresses with theirs (address_too), the subnets, or
        the /24s the sweep greets of them (swept). */
static fn link_subnets_text(const link_subnets address_to subnets, p8 address_too,
                            p8 swept, p8 address_to text, positive room)
{
        positive used = 0;

        text[0] = 0;
        for (positive at = 0; at < subnets->count && used + LINK_SUBNET_TEXT < room; at++)
        {
                p32 mask = swept ? link_swept_mask(subnets->mask[at]) : subnets->mask[at];

                if (used)
                        text[used++] = ' ';
                used += link_subnet_text(subnets->address[at], mask, address_too,
                                         text + used);
        }
}

/*      How far an address is from this machine, as multicast and a code's
        sweep see it: in the /24 (or narrower subnet) around an address of
        this machine's, which both reach (NEAR); on a subnet of this
        machine's but outside all of those, which the sweep does not greet
        and multicast reaches only where the network passes it (WIDE); or on
        no subnet of this machine's, which neither reaches (FAR). Only IPv4
        is judged: anything else (IPv6, whose link-local scope is an
        interface's and whose global addresses go where the routes say) is
        NEAR, and so is any address when this machine has no subnet, which is
        NO-ROUTE's to say and not this. */
#define LINK_REACH_NEAR 0
#define LINK_REACH_WIDE 1
#define LINK_REACH_FAR 2

static positive link_subnet_reach(const link_subnets address_to subnets,
                                  const p8 address_to address)
{
        positive reach = LINK_REACH_FAR;
        p32 host;

        if (!subnets->count || !link_address_mapped((p8 address_to)address))
                return LINK_REACH_NEAR;
        host = network_load_32((p8 address_to)address + 12);
        if ((host >> 24) == 127)
                return LINK_REACH_NEAR;
        for (positive at = 0; at < subnets->count; at++)
        {
                if (!((host ^ subnets->address[at]) & link_swept_mask(subnets->mask[at])))
                        return LINK_REACH_NEAR;
                if (!((host ^ subnets->address[at]) & subnets->mask[at]))
                        reach = LINK_REACH_WIDE;
        }
        return reach;
}

/*      NET-SUBNET's words for an address that is not NEAR, with this
        machine's side of it (its subnets for FAR, the /24s its sweep greets
        for WIDE) in here, which has room for LINK_SUBNETS of them. */
static string_address link_reach_words(const link_subnets address_to subnets,
                                       positive reach, p8 address_to here,
                                       positive room)
{
        link_subnets_text(subnets, false, reach == LINK_REACH_WIDE, here, room);
        return reach == LINK_REACH_WIDE
                   ? (string_address) "it is on a subnet of this machine's but outside the "
                                      "/24 around each of its addresses, which is all a "
                                      "code's sweep greets, and multicast reaches it only "
                                      "where the network passes it between the two (Wi-Fi "
                                      "and the cable often do not)"
                   : (string_address) "no address of this machine's is on its subnet, so "
                                      "neither multicast discovery nor a code's sweep "
                                      "reaches it";
}

/*
        HOST[:PORT], the other machine's address given with a code (link NAME
        CODE HOST): an IP address as digits, a.b.c.d or a.b.c.d:PORT, or
        IPv6 bare or in brackets ([fe80::1]:PORT), and one machine's: not
        0.0.0.0, multicast or the broadcast block. A name is refused and not
        looked up: a code's greeting goes to whatever the word comes to, and
        what a resolver answers is an address somebody else chose. PORT is 1
        to 65535; with none it is the link port this machine keeps (moonwater
        link port, 22348 unless that says another), as link add takes it.
        0 when it is one, else which of the reasons below it is not.
*/
#define LINK_HINT_NOT_IP 1
#define LINK_HINT_BAD_PORT 2
#define LINK_HINT_NOT_ONE 3

static positive link_hint_parse(string_address text, p8 address_to address,
                                p16 address_to port)
{
        p8 host[64];
        positive length = string_length(text);
        string_address colon = null;
        p8 six;

        memory_zero(address, 16);
        address_to port = link_port();
        if (text[0] == '[')
        {
                string_address close = string_first_of(text, ']');

                if (!close)
                        return LINK_HINT_NOT_IP;
                if (close[1] == ':')
                        colon = close + 1;
                else if (close[1])
                        return LINK_HINT_NOT_IP;
                length = (positive)(close - text - 1);
                text++;
                six = true;
        }
        else
        {
                string_address first = string_first_of(text, ':');

                six = first && string_first_of(first + 1, ':');
                colon = six ? null : first;
                if (colon)
                        length = (positive)(colon - text);
        }
        if (!length || length >= sizeof host)
                return LINK_HINT_NOT_IP;
        memory_copy(host, text, length);
        host[length] = 0;
        if (six ? !net_ipv6_literal(host, length, address)
                : !discovery_parse4(host, length, address))
                return LINK_HINT_NOT_IP;
        if (colon)
        {
                positive value = 0;

                if (!colon[1] || !string_digits_checked_exact(colon + 1, 10, address_of value) ||
                    !value || value > 65535)
                        return LINK_HINT_BAD_PORT;
                address_to port = (p16)value;
        }
        return link_address_unicast(address) ? 0 : LINK_HINT_NOT_ONE;
}

/*
        Whether anything takes datagrams at a place: one empty datagram to
        it, on a socket connected to it, and up to wait for what comes back.
        A port nothing has open is answered by the machine there with ICMP's
        port unreachable, which the connected socket reads as ECONNREFUSED:
        LINK_PROBE_CLOSED, the link there is off. A network that says it has
        no way there is LINK_PROBE_NO_ROUTE. Anything else is
        LINK_PROBE_SILENT, which says nothing: a listener drops an empty
        datagram unread, and so does a firewall, or a machine that is off.
        The datagram is empty: no handshake, no name, no key, nothing to
        answer. Up to LINK_PROBES places at once, each on a socket of its own.
*/
#define LINK_PROBE_SILENT 0
#define LINK_PROBE_CLOSED 1
#define LINK_PROBE_NO_ROUTE 2
#define LINK_PROBES 8

typedef struct
{
        p8 address[16];
        p16 port;
        p8 said; // LINK_PROBE_*
} link_probe;

static p8 link_probe_word(bipolar error)
{
        if (error == -ECONNREFUSED)
                return LINK_PROBE_CLOSED;
        if (error == -ENETUNREACH || error == -EHOSTUNREACH ||
            error == -ENETDOWN || error == -EHOSTDOWN)
                return LINK_PROBE_NO_ROUTE;
        return LINK_PROBE_SILENT;
}

static bipolar link_probe_socket(const link_probe address_to probe)
{
        b32 zero = 0;
        bipolar handle = link_datagram_socket(AF_INET6);
        bipolar connected;

        if (handle >= 0)
        {
                socket_address_internet6 to;

                (void)socket_option_set((b32)handle, SOL_IPV6, IPV6_V6ONLY,
                                        address_of zero, sizeof zero);
                link_socket_address(address_of to, (p8 address_to)probe->address,
                                    probe->port);
                connected = socket_connect((b32)handle, address_of to, sizeof to);
        }
        else if (link_address_mapped((p8 address_to)probe->address) &&
                 (handle = link_datagram_socket(AF_INET)) >= 0)
        {
                socket_address_internet to = {
                    .family = AF_INET, .port = network_order_16(probe->port),
                    .host = network_order_32(network_load_32((p8 address_to)probe->address + 12))};

#if defined(MACOS)
                to.length = sizeof to;
#endif
                connected = socket_connect((b32)handle, address_of to, sizeof to);
        }
        else
                return handle;
        if (connected < 0)
        {
                socket_close((b32)handle);
                return connected;
        }
        return handle;
}

static fn link_probe_places(link_probe address_to probes, positive count,
                            p64 wait_ns)
{
        bipolar handle[LINK_PROBES];
        positive open = 0;
        p64 until = system_clock_ns(HOST_CLOCK_BOOTTIME) + wait_ns;

        if (count > LINK_PROBES)
                count = LINK_PROBES;
        for (positive at = 0; at < count; at++)
        {
                p8 nothing = 0;
                bipolar sent;

                probes[at].said = LINK_PROBE_SILENT;
                handle[at] = link_probe_socket(probes + at);
                if (handle[at] < 0)
                {
                        probes[at].said = link_probe_word(handle[at]);
                        continue;
                }
                sent = socket_send((b32)handle[at], address_of nothing, 0, 0, null, 0);
                if (sent < 0)
                {
                        probes[at].said = link_probe_word(sent);
                        socket_close((b32)handle[at]);
                        handle[at] = -1;
                        continue;
                }
                open++;
        }
        while (open)
        {
                system_poll_descriptor watch[LINK_PROBES];
                positive which[LINK_PROBES];
                positive watched = 0;
                p64 now = system_clock_ns(HOST_CLOCK_BOOTTIME);
                timespec limit;
                bipolar ready;

                if (now >= until)
                        break;
                limit = (timespec){(until - now) / 1000000000ull, (until - now) % 1000000000ull};
                for (positive at = 0; at < count; at++)
                        if (handle[at] >= 0)
                        {
                                watch[watched] = (system_poll_descriptor){(b32)handle[at],
                                                                          SYSTEM_POLL_READ, 0};
                                which[watched++] = at;
                        }
                ready = system_poll_wait(watch, watched, address_of limit, null);
                if (ready == -EINTR)
                        continue;
                if (ready <= 0)
                        break;
                for (positive at = 0; at < watched; at++)
                {
                        positive place = which[at];
                        p8 byte;
                        bipolar got;

                        if (!watch[at].returned)
                                continue;
                        got = socket_receive((b32)handle[place], address_of byte, 1, 0,
                                             null, null);
                        if (got == -EAGAIN || got == -EINTR)
                                continue;
                        probes[place].said = got < 0 ? link_probe_word(got) : LINK_PROBE_SILENT;
                        socket_close((b32)handle[place]);
                        handle[place] = -1;
                        open--;
                }
        }
        for (positive at = 0; at < count; at++)
                if (handle[at] >= 0)
                        socket_close((b32)handle[at]);
}

/*      A route's places as text, after one another: from up to before. */
static fn link_places_text(const struct link_place address_to places, positive from,
                           positive before, p8 address_to text, positive room)
{
        text[0] = 0;
        for (positive at = from; at < before; at++)
        {
                p8 place[64];

                link_place_text((p8 address_to)places[at].address, places[at].port, place);
                if (at > from)
                        string_append_bounded((string_address)text, ", ", room);
                string_append_bounded((string_address)text, (string_address)place, room);
        }
}

/*      What a route that heard nothing found, from the empty datagram to each
        of its places (link_probe_places): LISTENER-OFF when one says nothing
        listens on its port, NO-ROUTE when none has a way there, NET-SUBNET
        when every one is on no subnet of this machine's, and NO-ANSWER as it
        was otherwise. at is the first place that says so, for the line. */
static p8 link_route_heard(const link_probe address_to probes, positive from, positive before,
                           const link_subnets address_to subnets, positive address_to at)
{
        positive no_route = 0;
        positive far = 0;

        address_to at = from;
        for (positive look = from; look < before; look++)
                if (probes[look].said == LINK_PROBE_CLOSED)
                {
                        address_to at = look;
                        return LINK_WHY_LISTENER_OFF;
                }
        for (positive look = from; look < before; look++)
        {
                no_route += probes[look].said == LINK_PROBE_NO_ROUTE;
                far += link_subnet_reach(subnets, probes[look].address) == LINK_REACH_FAR;
        }
        if (before > from && no_route == before - from)
                return LINK_WHY_NO_ROUTE;
        if (before > from && far == before - from)
                return LINK_WHY_NET_SUBNET;
        return LINK_WHY_NO_ANSWER;
}

/*      The routes a dial to name tried, and why each failed, a line each
        after the line that says it did not answer, with the stable tag
        first: the same words the status says of the attempt. A route that
        heard nothing is asked once more why, with an empty datagram to each
        of its places (link_route_heard), and its tag is kept as that says. */
static fn link_routes_failed_say(string_address name, struct link_route address_to route,
                                 const struct link_place address_to places, positive count,
                                 positive direct)
{
        link_probe probes[LINK_PLACES_PER_PEER];
        link_subnets subnets;
        p32 now = link_route_clock();
        p8 carrier = link_carrier(link_now());
        string_address over = carrier == LINK_CARRIER_TCP    ? (string_address) "over tcp"
                              : carrier == LINK_CARRIER_AUTO ? (string_address) "over udp, then tcp"
                                                             : (string_address) "over udp";

        link_subnets_read(address_of subnets);
        memory_zero(probes, sizeof probes);
        for (positive at = 0; at < count && at < LINK_PLACES_PER_PEER; at++)
        {
                memory_copy(probes[at].address, places[at].address, 16);
                probes[at].port = places[at].port;
        }
        for (positive at = 0; at < count; at += LINK_PROBES)
                link_probe_places(probes + at, count - at < LINK_PROBES ? count - at : LINK_PROBES,
                                  300000000ull);

        for (p8 kind = 1; kind < LINK_ROUTES; kind++)
        {
                p8 why = route->why[kind];
                positive from = kind == LINK_ROUTE_DIRECT ? 0 : direct;
                positive before = kind == LINK_ROUTE_DIRECT    ? direct
                                  : kind == LINK_ROUTE_ADDRESS ? count
                                                               : direct;
                positive first = from;
                p8 list[LINK_PLACES_PER_PEER * 50];
                p8 place[64];
                string_address route_name = link_route_names[kind];

                if (!why || why == LINK_WHY_WORKED)
                        continue;
                if (kind == LINK_ROUTE_PUBLIC && why != LINK_WHY_NONE_KNOWN && why != LINK_WHY_BACKOFF &&
                    why != LINK_WHY_OFF)
                {
                        struct link_place told[2];
                        positive count_told = link_public_places(route->key, told, array_count(told));

                        link_places_text(told, 0, count_told, list, sizeof list);
                        string_format(log_error, host_label "%s: route public: %s: nothing answered at the "
                                                            "public address %s told, %s %s\n",
                                      name, link_why_tags[why < LINK_WHYS ? why : 1], name,
                                      (string_address)list, over);
                        continue;
                }
                if (kind == LINK_ROUTE_RELAY && why != LINK_WHY_NONE_KNOWN && why != LINK_WHY_BACKOFF &&
                    why != LINK_WHY_OFF)
                {
                        string_format(log_error, host_label "%s: route relay: %s: asked through %s\n", name,
                                      link_why_tags[why < LINK_WHYS ? why : 1],
                                      link_relay_said[0] ? (string_address)link_relay_said
                                                         : (string_address) "no machine");
                        continue;
                }
                //      The probe is a UDP datagram: with TCP the carrier, a
                //      closed UDP port says nothing of the listener.
                if (why == LINK_WHY_NO_ANSWER && before > from && carrier != LINK_CARRIER_TCP)
                        why = route->why[kind] = link_route_heard(probes, from, before,
                                                                  address_of subnets,
                                                                  address_of first);
                link_places_text(places, from, before, list, sizeof list);
                place[0] = 0;
                if (first < count)
                        link_place_text((p8 address_to)places[first].address, places[first].port,
                                        place);
                switch (why)
                {
                case LINK_WHY_LISTENER_OFF:
                        string_format(log_error, host_label "%s: route %s: LISTENER-OFF: %s "
                                                            "answers that nothing listens on udp %p "
                                                            "there  next: moonwater link on, on %s\n",
                                      name, route_name, (string_address)place,
                                      (positive)places[first].port, name);
                        break;
                case LINK_WHY_NO_ROUTE:
                        string_format(log_error, host_label "%s: route %s: NO-ROUTE: this machine "
                                                            "has no way to %s  next: moonwater link "
                                                            "doctor\n",
                                      name, route_name, (string_address)list);
                        break;
                case LINK_WHY_NET_SUBNET:
                        string_format(log_error, host_label "%s: route %s: NET-SUBNET: nothing "
                                                            "answered at %s %s, and no address of this "
                                                            "machine's is on its subnet\n",
                                      name, route_name, (string_address)list, over);
                        break;
                case LINK_WHY_BAD_KEY:
                        string_format(log_error, host_label "%s: route %s: BAD-KEY: a machine at "
                                                            "%s answered with another key, so it is "
                                                            "not the one linked\n",
                                      name, route_name, (string_address)list);
                        break;
                case LINK_WHY_NONE_KNOWN:
                        if (kind == LINK_ROUTE_PUBLIC)
                                string_format(log_error, host_label "%s: route public: NONE-KNOWN: not "
                                                                    "tried: %s has told this machine no public "
                                                                    "address (it tells one with link public on "
                                                                    "there)\n",
                                              name, name);
                        else if (kind == LINK_ROUTE_RELAY)
                                string_format(log_error, host_label "%s: route relay: NONE-KNOWN: not "
                                                                    "tried: no other machine is linked "
                                                                    "here to ask\n",
                                              name);
                        else
                                string_format(log_error, host_label "%s: route %s: NONE-KNOWN: not "
                                                                    "tried: no address of %s's is known but "
                                                                    "its record's (the listener keeps each "
                                                                    "one %s is heard at)\n",
                                              name, route_name, name, name);
                        break;
                case LINK_WHY_BACKOFF:
                        string_format(log_error, host_label "%s: route %s: BACKOFF: not tried: "
                                                            "%p %s in a row, the last %p seconds ago, "
                                                            "and it is tried again in %p seconds\n",
                                      name, route_name, (positive)route->fails[kind],
                                      route->fails[kind] == 1 ? "failure" : "failures",
                                      (positive)(now - route->failed[kind]),
                                      (positive)link_route_left(route, kind, now));
                        break;
                case LINK_WHY_OFF:
                        string_format(log_error, host_label "%s: route %s: OFF: not tried: "
                                                            "moonwater link %s on turns it on, where the "
                                                            "link port is open to the internet\n",
                                      name, route_name, route_name);
                        break;
                default:
                        string_format(log_error, host_label "%s: route %s: %s: nothing answered "
                                                            "at %s %s\n",
                                      name, route_name, link_why_tags[why < LINK_WHYS ? why : 1],
                                      (string_address)list, over);
                }
        }
}

/*      A route's words, for a status line: its name, and the relay's after a
        relay's. */
static fn link_route_text(p8 kind, const p8 address_to via, p8 address_to text, positive room)
{
        string_copy_bounded((string_address)text,
                            link_route_names[kind < LINK_ROUTES ? kind : 0], room);
        if (kind == LINK_ROUTE_RELAY && via && via[0])
        {
                string_append_bounded((string_address)text, " ", room);
                string_append_bounded((string_address)text, (string_address)via, room);
        }
}

/*      The status's lines of a machine not open now, from its route record:
        the route that last worked and when, and what the last attempt said
        of each route it tried or passed over. */
static fn link_route_status(const p8 address_to key)
{
        struct link_route address_to route = link_route_for(key, false);
        p32 now = link_route_clock();

        if (!route)
                return;
        if (route->via)
        {
                p8 when[32];
                p8 via[64];

                discovery_ago(route->worked, when);
                link_route_text(route->via, route->via_name, via, sizeof via);
                string_format(log, "      last linked via %s, %s\n", (string_address)via,
                              (string_address)when);
        }
        for (p8 kind = 1; kind < LINK_ROUTES; kind++)
        {
                p8 why = route->why[kind];

                if (!why || why == LINK_WHY_WORKED || why >= LINK_WHYS)
                        continue;
                if (why == LINK_WHY_BACKOFF || (route->fails[kind] && link_route_left(route, kind, now)))
                        string_format(log, "      route %s: %s (%p %s in a row), tried again in "
                                           "%p seconds\n",
                                      link_route_names[kind], link_why_tags[why],
                                      (positive)route->fails[kind],
                                      route->fails[kind] == 1 ? "failure" : "failures",
                                      (positive)link_route_left(route, kind, now));
                else if (route->fails[kind])
                        string_format(log, "      route %s: %s (%p %s in a row)\n",
                                      link_route_names[kind], link_why_tags[why],
                                      (positive)route->fails[kind],
                                      route->fails[kind] == 1 ? "failure" : "failures");
                else
                        string_format(log, "      route %s: %s\n", link_route_names[kind],
                                      link_why_tags[why]);
        }
}

/*      The place given with a code typed here, handed to the listener for
        the one wait (nearby.c, LINK_HINT_PATH), and taken back when the wait
        ends whatever ended it: never kept past the code. A hint of another
        wait's namespace is left as it is. */
static b32 link_hint_hand(string_address namespace, const p8 address_to address,
                          p16 port)
{
        struct link_hint_record hint;
        bipolar written;

        memory_zero(address_of hint, sizeof hint);
        string_copy_bounded(hint.namespace, namespace, sizeof hint.namespace);
        memory_copy(hint.address, (p8 address_to)address, 16);
        hint.port = port;
        written = link_file_replace(LINK_HINT_PATH, address_of hint, sizeof hint, false);
        return written < 0 ? (b32)written : 0;
}

static fn link_hint_drop(string_address namespace)
{
        struct link_hint_record hint;
        positive got = 0;

        if (link_read_private_records(LINK_HINT_PATH, (p8 address_to)address_of hint,
                                      sizeof hint, sizeof hint, address_of got) < 0 ||
            got != sizeof hint)
                return;
        hint.namespace[WATERLINK_NAMESPACE_MAX - 1] = 0;
        if (string_equals((string_address)hint.namespace, namespace))
                (void)system_remove_at(AT_FDCWD, LINK_HINT_PATH, 0);
}

/*      What a wait for a code typed here was given to look with besides the
        network: the address typed after the code, if one was. */
typedef struct
{
        p8 given;
        p8 address[16];
        p16 port;
} link_pair_place;

/*      The places the listener greeted for a group and heard nothing back
        from (nearby.c, link_silent), as its file says: none when no listener
        runs, since a clean stop takes the file away. */
static positive link_silent_load(struct link_silent address_to into)
{
        positive got = 0;

        if (link_read_private_records(LINK_SILENT_PATH, (p8 address_to)into,
                                      LINK_SILENT * sizeof(struct link_silent),
                                      sizeof(struct link_silent), address_of got) < 0)
                return 0;
        return got / sizeof(struct link_silent);
}

//      Whether the running listener has heard a machine since it started,
//      or has a session open with its key now.
static p8 link_peer_heard(const struct waterlink_peer address_to peer,
                          const link_state address_to state)
{
        for (positive at = 0; at < state->seen_count && at < LINK_PEERS_MAX; at++)
                if (crypto_same((p8 address_to)state->seen[at].key, (p8 address_to)peer->key, 32))
                        return true;
        for (positive at = 0; at < state->open_count && at < LINK_SESSIONS; at++)
                if (crypto_same((p8 address_to)state->open[at].key, (p8 address_to)peer->key, 32))
                        return true;
        return false;
}

/*      Whether a machine a group paired has been heard since the listener
        started, or has a session open now: a group that works. */
static p8 link_group_heard(p32 mark, const link_peers address_to peers,
                           const link_state address_to state)
{
        for (positive at = 0; at < peers->count; at++)
                if (peers->peer[at].group == mark && link_peer_heard(peers->peer + at, state))
                        return true;
        return false;
}

/*      GROUP-KEY: each place that announces a link listener here and has not
        answered the group's greeting in LINK_SILENT_AFTER seconds, a line
        each, with the fingerprint to hold against the other machine's. How
        many were said. */
static positive link_group_silent_say(string_address prefix, string_address namespace,
                                      p32 mark, string_address fingerprint,
                                      struct link_silent address_to silent, positive count)
{
        p64 now = link_boot_seconds();
        positive said = 0;

        for (positive at = 0; at < count; at++)
        {
                struct link_silent address_to place = silent + at;
                p8 text[64];

                if (place->mark != mark || place->greets < 2 ||
                    now < (p64)place->first + LINK_SILENT_AFTER)
                        continue;
                link_place_text(place->address, place->port, text);
                string_format(log, "%sGROUP-KEY: %s announces a link listener here and has not "
                                   "answered group %s's greeting in %p seconds: if it is in "
                                   "group %s, its key is another  next: compare key "
                                   "fingerprints, %s here and moonwater link there (a stick's "
                                   "is in the stamp line of the build it was written from)\n",
                              prefix, (string_address)text, namespace,
                              (positive)(now - place->first), namespace, fingerprint);
                said++;
        }
        return said;
}

/*
        The page: whether it is on and where, the key to give other machines,
        every peer with what it may do and when and where it was last heard,
        and what is open now. Everything here came out of this machine's own
        files; a place is digits the listener wrote.
*/
/*
        Whether the machine script joins a namespace with a secret on the
        line: "link group NAME" followed by a word that is not "allow" and
        not "-" (the secret on standard input, which is not in the script).
*/
static p8 link_script_names_secret(string_address script,
                                     string_address namespace)
{
        positive length = string_length(namespace);

        for (string_address at = script;
             at && (at = string_search(at, "link group ")) != null;
             at += 11)
        {
                string_address word = at + 11;

                word += string_span_of_set(word, " ");
                if (!host_starts(word, namespace) || word[length] != ' ')
                        continue;
                word += length;
                word += string_span_of_set(word, " ");
                //      allow is the word, and not the start of a secret that
                //      happens to begin with it.
                if (*word && *word != '\n' && *word != ';' && *word != '#' &&
                    !(string_has_prefix(word, "allow") &&
                      (!word[5] || string_first_of(" \n;#<", word[5]))) &&
                    !(*word == '-' && (!word[1] || string_first_of(" \n;#<", word[1]))))
                        return true;
        }
        return false;
}

static p8 link_has_route(void);

/*
        The listener's state, one of five, and what each is called and what
        answers it. The status line and link doctor's listener check both say
        these words, so the two never disagree about the one listener.
*/
enum
{
        LINK_LISTENER_ON,           // switched on, and running
        LINK_LISTENER_BY_HAND,      // running with no switch word: link serve
        LINK_LISTENER_STILL,        // switched off, still running
        LINK_LISTENER_NOT_RUNNING,  // switched on, and not running
        LINK_LISTENER_OFF,          // switched off, and not running
};

static const string_address link_listener_names[] = {
    "on, running", "on, running by hand", "off, still running",
    "on, not running", "off"};
static const string_address link_listener_next[] = {
    "moonwater link pair", "moonwater link on, to keep it across boots",
    "moonwater link off", "moonwater link on, which says why it did not start",
    "moonwater link on"};

static positive link_listener_state(bipolar owner, b32 on, b32 switched)
{
        if (owner > 0)
                return !switched ? LINK_LISTENER_BY_HAND
                       : on      ? LINK_LISTENER_ON
                                 : LINK_LISTENER_STILL;
        return on ? LINK_LISTENER_NOT_RUNNING : LINK_LISTENER_OFF;
}

static positive link_listener_status(bipolar owner)
{
        p8 word[16];

        host_read_word(LINK_SWITCH_PATH, word, sizeof word);
        return link_listener_state(owner, string_equals((string_address)word, "on"),
                                   word[0] != 0);
}

/*      The session the listener has open with this name, if one is open now:
        its entry, whose address is where it is heard from now. */
static link_open_entry address_to link_open_of(link_state address_to state,
                                               const p8 address_to key,
                                               string_address name)
{
        for (positive at = 0; at < state->open_count && at < LINK_SESSIONS; at++)
        {
                link_open_entry address_to open = state->open + at;

                if (key && crypto_same(open->key, (p8 address_to)key, 32))
                        return open;
        }
        for (positive at = 0; at < state->open_count && at < LINK_SESSIONS; at++)
        {
                link_open_entry address_to open = state->open + at;

                open->name[WATERLINK_NAME_MAX - 1] = 0;
                if (link_name_good((string_address)open->name) &&
                    string_equals((string_address)open->name, name))
                        return open;
        }
        return null;
}

/*      Whether any session the listener has open is one with a name a machine
        can have: such a session is a link up, whatever the machines file says. */
static b32 link_any_open(link_state address_to state)
{
        for (positive at = 0; at < state->open_count && at < LINK_SESSIONS; at++)
        {
                state->open[at].name[WATERLINK_NAME_MAX - 1] = 0;
                if (link_name_good((string_address)state->open[at].name))
                        return true;
        }
        return false;
}

/*      The listener's state file when the listener is running and the file is
        whole; false and zeroed otherwise. */
static p8 link_state_read(bipolar owner, link_state address_to state)
{
        positive state_length = 0;

        if (owner > 0 &&
            link_read_private_records(LINK_STATE_PATH, (p8 address_to)state,
                                      sizeof(address_to state),
                                      sizeof(address_to state),
                                      address_of state_length) >= 0 &&
            state_length == sizeof(address_to state))
                return true;
        memory_zero(state, sizeof(address_to state));
        return false;
}

static b32 link_status(void)
{
        struct waterlink_identity me;
        link_peers peers;
        link_groups groups;
        p32 marks[LINK_GROUPS_MAX] = {0};
        link_state state;
        bipolar owner = host_lock_owner(LINK_LOCK_PATH);
        p8 key[48];
        b32 routed = false;
        b32 asked = false;
        struct link_silent silent[LINK_SILENT];
        positive silent_count;
        p8 peers_read;
        link_subnets subnets;
        p8 subnets_read = false;

        //      A listener that is off, or older than this, left no state. One
        //      that was killed left its state behind, and it says nothing of
        //      sessions or peers heard now: a clean stop removes the file.
        (void)link_state_read(owner, address_of state);

        //      The first line is the listener, and the switch and the process
        //      are two things: its state is one of five, each with the command
        //      that answers it, and link doctor says the same words for it.
        {
                positive listener = link_listener_status(owner);

                string_format(log, "link %s, udp %p  next: %s\n",
                              link_listener_names[listener],
                              (positive)link_port(),
                              link_listener_next[listener]);
        }

        if (link_identity(address_of me, false) >= 0)
        {
                p8 own[WATERLINK_NAME_MAX];
                p8 hwid[LINK_HWID_BYTES];
                p8 hwid_hex[33];
                p8 allow_text[96];

                link_key_text(me.public, key);
                link_machine_name(own);
                link_grants_text(link_policy_load(), allow_text, sizeof allow_text);
                if (link_hardware_id(hwid))
                {
                        link_hwid_text(hwid, hwid_hex);
                        hwid_hex[16] = 0;
                        string_format(log, "  this machine  %s  %s  hwid %s  allow %s  next: moonwater link pair\n",
                                      (string_address)own, (string_address)key, (string_address)hwid_hex, (string_address)allow_text);
                }
                else
                        string_format(log, "  this machine  %s  %s  allow %s  next: moonwater link pair\n",
                                      (string_address)own, (string_address)key, (string_address)allow_text);
                crypto_forget(address_of me, sizeof me);
        }
        else
                string_format(log, "  this machine  no key yet  next: moonwater link on, "
                                   "which makes one\n");

        //      The groups: which, what members get, and whether the secret
        //      sits in the machine script, where /dev/spark shows it to any
        //      user on the machine.
        if (!link_groups_for_show(address_of groups))
                string_format(log, "  %s could not be read: %s  next: ls -l %s\n",
                              LINK_GROUPS_PATH, link_unread_why(), LINK_GROUPS_PATH);
        //      What the listener heard of the groups, and the machines, read
        //      before the groups are said: a group none of whose machines has
        //      been heard says which places did not answer it. The machines'
        //      own refusal is said below, as it was; nothing read in between
        //      takes its reason.
        silent_count = owner > 0 ? link_silent_load(silent) : 0;
        peers_read = link_peers_for_change(address_of peers);
        {
                p8 script[16384];
                bipolar script_length = file_slurp_regular_at(
                        AT_FDCWD, HOST_MACHINE_SCRIPT, script,
                        sizeof script - 1, 0);

                script[script_length > 0 ? script_length : 0] = 0;

                for (positive g = 0; g < groups.count; g++)
                {
                        struct waterlink_group_keys keys;
                        p8 grants[96];
                        p8 fingerprint[WATERLINK_GROUP_FINGERPRINT_TEXT];
                        p8 shown;

                        if (groups.record[g].flags & LINK_GROUP_ONCE)
                        {
                                p64 now = link_boot_seconds();
                                p64 left = link_group_spent(groups.record + g, now)
                                                   ? 0
                                                   : groups.record[g].expires - now;

                                //      A code is not a group: what it linked
                                //      is not said to be in one. A code that is
                                //      still there once it has run out is one
                                //      nothing has cleared: cancel clears it.
                                if (!(groups.record[g].flags & LINK_GROUP_DONE))
                                {
                                        if (left)
                                                string_format(log, "  a pairing code for %s is "
                                                                   "waiting, %p seconds left  "
                                                                   "next: moonwater link cancel\n",
                                                              (string_address)groups.record[g].namespace,
                                                              (positive)left);
                                        else
                                                string_format(log, "  a pairing code for %s ran out "
                                                                   "and was not cleared  next: "
                                                                   "moonwater link cancel\n",
                                                              (string_address)groups.record[g].namespace);
                                }
                                continue;
                        }
                        shown = link_script_names_secret(
                                (string_address)script,
                                groups.record[g].namespace);

                        waterlink_group_keys_from(address_of keys,
                                                  groups.record[g].key,
                                                  groups.record[g].namespace);
                        marks[g] = keys.mark;
                        crypto_forget(address_of keys, sizeof keys);
                        waterlink_group_fingerprint(groups.record[g].key, fingerprint);
                        link_grants_text(groups.record[g].may, grants,
                                         sizeof grants);
                        string_format(log, "  group %s: machines on this network "
                                           "link themselves, and may %s; key "
                                           "fingerprint %s  next: "
                                           "moonwater link group leave %s\n",
                                      (string_address)groups.record[g].namespace,
                                      (string_address)grants,
                                      (string_address)fingerprint,
                                      (string_address)groups.record[g].namespace);
                        //      A group that works says nothing of the places
                        //      that did not answer it: they are in other groups.
                        if (peers_read && !link_group_heard(marks[g], address_of peers,
                                                            address_of state))
                                (void)link_group_silent_say("    ",
                                                            groups.record[g].namespace,
                                                            marks[g], (string_address)fingerprint,
                                                            silent, silent_count);
                        if (shown)
                                string_format(log,
                                              "    the machine script holds "
                                              "its secret, which any user can "
                                              "read through /dev/spark: run "
                                              "moonwater link group %s - "
                                              "once, the secret on standard "
                                              "input, and keep only the name "
                                              "there\n",
                                              (string_address)groups.record[g].namespace);
                }
                crypto_forget(script, sizeof script);
        }

        //      A file that is there and cannot be read is not an empty list:
        //      nobody linked is said only of one that is empty, and of none
        //      that has a session open, which is a link up under whatever
        //      name it has (the open section below says which).
        if (!peers_read)
                string_format(log, "  %s could not be read: %s  next: ls -l %s\n",
                              LINK_PEERS_PATH, link_unread_why(), LINK_PEERS_PATH);
        else if (!peers.count && !link_any_open(address_of state))
                string_format(log, "  nobody linked yet  next: moonwater link pair, "
                                   "and on the other machine moonwater link NAME CODE\n");

        for (positive at = 0; at < peers.count; at++)
        {
                struct waterlink_peer address_to peer = peers.peer + at;
                p8 grants[96];
                p8 place[64];
                p8 short_key[12];
                link_seen_entry address_to seen = null;
                link_open_entry address_to open_now = null;
                b32 other = false;

                link_key_text(peer->key, key);
                memory_copy(short_key, key, 8);
                short_key[8] = 0;
                link_grants_text(peer->may, grants, sizeof grants);

                {
                        string_address how = "";
                        p8 in_group[48];

                        for (positive g = 0; peer->group && g < groups.count; g++)
                                if (marks[g] == peer->group)
                                {
                                        string_copy_bounded((string_address)in_group,
                                                            ", in group ",
                                                            sizeof in_group);
                                        string_append_bounded((string_address)in_group,
                                                              groups.record[g].namespace,
                                                              sizeof in_group);
                                        how = (string_address)in_group;
                                }
                        string_format(log, "  %s  %s...  may %s%s%s\n",
                                      (string_address)peer->name,
                                      (string_address)short_key,
                                      (string_address)grants, how,
                                      peer->flags & WATERLINK_PEER_OFF ? (string_address) ", off" : (string_address) "");
                }

                //      The listener's word on where it was last heard, over
                //      the address it was paired with. Another key heard at that
                //      address is a machine that is not this one any more.
                for (positive s_at = 0; s_at < state.seen_count &&
                                        s_at < LINK_PEERS_MAX;
                     s_at++)
                {
                        if (crypto_same(state.seen[s_at].key, peer->key, 32))
                                seen = state.seen + s_at;
                        else if (peer->port &&
                                 link_place_same(state.seen[s_at].address,
                                                 state.seen[s_at].port,
                                                 peer->address, peer->port))
                                other = true;
                }

                //      Each line says how it was known: a session open now, a
                //      greeting heard since boot, or nothing heard, and why.
                open_now = link_open_of(address_of state, peer->key, (string_address)peer->name);
                if (peer->flags & WATERLINK_PEER_OFF)
                        string_format(log, "      switched off  next: moonwater link on %s\n",
                                      (string_address)peer->name);
                else if (open_now)
                {
                        p8 via[64];

                        link_place_text(open_now->address, open_now->port, place);
                        link_route_text(open_now->route ? open_now->route : LINK_ROUTE_DIRECT,
                                        open_now->via, via, sizeof via);
                        open_now->carrier[sizeof open_now->carrier - 1] = 0;
                        if (!memory_compare(open_now->carrier, "tcp", 3))
                                string_append_bounded((string_address)via, " over tcp", sizeof via);
                        string_format(log, "      open now  \xe2\x86\x91%p \xe2\x86\x93%p pkts  rtt %p.%p ms  from %s via %s  next: "
                                           "moonwater link %s%s%s\n",
                                      (positive)open_now->tx_packets,
                                      (positive)open_now->rx_packets,
                                      (positive)(open_now->rtt / 1000),
                                      (positive)(open_now->rtt % 1000 / 100),
                                      (string_address)place, (string_address)via,
                                      !peer->may ? "allow " : "",
                                      (string_address)peer->name,
                                      !peer->may ? " run" : "");
                }
                else if (seen)
                {
                        p8 when[32];

                        discovery_ago(seen->seen, when);
                        link_place_text(seen->address, seen->port, place);
                        string_format(log, "      heard %s from %s  next: "
                                           "moonwater link %s%s%s\n",
                                      (string_address)when,
                                      (string_address)place,
                                      !peer->may ? "allow " : "",
                                      (string_address)peer->name,
                                      !peer->may ? " run" : "");
                        if (seen->changed)
                        {
                                p8 moved_when[32];
                                p8 was[64];

                                discovery_ago(seen->changed, moved_when);
                                link_place_text(seen->was, seen->was_port, was);
                                string_format(log, "      address changed %s, was %s\n",
                                              (string_address)moved_when,
                                              (string_address)was);
                        }
                }
                else if (owner <= 0)
                        string_format(log, "      not heard: the listener is not running  "
                                           "next: moonwater link on\n");
                else if (other)
                {
                        link_place_text(peer->address, peer->port, place);
                        string_format(log, "      its key does not match: %s answers with "
                                           "another key  next: moonwater link remove %s, "
                                           "then moonwater link pair\n",
                                      (string_address)place,
                                      (string_address)peer->name);
                }
                else if (peer->port)
                {
                        if (!asked)
                        {
                                routed = link_has_route() != 0;
                                asked = true;
                        }
                        link_place_text(peer->address, peer->port, place);
                        if (routed && !subnets_read)
                        {
                                link_subnets_read(address_of subnets);
                                subnets_read = true;
                        }
                        //      Off every subnet here, a group's machine is
                        //      greeted by nothing: multicast does not get there.
                        if (routed && link_subnet_reach(address_of subnets, peer->address) !=
                                              LINK_REACH_NEAR)
                                string_format(log, "      not heard since boot, last address "
                                                   "%s, %s (NET-SUBNET: multicast %s reach it, "
                                                   "and a code's sweep does not; a session "
                                                   "goes to the address)  next: moonwater "
                                                   "link doctor\n",
                                              (string_address)place,
                                              link_subnet_reach(address_of subnets, peer->address) ==
                                                              LINK_REACH_FAR
                                                  ? (string_address) "on no subnet of this machine's"
                                                  : (string_address) "outside the /24 around this machine's address",
                                              link_subnet_reach(address_of subnets, peer->address) ==
                                                              LINK_REACH_FAR
                                                  ? (string_address) "does not"
                                                  : (string_address) "may not");
                        else if (routed)
                                string_format(log, "      not heard since boot, last address "
                                                   "%s  next: moonwater link doctor\n",
                                              (string_address)place);
                        else
                                string_format(log, "      no route to a network, last address "
                                                   "%s  next: join a network (moonwater wifi, "
                                                   "or the cable), then moonwater link doctor\n",
                                              (string_address)place);
                }
                else
                        string_format(log, "      never answered: no address to ask it at  "
                                           "next: moonwater link add %s KEY HOST[:PORT]\n",
                                      (string_address)peer->name);
                if (!open_now && !(peer->flags & WATERLINK_PEER_OFF))
                        link_route_status(peer->key);
        }

        positive shown = 0;

        for (positive at = 0; at < state.open_count && at < LINK_SESSIONS; at++)
        {
                link_open_entry address_to open = state.open + at;
                p8 place[64];

                open->name[WATERLINK_NAME_MAX - 1] = 0;
                if (!link_name_good((string_address)open->name))
                        continue;
                p8 via[64];

                link_place_text(open->address, open->port, place);
                link_route_text(open->route ? open->route : LINK_ROUTE_DIRECT, open->via, via,
                                sizeof via);
                open->carrier[sizeof open->carrier - 1] = 0;
                if (!memory_compare(open->carrier, "tcp", 3))
                        string_append_bounded((string_address)via, " over tcp", sizeof via);
                if (!shown++)
                        string_format(log, "  open\n");
                string_format(log, "    %s  %s  %ps  \xe2\x86\x91%p \xe2\x86\x93%p pkts  rtt %p.%p ms  from %s via %s\n",
                              (string_address)open->name,
                              link_kind_names[open->kind < array_count(link_kind_names)
                                                      ? open->kind
                                                      : 0],
                              (positive)open->seconds,
                              (positive)open->tx_packets,
                              (positive)open->rx_packets,
                              (positive)(open->rtt / 1000),
                              (positive)(open->rtt % 1000 / 100),
                              (string_address)place, (string_address)via);
        }

        crypto_forget(address_of groups, sizeof groups);
        string_format(log, "\n");
        host_rows_write(log, "link");
        return 0;
}

static b32 link_key_verb(void)
{
        struct waterlink_identity me;
        p8 key[48];
        bipolar got = link_identity(address_of me, true);

        if (got == -EPERM)
                return host_refuse("%s is not a private key: it must be a "
                                   "32-byte file only root can read\n",
                                   LINK_KEY_PATH);
        return_if(got < 0, host_fail(LINK_KEY_PATH, got));

        link_key_text(me.public, key);
        crypto_forget(address_of me, sizeof me);
        host_say(log, "%s\n", (string_address)key);
        return 0;
}

//      The refusal of a word no machine or group may be called, which says
//      what it was asked to be: a name, or a group name.
#define link_refuse_name(name, what)                                           \
        host_refuse("%s is not a %s: letters, digits, . - _, up to 31, and "   \
                    "not one of the words link uses\n",                        \
                    (name), (what))

/*      A machine blocked by its key (keys waterlink block, below): the peers
        file's next flag after WATERLINK_PEER_INPUT_SET (waterlink.c), set
        with WATERLINK_PEER_BLOCKED, which is what every reader of the file
        refuses a machine by. BLOCKED alone is also what denying a machine
        every grant sets, and an allow of one clears it; this says the block
        was the person's own and an allow leaves it, until keys waterlink
        unblock. A file written before it has the bit clear in every record,
        so it reads as it did, and a reader that does not know the bit still
        refuses the machine by BLOCKED: there is nothing to migrate. */
#define LINK_PEER_KEY_BLOCKED 0x0010u

/*      Under the peers lock. where is the address it is reached at, looked
        up before the lock was taken -- a name is a wait of seconds on a
        resolver, and every other writer of the file waits behind it -- or
        null for none. */
static b32 link_add_locked(string_address name, string_address text,
                          struct waterlink_peer address_to where)
{
        link_peers peers;
        struct waterlink_peer peer;
        struct waterlink_peer address_to found;
        struct waterlink_peer address_to keyed;
        struct waterlink_identity me;

        if (!link_name_good(name))
                return link_refuse_name(name, "name");

        memory_zero(address_of peer, sizeof peer);
        if (!link_key_parse(text, peer.key))
                return host_refuse("%s is not a link key: 44 characters of "
                                   "base64, as moonwater link key prints\n",
                                   text);

        {
                p8 scalar[32] = {1};
                p8 shared[32];
                p8 valid = crypto_x25519(shared, scalar, peer.key);

                crypto_forget(scalar, sizeof scalar);
                crypto_forget(shared, sizeof shared);
                if (!valid)
                        return host_refuse("%s is not a usable link key\n",
                                           text);
        }

        p8 own = link_identity(address_of me, false) >= 0 &&
                   crypto_same(me.public, peer.key, 32);

        crypto_forget(address_of me, sizeof me);
        if (own)
                return host_refuse("that is this machine's own key\n");

        if (where)
        {
                memory_copy(peer.address, where->address, sizeof peer.address);
                peer.port = where->port;
        }

        string_copy_bounded(peer.name, name, sizeof peer.name);
        peer.may = WATERLINK_MAY_DEFAULT;
        //      The name is the person's, whatever the machine calls itself: it
        //      is what they type to reach it, and a rename on the far side does
        //      not take it from them (link_peer_follow).
        peer.flags = WATERLINK_PEER_LABELLED;

        if (!link_peers_for_change(address_of peers))
                return host_refuse("%s could not be read: %s\n",
                                   LINK_PEERS_PATH, link_unread_why());
        found = link_peer_named(address_of peers, name);
        keyed = link_peer_keyed(address_of peers, peer.key);
        //      The name is one machine's and the key another's: replacing the
        //      first would leave the key twice, and the listener goes by the
        //      first it finds.
        if (found && keyed && found != keyed)
                return host_refuse("that key is already linked as %s: moonwater "
                                   "link remove it first\n",
                                   (string_address)keyed->name);
        if (!found)
                found = keyed;

        if (found)
        {
                //      Added again: the grants stay with the key they were
                //      given to, and nowhere else, and so does the address
                //      when none is given.
                if (crypto_same(found->key, peer.key, 32))
                {
                        //      The group that paired it and the last greeting
                        //      heard from it stay too: without them the machine
                        //      is no longer a member, and a leave forget does not
                        //      take it, and an old greeting would be heard again.
                        peer.may = found->may;
                        peer.group = found->group;
                        peer.seen = found->seen;
                        peer.flags |= found->flags & (WATERLINK_PEER_SHUT | LINK_PEER_KEY_BLOCKED);
                        if (!where)
                        {
                                memory_copy(peer.address, found->address,
                                            sizeof peer.address);
                                peer.port = found->port;
                        }
                }
                *found = peer;
        }
        else
        {
                if (peers.count >= LINK_PEERS_MAX)
                        return host_refuse("this machine is linked with 64 "
                                           "machines already\n");
                peers.peer[peers.count++] = peer;
        }

        if (link_peers_save(address_of peers) < 0)
                return host_refuse("%s could not be written\n", LINK_PEERS_PATH);

        {
                p8 grants[96];

                link_grants_text(peer.may, grants, sizeof grants);
                host_say(log, host_label "added %s; it may %s\n", name,
                         (string_address)grants);
        }
        return 0;
}

static b32 link_remove_locked(string_address name)
{
        link_peers peers;
        struct waterlink_peer address_to found;

        if (!link_peers_for_change(address_of peers))
                return host_refuse("%s could not be read: %s\n",
                                   LINK_PEERS_PATH, link_unread_why());
        found = link_peer_named(address_of peers, name);
        if (!found)
                return host_refuse("no machine is called %s\n", name);

        *found = peers.peer[--peers.count];
        if (link_peers_save(address_of peers) < 0)
                return host_refuse("%s could not be written\n", LINK_PEERS_PATH);

        host_say(log, host_label "removed %s\n", name);
        return 0;
}

/*
        A machine switched off or on by its person: off keeps it as it is (its
        key, its grants, its group, its places) and no link opens to it or from
        it (WATERLINK_PEER_OFF); what it has open now ends at the listener's
        next look at the peers, as a removed machine's does. On is the link it
        was, with nothing to pair or allow again.
*/
static b32 link_peer_switch_locked(string_address name, p8 on)
{
        link_peers peers;
        struct waterlink_peer address_to found;

        if (!link_peers_for_change(address_of peers))
                return host_refuse("%s could not be read: %s\n",
                                   LINK_PEERS_PATH, link_unread_why());
        found = link_peer_named(address_of peers, name);
        if (!found)
                return host_refuse("no machine is called %s\n", name);
        if (on == !(found->flags & WATERLINK_PEER_OFF))
        {
                host_say(log, host_label "%s is %s already\n", name, on ? "on" : "off");
                return 0;
        }
        if (on)
                found->flags &= (unsigned short)~WATERLINK_PEER_OFF;
        else
                found->flags |= WATERLINK_PEER_OFF;
        if (link_peers_save(address_of peers) < 0)
                return host_refuse("%s could not be written\n", LINK_PEERS_PATH);
        if (on)
                host_say(log, host_label "%s is on\n", name);
        else
                host_say(log, host_label "%s is off, and kept with its grants: moonwater link on %s\n", name, name);
        return 0;
}

static b32 link_purge_locked(void)
{
        link_peers peers;
        link_state state;
        positive kept = 0, removed = 0;
        bipolar owner = host_lock_owner(LINK_LOCK_PATH);

        if (!link_state_read(owner, address_of state))
                return host_refuse("the listener is not running; start it first with moonwater link on\n");
        if (!link_peers_for_change(address_of peers))
                return host_refuse("%s could not be read: %s\n",
                                   LINK_PEERS_PATH, link_unread_why());

        for (positive at = 0; at < peers.count; at++)
        {
                struct waterlink_peer address_to peer = peers.peer + at;

                peer->name[WATERLINK_NAME_MAX - 1] = 0;
                if ((peer->flags & WATERLINK_PEER_SHUT) ||
                    link_open_of(address_of state, peer->key, (string_address)peer->name) != null)
                        peers.peer[kept++] = *peer;
                else
                        removed++;
        }
        peers.count = kept;
        if (removed && link_peers_save(address_of peers) < 0)
                return host_refuse("%s could not be written\n", LINK_PEERS_PATH);

        if (!removed)
                host_say(log, host_label "nothing to purge\n");
        else
                host_say(log, host_label "purged %p unconnected machine%s\n",
                         removed, removed == 1 ? "" : "s");
        return 0;
}

static p8 link_grants_parse(string_address address_to words, positive count,
                            p32 address_to mask, string_address address_to bad)
{
        p32 may = 0;

        for (positive at = 0; at < count; at++)
        {
                p32 bit = link_grant_bit(words[at]);

                if (!bit)
                {
                        if (bad)
                                address_to bad = words[at];
                        return false;
                }
                may |= bit;
        }
        address_to mask = may;
        return true;
}

static b32 link_grant_locked(string_address name, p8 allow,
                             string_address address_to words, positive count)
{
        link_peers peers;
        struct waterlink_peer address_to found;
        p8 grants[96];
        p32 change = 0;
        string_address bad = null;

        if (!link_peers_for_change(address_of peers))
                return host_refuse("%s could not be read: %s\n",
                                   LINK_PEERS_PATH, link_unread_why());
        found = link_peer_named(address_of peers, name);
        if (!found)
                return host_refuse("no machine is called %s\n", name);

        if (!link_grants_parse(words, count, address_of change, address_of bad))
                return host_refuse("%s is not a grant: shell run files "
                                   "log input screen mic speakers\n",
                                   bad);
        if (allow)
                found->may |= change;
        else
                found->may &= ~change;
        found->flags |= WATERLINK_PEER_INPUT_SET;
        if (change & WATERLINK_MAY_AI)
                found->flags |= WATERLINK_PEER_AI_SET;
        if (!allow && !found->may)
                found->flags |= WATERLINK_PEER_BLOCKED;
        //      A block by its key stays: an allow is a grant, not an unblock.
        else if (allow && found->may && !(found->flags & LINK_PEER_KEY_BLOCKED))
                found->flags &= (unsigned short)~WATERLINK_PEER_BLOCKED;
        link_hwid_set_block(found->key, (found->flags & WATERLINK_PEER_BLOCKED) != 0);

        if (link_peers_save(address_of peers) < 0)
                return host_refuse("%s could not be written\n", LINK_PEERS_PATH);

        link_grants_text(found->may, grants, sizeof grants);
        host_say(log, host_label "%s may %s\n", name,
                 (string_address)grants);
        return 0;
}

/*
        `moonwater link serve` in a session of its own, which is how both
        `link on` and the machine process start the listener. From a command,
        detached from whoever asked: nothing open but /dev/null, and not this
        process's child, so a terminal closing takes nothing with it. The
        machine process keeps its own child and restarts it if it dies.
*/
static fn link_serve_start(p8 detached, bipolar ready)
{
        p8 digits[12];
        string_address words[] = {"moonwater", "link", "serve", (string_address)digits, null};
        string_address plain[] = {"moonwater", "link", "serve", null};

        if (ready >= 0)
                digits[positive_into_string(digits, (positive)ready)] = end;
        if (detached ? !host_detach((p32)(ready >= 0 ? ready : descriptors_none), descriptors_none)
                     : system_fork() != 0)
                return;
        if (!detached)
        {
                (void)system_call(syscall(setsid));
                (void)descriptors_close_except(3, descriptors_none, descriptors_none);
        }
        //      The listener carries what the one that started it ignored no further.
        (void)system_signal_install(13, 0, 0, 0, null);
        (void)shell_exec_file((string_address)LINK_EXECUTABLE,
                              ready >= 0 ? words : plain, ready >= 0 ? 4 : 3,
                              file_environment_all());
        system_call_1(syscall(exit), 127);
}

/*
        The listener's lock lasts as long as the listener, and the lock names
        its holder. `link off` waits on that pid's pidfd, which wakes at the
        holder's exit (its locks go before the exit is told), and reads the
        lock again. A holder that cannot be opened as a pidfd is waited for a
        turn at a time, as before. Three seconds, then refused.
*/
static p8 link_wait_stopped(void)
{
        p64 until = system_clock_ns(HOST_CLOCK_BOOTTIME) + 3000000000ull;

        for (;;)
        {
                b32 owner = host_lock_owner(LINK_LOCK_PATH);
                p64 now = system_clock_ns(HOST_CLOCK_BOOTTIME);
                bipolar pid;
                timespec limit;

                if (owner <= 0)
                        return true;
                if (now >= until)
                        return false;
                pid = link_child_watch((positive)owner);
                if (pid < 0)
                {
                        host_pause(50000000);
                        continue;
                }
                limit.tv_sec = (p64)(until - now) / 1000000000ull;
                limit.tv_nsec = (p64)(until - now) % 1000000000ull;
                (void)link_wait_readable(pid, address_of limit);
                system_close(pid);
        }
}

/*
        The listener writes one byte to the pipe `link on` gave it once its
        lock is held and its port is open, and closes the pipe. A pipe that
        ends without the byte is a listener that did not start. Three seconds,
        then the same question as before: is the lock held by someone?
*/
static p8 link_wait_started(bipolar ready)
{
        timespec limit = {3, 0};
        p8 byte;

        if (link_wait_readable(ready, address_of limit) > 0 &&
            system_read_retry((positive)ready, address_of byte, 1) == 1)
                return true;
        return host_lock_owner(LINK_LOCK_PATH) > 0;
}

static b32 link_switch(p8 on, p8 say)
{
        struct waterlink_identity me;
        p8 key[48];

        //      Switched on, the word is written only once the listener has a
        //      key to run with: without one a refused `link on` left the switch
        //      on, and the machine process retried a listener that could never
        //      start, at every backoff, for as long as the key stayed unreadable.
        if (on)
        {
                if (link_identity(address_of me, true) < 0)
                        return host_refuse("%s cannot be read or made\n", LINK_KEY_PATH);
                link_key_text(me.public, key);
                crypto_forget(address_of me, sizeof me);
        }

        if (radio_write_word(LINK_SWITCH_PATH, on ? "on" : "off") < 0)
                return host_refuse("%s could not be written\n",
                                   LINK_SWITCH_PATH);

        if (!on)
        {
                (void)host_lock_signal(LINK_LOCK_PATH, 15);
                if (!link_wait_stopped())
                        return host_refuse("the listener did not stop\n");
                if (say)
                {
                        host_say(log, host_label "link off; sessions closed\n");
                }
                return 0;
        }

        if (host_lock_owner(LINK_LOCK_PATH) <= 0)
        {
                b32 ends[2];
                p8 started;
                bipolar piped = system_pipe(ends, 0);

                //      A pipe that cannot be made is the command's failure,
                //      not a listener that could not take the port: the
                //      refusal below is for the second.
                return_if(piped < 0, host_fail("link on", piped));
                link_serve_start(true, (bipolar)ends[1]);
                system_close((bipolar)ends[1]);
                started = link_wait_started((bipolar)ends[0]);
                system_close((bipolar)ends[0]);
                if (!started)
                        return host_refuse("the listener did not start: is udp %p "
                                           "taken?\n", (positive)link_port());
        }

        // The key's text was made above, before the identity was forgotten: made again here it was the
        // forgotten one, 32 zeros, and link on said this machine is AAAA...A=.
        if (say)
        {
                host_say(log, host_label "link on, udp %p; this machine is %s\n",
                         (positive)link_port(), (string_address)key);
        }
        return 0;
}

//      Whether the switch says on: the machine process starts the listener
//      from it, and a person's `link on` or Settings switch is what sets it.
static p8 link_switch_is_on(void)
{
        p8 word[16];

        host_read_word(LINK_SWITCH_PATH, word, sizeof word);
        return string_equals((string_address)word, "on");
}

static struct link_group_record address_to link_group_append(
    link_groups address_to groups, string_address namespace)
{
        struct link_group_record address_to record =
                groups->record + groups->count++;

        memory_zero(record, sizeof(address_to record));
        string_copy_bounded(record->namespace, namespace,
                            sizeof record->namespace);
        return record;
}

/*
        group NAMESPACE [SECRET|-] [allow GRANT...]

        "-" reads the secret from standard input, which keeps it out of argv
        and of the shell's history: one line, or a no-echo prompt at a
        terminal. A machine script that joins every boot reads it from a
        file, group NAME - < /root/secret. Given on the line it still works,
        and the tight tier refuses it.

        With a secret, this machine is in the group from now on and across
        boots, install and wipe; the secret itself is never kept, only what
        PBKDF2 makes of it. Without one, the group already joined is joined
        again, or a new group gets a secret of 160 random bits, printed once
        for the other machines. A secret that derives another key than the
        group has here is a change of its key, asked twice at the terminal
        first (link_key_gate_check above), and refused where there is none.
        Members get the grants named here, and none when none are. A grant
        the group stops giving is taken from the machines it paired, at
        once: what a member got from the group it does not keep after the
        group no longer gives it. A grant the group starts giving is not
        handed to the machines already paired, which are each given more by
        name, as before. A join does not switch the listener on: `link on`
        does, and says the listener is off when it is.
*/
static const char link_base32[] = "abcdefghijklmnopqrstuvwxyz234567";
#define LINK_SECRET_LEAST 8

static p8 link_group_name_good(string_address name);
static struct link_group_record address_to link_group_named(
    link_groups address_to groups, string_address namespace);
static fn link_group_fingerprint_say(string_address namespace, const p8 address_to key);
static fn link_group_replaced_say(string_address namespace, const p8 address_to key,
                                  string_address was);

/*
        A GROUP'S KEY CHANGED BY HAND

        A key given for a group this machine is in already (link group add,
        or link group NAME SECRET), and another key than the one it has, is a
        change of the group's key: the machines that have the old key stop
        seeing this one, the group's grants are kept for the new key alone,
        and the old key is gone from here, so nothing this command does
        brings it back. On 2026-11-30 a Mac's group took a stick's key that
        way with one line said after it, and the old key's machines fell
        silent. So a change is asked first: a banner of !, then `join anyway`
        typed twice at the controlling terminal (/dev/tty: standard input may
        be the key), both within LINK_KEY_GATE_SECONDS of the banner by the
        boot clock, which no change of the wall clock stretches. Anything else
        typed, an empty line, the end of input, the time run out, a terminal
        this command is not in the foreground of, or none at all, refuses and
        changes nothing, with the banner said to standard error when there is
        no terminal to ask at: a script never changes a key, and one that
        meets a change (build.sh adds a key only for a group it has just made)
        fails loudly. The same key again, and a group this machine is not in,
        are no change and are not asked. What was asked about is held against
        the groups file again under the peers lock, so a key that changed
        while the person read the banner is not replaced unseen.

        link_key_gate_step is the asking with no terminal in it, which
        test/link_key_gate.c drives; link_key_gate_ask is the terminal's half.
*/
#define LINK_KEY_GATE_SECONDS 120
#define LINK_KEY_GATE_PHRASE "join anyway"
#define LINK_KEY_GATE_LINE 64
#if defined(MACOS)
#define LINK_TERMINAL_GROUP 0x40047477u // TIOCGPGRP, _IOR('t', 119, int)
#else
#define LINK_TERMINAL_GROUP 0x540Fu // TIOCGPGRP
#endif

enum
{
        LINK_KEY_GATE_NONE,      // nothing asked, or the asking ended refused
        LINK_KEY_GATE_FIRST,     // the banner said, the first answer awaited
        LINK_KEY_GATE_SECOND,    // the first answer right, the second awaited
        LINK_KEY_GATE_CONFIRMED, // both right and in time: the key may change
};

typedef struct
{
        p8 state;
        p64 until; // the boot second the asking is void at
} link_key_gate;

//      Whether a key given for a group is a change of its key: the group is
//      here (had is the key it has, null when it is not) and the two keys'
//      fingerprints, or the two keys, are not one.
static p8 link_key_gate_needed(const p8 address_to had, const p8 address_to key)
{
        p8 was[WATERLINK_GROUP_FINGERPRINT_TEXT];
        p8 now[WATERLINK_GROUP_FINGERPRINT_TEXT];

        if (!had)
                return false;
        waterlink_group_fingerprint(had, was);
        waterlink_group_fingerprint(key, now);
        return !string_equals((string_address)was, (string_address)now) ||
               !crypto_same(had, key, 32);
}

//      The banner said at now: the first answer is awaited, for seconds.
static fn link_key_gate_open(link_key_gate address_to gate, p64 now, p64 seconds)
{
        gate->state = LINK_KEY_GATE_FIRST;
        gate->until = now + seconds;
}

/*      One answer: typed is the line (null for the end of input, an error or
        no terminal) and now the boot second it came. The gate's next state,
        and true when it is CONFIRMED, the one state the key changes in. A
        wrong answer at either step, an empty line, no answer and one that
        came at or after until all end the asking at NONE; from NONE and
        CONFIRMED nothing moves, and only a new banner asks again. */
static p8 link_key_gate_step_phrase(link_key_gate address_to gate, string_address typed, p64 now,
                                    string_address phrase)
{
        if (gate->state != LINK_KEY_GATE_FIRST && gate->state != LINK_KEY_GATE_SECOND)
                return gate->state == LINK_KEY_GATE_CONFIRMED;
        if (!typed || now >= gate->until || !string_equals(typed, phrase))
        {
                gate->state = LINK_KEY_GATE_NONE;
                return false;
        }
        gate->state = gate->state == LINK_KEY_GATE_FIRST ? LINK_KEY_GATE_SECOND
                                                         : LINK_KEY_GATE_CONFIRMED;
        return gate->state == LINK_KEY_GATE_CONFIRMED;
}

//      A group's key changed: the phrase is join anyway. A key forgotten
//      (keys waterlink remove, below) asks the same way for its own words.
static p8 link_key_gate_step(link_key_gate address_to gate, string_address typed, p64 now)
{
        return link_key_gate_step_phrase(gate, typed, now, LINK_KEY_GATE_PHRASE);
}

/*      The time to answer in: LINK_KEY_GATE_SECONDS, or less when the
        environment says so, which is how test/link_key_gate.py sees it run
        out. A longer one is never taken. */
static p64 link_key_gate_seconds(void)
{
        bipolar seconds = link_decimal(
            file_environment((string_address) "WATERLINK_KEY_GATE_SECONDS"));

        return seconds > 0 && seconds < LINK_KEY_GATE_SECONDS ? (p64)seconds
                                                              : LINK_KEY_GATE_SECONDS;
}

static bipolar link_key_gate_tty = -1;

//      To the terminal asked at, as a writer: a zero length is a string to its end.
static fn link_key_gate_write(address_any data, positive length)
{
        if (link_key_gate_tty >= 0)
                (void)system_write_all((positive)link_key_gate_tty, data,
                                       length ? length : string_length((string_address)data));
}

//      The banner, to a writer: the terminal, or standard error with no terminal.
static fn link_key_gate_banner(writer write, string_address namespace,
                               string_address was, string_address now)
{
        static const char bar[] = "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!"
                                  "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n";

        string_format(write, "\n%s%s", (string_address)bar, (string_address)bar);
        string_format(write, "!!\n!!  WARNING: THE KEY OF GROUP %s IS CHANGING\n!!\n", namespace);
        string_format(write, "!!  the key this machine has now:  fingerprint %s\n"
                             "!!  the key given here:            fingerprint %s\n!!\n",
                      was, now);
        string_format(write, "!!  IF IT CHANGES:\n"
                             "!!  - MACHINES THAT HAVE THE OLD KEY (%s) STOP SEEING THIS\n"
                             "!!    MACHINE in group %s, and it stops seeing them\n"
                             "!!  - THE GROUP'S GRANTS ARE KEPT ONLY FOR THE NEW KEY (%s)\n"
                             "!!  - NOTHING CAN BE UNDONE BY THIS COMMAND: the old key is\n"
                             "!!    not kept here, and only a copy of it, added again, and\n"
                             "!!    confirmed again, brings it back\n!!\n",
                      was, namespace, now);
        string_format(write, "!!  Compare the fingerprint on the group's other machines first\n"
                             "!!  (moonwater link there says each group's).\n!!\n");
        string_format(write, "%s%s\n", (string_address)bar, (string_address)bar);
}

//      Whether this command's process group is the terminal's foreground
//      one: a person typing there is typing to it.
static p8 link_key_gate_foreground(bipolar tty)
{
        b32 group = -1;

        return system_control(tty, LINK_TERMINAL_GROUP, address_of group) >= 0 &&
               group > 0 && (bipolar)group == system_call_1(syscall(getpgid), 0);
}

#if defined(MACOS)
/*      Darwin's poll takes no device ("does not support devices", its man
        page says): /dev/tty came back ready at once and the read after it
        waited past the time with no end. select takes one, by its libSystem
        symbol as lib.util.c binds poll's; its sets are 32 words of bits
        (FD_SETSIZE 1024) and its limit Darwin's timeval. */
extern b32 link_key_gate_select(b32 count, address_any read, address_any write,
                                address_any error, address_any limit) __asm__("_select");
#endif

//      Whether the terminal has something to read within nanoseconds: the
//      count ready, or the negative errno.
static bipolar link_key_gate_wait(bipolar tty, p64 nanoseconds)
{
#if defined(MACOS)
        p32 set[32];
        struct
        {
                b64 seconds;
                b32 microseconds;
                b32 unused;
        } limit = {(b64)(nanoseconds / 1000000000ull),
                   (b32)(nanoseconds % 1000000000ull / 1000), 0};
        b32 ready;

        if (tty < 0 || tty >= 1024)
                return -EBADF;
        memory_zero(set, sizeof set);
        set[tty / 32] |= (p32)1 << (tty % 32);
        ready = link_key_gate_select((b32)tty + 1, set, null, null, address_of limit);
        return ready < 0 ? -(bipolar)*system_poll_error() : (bipolar)ready;
#else
        system_poll_descriptor watch = {(b32)tty, SYSTEM_POLL_READ, 0};
        timespec limit = {nanoseconds / 1000000000ull, nanoseconds % 1000000000ull};

        return system_poll_wait(address_of watch, 1, address_of limit, null);
#endif
}

/*      A line typed at the terminal before until (a boot second): its length,
        -1 at the end of input or an error, -2 when the time ran out first. A
        line longer than the room is read to its end and kept as no answer
        that matches (an empty one). */
static bipolar link_key_gate_line(bipolar tty, p8 address_to into, positive room,
                                  p64 until)
{
        p64 end_ns = until * 1000000000ull;
        positive used = 0;
        p8 over = false;

        for (;;)
        {
                p64 now = system_clock_ns(CLOCK_BOOTTIME);
                bipolar ready;
                bipolar got;
                p8 byte;

                if (now >= end_ns)
                        return -2;
                ready = link_key_gate_wait(tty, end_ns - now);
                if (ready == -EINTR || ready == 0)
                        continue;
                if (ready < 0)
                        return -1;
                got = system_read_once((positive)tty, address_of byte, 1);
                if (got == -EINTR)
                        continue;
                if (got <= 0)
                        return -1;
                if (byte == '\n' || byte == '\r')
                        break;
                if (used + 1 < room)
                        into[used++] = byte;
                else
                        over = true;
        }
        if (over)
                used = 0;
        into[used] = 0;
        return (bipolar)used;
}

/*
        A change of a group's key asked of the person at the terminal: 0 when
        `join anyway` was typed twice in time, else the refusal said and
        nothing changed. had is the key the group has here, key the one given.
*/
static b32 link_key_gate_ask(string_address namespace, const p8 address_to had,
                             const p8 address_to key)
{
        p8 was[WATERLINK_GROUP_FINGERPRINT_TEXT];
        p8 now[WATERLINK_GROUP_FINGERPRINT_TEXT];
        p8 typed[LINK_KEY_GATE_LINE];
        p64 seconds = link_key_gate_seconds();
        link_key_gate gate;
        bipolar got = 0;
        bipolar tty;

        waterlink_group_fingerprint(had, was);
        waterlink_group_fingerprint(key, now);
        log_flush();
        tty = system_open_at(AT_FDCWD, (string_address) "/dev/tty",
                             FILE_READ_WRITE | O_CLOEXEC);
        if (tty < 0 || !link_key_gate_foreground(tty))
        {
                p8 none = tty < 0;

                if (tty >= 0)
                        system_close((positive)tty);
                link_key_gate_banner(log_error, namespace, (string_address)was,
                                     (string_address)now);
                return host_refuse("not joined: the key of %s was not changed: %s; a "
                                   "group's key changes only when a person types %s twice "
                                   "at the terminal the command runs in, in its foreground\n",
                                   namespace,
                                   none ? "this command has no terminal to ask at"
                                        : "this command is not in its terminal's foreground",
                                   LINK_KEY_GATE_PHRASE);
        }
        link_key_gate_tty = tty;
        link_key_gate_banner(link_key_gate_write, namespace, (string_address)was,
                             (string_address)now);
        link_key_gate_open(address_of gate, link_boot_seconds(), seconds);
        string_format(link_key_gate_write,
                      "To change the key of group %s, type %s and Enter; anything else "
                      "keeps the key it has (%p seconds): ",
                      namespace, LINK_KEY_GATE_PHRASE, seconds);
        while (gate.state == LINK_KEY_GATE_FIRST || gate.state == LINK_KEY_GATE_SECOND)
        {
                got = link_key_gate_line(tty, typed, sizeof typed, gate.until);
                (void)link_key_gate_step(address_of gate, got >= 0 ? (string_address)typed : null,
                                         link_boot_seconds());
                if (gate.state == LINK_KEY_GATE_SECOND)
                        string_format(link_key_gate_write,
                                      "\n!!!! ONCE MORE: THE KEY OF GROUP %s CHANGES FROM %s TO %s, "
                                      "AND THE OLD KEY'S MACHINES STOP SEEING THIS ONE !!!!\n"
                                      "To change it, type %s again and Enter: ",
                                      namespace, (string_address)was, (string_address)now,
                                      LINK_KEY_GATE_PHRASE);
        }
        //      Control-D or the time left the cursor after a prompt.
        if (got < 0)
                string_format(link_key_gate_write, "\n");
        link_key_gate_tty = -1;
        system_close((positive)tty);
        if (gate.state == LINK_KEY_GATE_CONFIRMED)
                return 0;
        if (got == -2)
                return host_refuse("not joined: the key of %s was not changed: %p seconds "
                                   "passed before both answers; run it again to be asked "
                                   "again\n",
                                   namespace, seconds);
        return host_refuse("not joined: the key of %s was not changed: %s\n", namespace,
                           got < 0 ? "no answer came from the terminal"
                                   : "the answer was not " LINK_KEY_GATE_PHRASE);
}

/*
        Whether the key given for a group may go into the groups file: 0, with
        expect the key the file may hold under the name and be replaced (the
        given key itself when that is no change, or the one the person
        confirmed replacing), or the refusal. Read without the lock: the
        asking can take minutes, and the listener takes that lock for every
        greeting it hears. Whoever saves holds expect against the file under it.
*/
static b32 link_key_gate_check(string_address namespace, const p8 address_to key,
                               p8 address_to expect)
{
        link_groups groups;
        struct link_group_record address_to record;
        b32 refused = 0;

        memory_copy(expect, key, 32);
        if (!link_groups_for_show(address_of groups))
                return host_refuse("%s could not be read: %s\n", LINK_GROUPS_PATH,
                                   link_unread_why());
        record = link_group_named(address_of groups, namespace);
        if (record && link_key_gate_needed(record->key, key))
        {
                refused = link_key_gate_ask(namespace, record->key, key);
                if (!refused)
                        memory_copy(expect, record->key, 32);
        }
        crypto_forget(address_of groups, sizeof groups);
        return refused;
}

//      The refusal of a key that is not the one the person was asked about.
static b32 link_key_gate_moved(string_address namespace)
{
        return host_refuse("not joined: the key of %s was not changed: it changed here "
                           "while this asked; run it again to be asked again\n",
                           namespace);
}

static fn link_group_say(string_address namespace, p32 may, const p8 address_to key);

/*      link group NAME, for a group this machine is in, with no secret and no
        grants: a look, said from the file as it is. It took the write path,
        the file scrubbed (an old record's check zeroed, 32 bytes of it) and
        written again whole with nothing changed, under the lock, on every
        look; a status writes nothing, and the scrub is a change's. True when
        the group is here and was said; false, and the join goes on, when it
        is not (made then) or the file cannot be read (said by the join). */
static p8 link_group_look(string_address namespace)
{
        link_groups groups;
        struct link_group_record address_to record = null;

        if (link_groups_for_show(address_of groups))
                record = link_group_named(address_of groups, namespace);
        if (record)
                link_group_say(namespace, record->may, record->key);
        crypto_forget(address_of groups, sizeof groups);
        return record != null;
}

static b32 link_group_join(string_address address_to words, positive count)
{
        string_address namespace = words[0];
        string_address secret = null;
        link_groups groups;
        struct link_group_record address_to record = null;
        p8 made[256];
        p8 typed[sizeof made + 1];
        p8 generated = false;
        p8 granted = false;
        p32 may = 0;
        p32 taken = 0;
        p32 mark = 0;
        positive narrowed = 0;
        positive at = 1;
        p8 grants[96];
        bipolar lock;
        p8 fresh[32];
        p8 had[32];
        p8 expect[32];
        p8 was[WATERLINK_GROUP_FINGERPRINT_TEXT] = {0};
        p8 derived;

        scope_exit(crypto_forget(typed, sizeof typed));
        scope_exit(crypto_forget(fresh, sizeof fresh));
        scope_exit(crypto_forget(had, sizeof had));
        scope_exit(crypto_forget(expect, sizeof expect));

        if (!link_group_name_good(namespace))
                return link_refuse_name(namespace, "group name");
        if (at < count && !string_equals(words[at], "allow"))
                secret = words[at++];
        if (secret && string_equals(secret, "-"))
        {
                //      One line, which the length check below judges; the
                //      end of input with nothing before it is no answer.
                return_if(radio_password_read(typed, sizeof typed, namespace,
                                              false, true) < 0,
                          host_refuse("nothing saved\n"));
                secret = (string_address)typed;
        }
        else
                return_if(secret && MOONWATER_STRICT_NET >= STRICT_TIGHT,
                          host_refuse("a secret on the command line is "
                                      "refused: give it on standard input "
                                      "with -\n"));
        if (at < count)
        {
                return_if(!string_equals(words[at], "allow") || at + 1 == count, host_usage());
                if (!link_grants_parse(words + at + 1, count - at - 1,
                                       address_of may, null))
                        return host_refuse("a grant is one of shell run files "
                                           "log input\n");
                granted = true;
        }
        if (!secret && !granted && link_group_look(namespace))
                return 0;
        /*      A secret typed here is in /proc/PID/cmdline, which every user
                reads, for as long as the command lives: through the slow
                derivation and the listener's start, seconds. It is taken
                into this function's own bytes and the argument wiped, as
                wifi add does with a password. */
        if (secret)
        {
                positive length = string_length(secret);

                if (length < sizeof made)
                        memory_copy(made, secret, length + 1);
                crypto_forget(secret, length);
                if (length >= sizeof made)
                        return host_refuse("that secret is too long\n");
                //      A group with no secret, or one a person could guess in
                //      a sitting, is a group anybody on the network is in.
                if (length < LINK_SECRET_LEAST)
                {
                        crypto_forget(made, sizeof made);
                        return host_refuse("a secret is at least 8 characters: "
                                           "leave it out and one is made\n");
                }
                secret = (string_address)made;
        }

        /*      The slow part of a secret that was given is made here, before the
                peers lock: the listener takes that lock for every greeting it
                hears, so a derivation made under it stood the listener still for
                as long as it took. A secret made below, for a new group with none
                given, is derived under the lock, once. */
        derived = secret != null;
        if (derived)
                waterlink_group_derive(namespace, (p8 address_to)secret,
                                       string_length(secret),
                                       WATERLINK_GROUP_ROUNDS, fresh);
        {
                scope_exit(crypto_forget(made, sizeof made);
                           crypto_forget(address_of groups, sizeof groups));
                //      A secret that derives another key than the group has
                //      here changes the group's key: asked first, unlocked.
                if (derived)
                {
                        b32 refused = link_key_gate_check(namespace, fresh, expect);

                        if (refused)
                                return refused;
                }
                lock = link_peers_lock();
                if (lock < 0)
                        return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
                if (!link_groups_for_change(address_of groups))
                {
                        link_peers_unlock(lock);
                        return host_refuse("%s could not be read: %s\n",
                                           LINK_GROUPS_PATH, link_unread_why());
                }
                record = link_group_named(address_of groups, namespace);
                if (derived && record && !crypto_same(record->key, fresh, 32) &&
                    !crypto_same(record->key, expect, 32))
                {
                        link_peers_unlock(lock);
                        return link_key_gate_moved(namespace);
                }

                if (!secret && !record)
                {
                        p8 random[20];

                        scope_exit(crypto_forget(random, sizeof random));
                        if (system_random_fill(random, sizeof random, 0) < 0)
                        {
                                link_peers_unlock(lock);
                                return host_fail("randomness", -EIO);
                        }
                        //      160 bits as 32 characters of base32.
                        memory_encode_power2(made, random, 4,
                                             (string_address)link_base32, 5);
                        made[32] = 0;
                        secret = (string_address)made;
                        generated = true;
                }

                /*      The machines this group paired carry the mark of the
                        key they were paired under, which is the record's
                        before a new secret derives another. Mark 0 is a
                        machine paired by hand, never a member. */
                if (record)
                {
                        struct waterlink_group_keys keys;

                        waterlink_group_keys_from(address_of keys, record->key,
                                                  namespace);
                        mark = keys.mark;
                        crypto_forget(address_of keys, sizeof keys);
                }

                if (!record)
                {
                        if (groups.count >= LINK_GROUPS_MAX)
                        {
                                link_peers_unlock(lock);
                                return host_refuse("this machine is in 8 groups "
                                                   "already\n");
                        }
                        record = link_group_append(address_of groups, namespace);
                        record->may = WATERLINK_MAY_DEFAULT;
                }

                //      A secret given for a group this machine is in already:
                //      the key it had, to say GROUP-KEY when the new one is another.
                if (secret && mark)
                {
                        memory_copy(had, record->key, sizeof had);
                        waterlink_group_fingerprint(record->key, was);
                }
                if (secret)
                {
                        //      The slow part, every time. A salted hash of the secret
                        //      used to sit beside the key so that a script joining at
                        //      every boot could skip it, and that hash was a guessing
                        //      oracle at SHA-256 speed for anyone who could read the
                        //      file, which holds the slow key to check a guess
                        //      against only if the guess is made slowly. A script
                        //      that joins at every boot says `link group NAMESPACE`
                        //      and keeps the group it has.
                        if (derived)
                                memory_copy(record->key, fresh, sizeof fresh);
                        else
                                waterlink_group_derive(namespace, (p8 address_to)secret,
                                                       string_length(secret),
                                                       WATERLINK_GROUP_ROUNDS, record->key);
                        memory_zero(record->check, sizeof record->check);
                }
                if (granted)
                {
                        taken = record->may & ~may;
                        record->may = may;
                        record->flags |= LINK_GROUP_INPUT_SET;
                }

                /*      What the group stops giving, its members lose, and
                        they lose it first: a failure between the two files
                        leaves less granted than was asked, never more. A
                        peers file that cannot be read or written changes
                        neither, as a groups file that cannot be does. */
                if (taken && mark)
                {
                        link_peers peers;

                        if (!link_peers_for_change(address_of peers))
                        {
                                link_peers_unlock(lock);
                                return host_refuse("%s could not be read: %s\n",
                                                   LINK_PEERS_PATH, link_unread_why());
                        }
                        for (positive look = 0; look < peers.count; look++)
                                if (peers.peer[look].group == mark &&
                                    (peers.peer[look].may & taken))
                                {
                                        peers.peer[look].may &= ~taken;
                                        narrowed++;
                                }
                        if (narrowed && link_peers_save(address_of peers) < 0)
                        {
                                link_peers_unlock(lock);
                                return host_refuse("%s could not be written\n",
                                                   LINK_PEERS_PATH);
                        }
                }

                if (link_groups_save(address_of groups) < 0)
                {
                        link_peers_unlock(lock);
                        return host_refuse("%s could not be written\n",
                                           LINK_GROUPS_PATH);
                }
                link_peers_unlock(lock);

                link_grants_text(record->may, grants, sizeof grants);
                string_format(log, host_label "in group %s; its members may %s here\n",
                              namespace, (string_address)grants);
                if (was[0] && !crypto_same(had, record->key, 32))
                        link_group_replaced_say(namespace, record->key, (string_address)was);
                link_group_fingerprint_say(namespace, record->key);
                if (narrowed)
                {
                        link_grants_text(taken, grants, sizeof grants);
                        string_format(log, host_label "the %p machines it paired "
                                                      "may no longer %s\n",
                                      narrowed, (string_address)grants);
                }
                if (generated)
                        string_format(log,
                                      host_label "the secret is %s -- on each other "
                                                 "machine, with it on standard "
                                                 "input: moonwater link group "
                                                 "%s -\n",
                                      (string_address)made, namespace);
                else if (secret && string_length(secret) < 20)
                        host_say(log, host_label "a secret this short can be "
                                                 "guessed offline by anyone on "
                                                 "the network; leave it out and "
                                                 "one is made\n");
        }

        //      A join does not switch the listener on: that is `link on`, a
        //      person's word, and the listener reads the groups it runs with
        //      from the file, so a join made while it runs takes at once.
        if (!link_switch_is_on())
                host_say(log, host_label "the listener is off: moonwater link on starts it\n");
        else
                log_flush();
        return 0;
}

/*
        A group that sticks carry.

        `link group new` makes a group of a key of 256 random bits, and
        `link group add NAME:KEY` joins one by the key text `link group key`
        prints. The key is what a secret derives (link_group_join), so it is
        the secret in every way that matters, and a group joined by it is
        CARRIED: kept in the image's settings (src/moonwater/spark.c, the
        group list) as well as in the groups file. A machine that starts from
        an image that carries one is in the group before anything is typed
        (link_group_restore, from the restores of every start), with the
        switch on if nobody has said otherwise, so a stick that was written
        from the Mac's group answers the Mac, which is a member, and the
        machines of the group link themselves (nearby.c) as the machines of
        any group do. An install takes the image with its settings, so a
        disk is in the group as the stick was. A group joined with its secret
        (`link group NAME SECRET`) is not carried: it is this session's, as
        it was.

        What was chosen, and what it costs. The key is in the image as
        plainly as the image is: ANYBODY WHO HOLDS A STICK OF THE GROUP CAN
        JOIN THE GROUP, a copy of the file is a member, and so is a person
        who reads the stick. Nothing else keeps it: the settings are root's
        in the session (the kernel hands them to root only, and the session's
        copy is 0600), no command prints a key but `link group new` and
        `link group key`, and the groups file is root's and 0600. A machine
        whose image carries no group is exactly as it was. A group is left
        with `link group leave NAME` (the image forgets it too) and a lost
        stick is locked out with `link group new NAME`, which makes another
        key and forgets the machines the old one paired: sticks that carry
        the old key are in a group nobody else is in, until they are stamped
        again (`link group stamp IMAGE`). Members trust each other by the
        key and by nothing else, and the grants are the group's: every one
        for a group made or added here unless `allow` names fewer.

        Why the image and not a file on the stick, and why a key of the
        group and not the machine's own: the machine's own key is its
        identity, and an image copied to another stick or another disk would
        be two machines with one identity; a group's key is shared by design,
        so the copy is what it is for. The image is what an install and an
        update already carry, and the one place that holds root-only text
        the stick writes in place and reads back whole (host_settings_*), so
        nothing here writes the stick's file system.
*/
#define LINK_GROUP_MAY WATERLINK_MAY_ALL
#define LINK_GROUP_TEXT 96
#define LINK_GROUP_ENTRY_KEY 32
#define LINK_GROUP_ENTRY_NAME 36

static const struct
{
        string_address word;
        positive least, most;
} link_group_subcommands[] = {
    {"leave", 5, 6},
    {"new",   4, ~(positive)0},
    {"key",   4, 5},
    {"add",   5, ~(positive)0},
    {"stamp", 5, ~(positive)0},
};

//      The words `link group` takes where a group's name goes.
static p8 link_group_word(string_address name)
{
        return string_table_find(name, link_group_subcommands,
                                 sizeof link_group_subcommands[0],
                                 array_count(link_group_subcommands)) <
               array_count(link_group_subcommands);
}

//      Whether a name is one a group can be called.
static p8 link_group_name_good(string_address name)
{
        return link_name_good(name) && string_length(name) < WATERLINK_NAMESPACE_MAX &&
               !link_group_word(name);
}

//      A group's key as it is carried about: NAME:KEY, the key in base64 as
//      a machine's is, and no way to tell it from text.
static fn link_group_text(string_address namespace, p8 address_to key,
                          p8 address_to text)
{
        positive length = string_length(namespace);

        memory_copy(text, namespace, length);
        text[length++] = ':';
        link_key_text(key, text + length);
}

//      NAME:KEY as a name and a key; false for anything else, a name that is
//      no group's, and a key of nothing.
static p8 link_group_text_parse(string_address text, p8 address_to name,
                                p8 address_to key)
{
        positive length = string_span_of_set(text, LINK_NAME_CHARACTERS);

        if (!length || length >= WATERLINK_NAMESPACE_MAX || text[length] != ':')
                return false;
        memory_copy(name, text, length);
        name[length] = 0;
        return link_group_name_good((string_address)name) &&
               link_key_parse(text + length + 1, key) &&
               memory_span_byte(key, 0, 32) != 32;
}

//      The group of this name that is no code, or null.
static struct link_group_record address_to link_group_named(
    link_groups address_to groups, string_address namespace)
{
        for (positive at = 0; at < groups->count; at++)
                if (!(groups->record[at].flags & LINK_GROUP_ONCE) &&
                    string_equals(groups->record[at].namespace, namespace))
                        return groups->record + at;
        return null;
}

//      The mark the machines a group pairs carry, which is the name's alone.
static p32 link_group_mark(string_address namespace)
{
        struct waterlink_group_keys keys;
        p8 none[32];
        p32 mark;

        memory_zero(none, sizeof none);
        waterlink_group_keys_from(address_of keys, none, namespace);
        mark = keys.mark;
        crypto_forget(address_of keys, sizeof keys);
        return mark;
}

/*
        A group's key into the groups file, under the peers lock: the group
        of that name takes it, with these grants, or one is made. replaced
        says it was one already, whose key is not this one, and was (when it
        is given) has the fingerprint of the key it had then. expect, when it
        is given, is the one key besides this one the group may have here
        (link_key_gate_check's): any other is refused and nothing changes.
        0, or a refusal.
*/
static b32 link_group_store(string_address namespace, p8 address_to key,
                            p32 may, p8 address_to replaced, p8 address_to was,
                            const p8 address_to expect)
{
        link_groups groups;
        struct link_group_record address_to record;
        bipolar lock = link_peers_lock();

        address_to replaced = false;
        if (was)
                was[0] = 0;
        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        if (!link_groups_for_change(address_of groups))
        {
                link_peers_unlock(lock);
                return host_refuse("%s could not be read: %s\n",
                                   LINK_GROUPS_PATH, link_unread_why());
        }
        record = link_group_named(address_of groups, namespace);
        if (record && expect && !crypto_same(record->key, key, 32) &&
            !crypto_same(record->key, expect, 32))
        {
                link_peers_unlock(lock);
                crypto_forget(address_of groups, sizeof groups);
                return link_key_gate_moved(namespace);
        }
        if (record)
        {
                address_to replaced = !crypto_same(record->key, key, 32);
                //      The key it had, as its fingerprint, for GROUP-KEY to say.
                if (address_to replaced && was)
                        waterlink_group_fingerprint(record->key, was);
        }
        else if (groups.count >= LINK_GROUPS_MAX)
        {
                link_peers_unlock(lock);
                crypto_forget(address_of groups, sizeof groups);
                return host_refuse("this machine is in 8 groups already\n");
        }
        else
                record = link_group_append(address_of groups, namespace);
        memory_copy(record->key, key, 32);
        memory_zero(record->check, sizeof record->check);
        record->may = may;
        if (link_groups_save(address_of groups) < 0)
        {
                link_peers_unlock(lock);
                crypto_forget(address_of groups, sizeof groups);
                return host_refuse("%s could not be written\n", LINK_GROUPS_PATH);
        }
        link_peers_unlock(lock);
        crypto_forget(address_of groups, sizeof groups);
        return 0;
}

//      The machines a group paired, forgotten: count removed, -1 if peers
//      could not be locked or read, -2 if peers could not be written.
static bipolar link_group_forget_members(p32 mark)
{
        link_peers peers;
        bipolar lock = link_peers_lock();
        positive dropped = 0;

        if (lock < 0)
                return -1;
        if (!link_peers_for_change(address_of peers))
        {
                link_peers_unlock(lock);
                return -1;
        }
        for (positive at = 0; at < peers.count; at++)
                if (peers.peer[at].group == mark)
                {
                        peers.peer[at--] = peers.peer[--peers.count];
                        dropped++;
                }
        if (dropped && link_peers_save(address_of peers) < 0)
        {
                link_peers_unlock(lock);
                return -2;
        }
        link_peers_unlock(lock);
        return (bipolar)dropped;
}

#if defined(MACOS)
//      A Mac has no image to keep a group in: its groups file is all it has.
static fn link_group_carry(string_address namespace, p8 address_to key, p32 may)
{
        (void)namespace;
        (void)key;
        (void)may;
}

static fn link_group_uncarry(string_address namespace)
{
        (void)namespace;
}
#else
/*
        A group put in a block of settings: its entry replaced, or added in
        the first of the four places that is free. The entry is the key, the
        grants as four bytes little endian, and the name with no end.
        Null when it is in, else why not.
*/
static string_address link_group_entry_put(host_settings address_to settings,
                                           string_address namespace,
                                           p8 address_to key, p32 may)
{
        host_setting setting;
        host_setting found;
        positive at = 0;
        positive length = string_length(namespace);
        p8 text[SPARK_SETTINGS_GROUP_MOST + 1];
        p8 taken[SPARK_SETTINGS_GROUPS + 1];
        p16 id = 0;
        p8 have = false;

        scope_exit(crypto_forget(text, sizeof text));
        memory_zero(taken, sizeof taken);
        while (host_settings_next(settings, address_of at, address_of setting))
        {
                if (setting.entry.list != SPARK_SETTINGS_GROUP ||
                    setting.entry.length < SPARK_SETTINGS_GROUP_LEAST)
                        continue;
                if (setting.entry.id <= SPARK_SETTINGS_GROUPS)
                        taken[setting.entry.id] = true;
                if (setting.entry.length - LINK_GROUP_ENTRY_NAME == length &&
                    !memory_compare(setting.text + LINK_GROUP_ENTRY_NAME,
                                    namespace, length))
                {
                        found = setting;
                        have = true;
                        id = setting.entry.id;
                }
        }
        if (have)
                host_settings_drop(settings, address_of found);
        for (positive place = 1; !id && place <= SPARK_SETTINGS_GROUPS; place++)
                if (!taken[place])
                        id = (p16)place;
        if (!id)
                return "an image carries 4 groups at most";
        memory_copy(text, key, LINK_GROUP_ENTRY_KEY);
        for (positive byte = 0; byte < 4; byte++)
                text[LINK_GROUP_ENTRY_KEY + byte] = (p8)(may >> (8 * byte));
        memory_copy(text + LINK_GROUP_ENTRY_NAME, namespace, length);
        return host_settings_add(settings, SPARK_SETTINGS_GROUP,
                                 SPARK_SETTINGS_GROUP_KEY, (string_address)text,
                                 LINK_GROUP_ENTRY_NAME + length, address_of id);
}

//      An entry as a name, a key and grants; false for one that is no
//      group's (a name no group has is not one).
static p8 link_group_entry_read(host_setting address_to setting, p8 address_to name,
                                p8 address_to key, p32 address_to may)
{
        positive length;

        if (setting->entry.list != SPARK_SETTINGS_GROUP ||
            setting->entry.kind != SPARK_SETTINGS_GROUP_KEY ||
            setting->entry.length < SPARK_SETTINGS_GROUP_LEAST ||
            setting->entry.length > SPARK_SETTINGS_GROUP_MOST)
                return false;
        length = setting->entry.length - LINK_GROUP_ENTRY_NAME;
        memory_copy(key, setting->text, LINK_GROUP_ENTRY_KEY);
        address_to may = (p32)setting->text[32] | (p32)setting->text[33] << 8 |
                         (p32)setting->text[34] << 16 | (p32)setting->text[35] << 24;
        memory_copy(name, setting->text + LINK_GROUP_ENTRY_NAME, length);
        name[length] = 0;
        return link_group_name_good((string_address)name);
}

//      The group kept in this session's settings, and in the image they came
//      from where that can be written, which is said as every setting says it.
static fn link_group_carry(string_address namespace, p8 address_to key, p32 may)
{
        host_settings settings;
        string_address failed;

        if (!host_acquire())
                return;
        host_state_ready();
        host_settings_session(address_of settings);
        failed = link_group_entry_put(address_of settings, namespace, key, may);
        if (failed)
                host_settings_refused("group", failed, address_of settings);
        else
        {
                string_format(log, host_label "group %s is carried by this machine's "
                                              "image: it is in the group at every "
                                              "start; ",
                              namespace);
                (void)host_settings_save(address_of settings);
        }
        crypto_forget(address_of settings, sizeof settings);
        host_release();
}

//      The group taken out of the image's settings, when it was carried.
static fn link_group_uncarry(string_address namespace)
{
        host_settings settings;
        host_setting setting;
        positive at = 0;
        positive length = string_length(namespace);
        p8 have = false;

        //      The settings the session holds, and no look at the disks for
        //      others: a group that was carried is in them, and a machine that
        //      has none has nothing to take out.
        if (!host_acquire())
                return;
        host_state_ready();
        if (!host_settings_kept(address_of settings) &&
            !host_settings_booted(address_of settings))
        {
                host_release();
                return;
        }
        while (!have && host_settings_next(address_of settings, address_of at,
                                           address_of setting))
                have = setting.entry.list == SPARK_SETTINGS_GROUP &&
                       setting.entry.length >= SPARK_SETTINGS_GROUP_LEAST &&
                       setting.entry.length - LINK_GROUP_ENTRY_NAME == length &&
                       !memory_compare(setting.text + LINK_GROUP_ENTRY_NAME,
                                       namespace, length);
        if (have)
        {
                host_settings_drop(address_of settings, address_of setting);
                string_format(log, host_label "group %s is no longer carried by this "
                                              "machine's image; ",
                              namespace);
                (void)host_settings_save(address_of settings);
        }
        crypto_forget(address_of settings, sizeof settings);
        host_release();
}

/*
        The groups the image carries, joined: at every start of the machine
        process and after a disk is taken, so a live session has them from
        the first and an install has them on the disk's own /root. A group
        the file has with this key is left as it is, grants and all; with
        another key (it was made again where the image was stamped) it takes
        the image's, and its grants; one it has not is made. Whether any is
        carried, the switch is turned on only when it says nothing, so a
        person's `link off` stays, and the listener makes the machine's own
        key when it starts. A machine whose image carries none does nothing
        here and reads nothing of /root.
*/
static fn link_group_restore(void)
{
        host_settings settings;
        host_setting setting;
        link_groups groups;
        positive at = 0;
        p8 carried = false;
        p8 changed = false;
        p8 word[16];
        p8 key[32];
        bipolar lock;

        if (!host_settings_kept(address_of settings) &&
            !host_settings_booted(address_of settings))
                return;
        while (host_settings_next(address_of settings, address_of at, address_of setting))
                carried |= setting.entry.list == SPARK_SETTINGS_GROUP;
        if (!carried)
        {
                crypto_forget(address_of settings, sizeof settings);
                return;
        }

        lock = link_peers_lock();
        if (lock < 0 || !link_groups_for_change(address_of groups))
        {
                link_peers_unlock(lock);
                crypto_forget(address_of settings, sizeof settings);
                return;
        }
        at = 0;
        while (host_settings_next(address_of settings, address_of at, address_of setting))
        {
                p8 name[WATERLINK_NAMESPACE_MAX];
                p32 may;
                struct link_group_record address_to record;

                if (!link_group_entry_read(address_of setting, name, key, address_of may))
                        continue;
                record = link_group_named(address_of groups, (string_address)name);
                if (record && crypto_same(record->key, key, 32))
                        continue;
                if (!record)
                {
                        if (groups.count >= LINK_GROUPS_MAX)
                                continue;
                        record = link_group_append(address_of groups, (string_address)name);
                }
                memory_copy(record->key, key, 32);
                memory_zero(record->check, sizeof record->check);
                record->may = may;
                if ((may & WATERLINK_MAY_ALL) == WATERLINK_MAY_LEGACY_ALL)
                        record->may |= WATERLINK_MAY_PAD;
                changed = true;
        }
        crypto_forget(key, sizeof key);
        if (changed)
                (void)link_groups_save(address_of groups);
        link_peers_unlock(lock);
        crypto_forget(address_of groups, sizeof groups);
        crypto_forget(address_of settings, sizeof settings);

        word[0] = 0;
        host_read_word(LINK_SWITCH_PATH, word, sizeof word);
        if (!word[0])
                (void)radio_write_word(LINK_SWITCH_PATH, "on");
}
#endif

// group leave NAMESPACE [forget]: stop announcing it, and maybe its machines too.
static b32 link_group_leave(string_address namespace, p8 forget)
{
        link_groups groups;
        struct waterlink_group_keys keys;
        p8 found = false;
        p8 saved;
        bipolar lock = link_peers_lock();

        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        if (!link_groups_for_change(address_of groups))
        {
                link_peers_unlock(lock);
                return host_refuse("%s could not be read: %s\n",
                                   LINK_GROUPS_PATH, link_unread_why());
        }
        for (positive at = 0; at < groups.count; at++)
                if (string_equals(groups.record[at].namespace, namespace) &&
                    !(groups.record[at].flags & LINK_GROUP_ONCE))
                {
                        waterlink_group_keys_from(address_of keys,
                                                  groups.record[at].key,
                                                  namespace);
                        groups.record[at] = groups.record[--groups.count];
                        found = true;
                        break;
                }
        saved = found && link_groups_save(address_of groups) >= 0;
        link_peers_unlock(lock);
        crypto_forget(address_of groups, sizeof groups);
        if (!found)
                return host_refuse("this machine is not in group %s\n", namespace);
        if (!saved)
        {
                crypto_forget(address_of keys, sizeof keys);
                return host_refuse("%s could not be written\n", LINK_GROUPS_PATH);
        }
        //      An image that carried it carries it no more, or the next start
        //      would be in the group again.
        link_group_uncarry(namespace);

        if (forget)
        {
                bipolar dropped = link_group_forget_members(keys.mark);

                //      The group is gone from its file already; a peers file
                //      that did not take the forget is said, not reported as done.
                if (dropped == -2)
                {
                        crypto_forget(address_of keys, sizeof keys);
                        return host_refuse("left group %s, but %s could not be "
                                           "written: the machines it linked are "
                                           "kept\n",
                                           namespace, LINK_PEERS_PATH);
                }
                if (dropped < 0)
                {
                        crypto_forget(address_of keys, sizeof keys);
                        return host_refuse("left group %s; %s could not be "
                                           "locked or read, so the machines "
                                           "it linked are kept\n",
                                           namespace, LINK_PEERS_PATH);
                }
                host_say(log, host_label "left group %s and removed the "
                                         "%p machines it linked\n",
                         namespace, (positive)dropped);
        }
        else
                host_say(log, host_label "left group %s; the machines it "
                                         "linked are still known\n",
                         namespace);
        crypto_forget(address_of keys, sizeof keys);
        return 0;
}

/*
        The group of a name, or the one group there is: a name is given, or
        this machine is in exactly one that is no code. Its record is copied
        into into; the refusal's status when there is none.
*/
static b32 link_group_pick(string_address namespace,
                           struct link_group_record address_to into)
{
        link_groups groups;
        struct link_group_record address_to record = null;
        positive found = 0;

        if (!link_groups_for_show(address_of groups))
                return host_refuse("%s could not be read: %s\n",
                                   LINK_GROUPS_PATH, link_unread_why());
        if (namespace)
                record = link_group_named(address_of groups, namespace);
        else
                for (positive at = 0; at < groups.count; at++)
                        if (!(groups.record[at].flags & LINK_GROUP_ONCE))
                        {
                                record = groups.record + at;
                                found++;
                        }
        if (!namespace && found > 1)
        {
                crypto_forget(address_of groups, sizeof groups);
                return host_refuse("this machine is in %p groups: name one\n", found);
        }
        if (!record)
        {
                crypto_forget(address_of groups, sizeof groups);
                return namespace ? host_refuse("this machine is not in group %s\n", namespace)
                                 : host_refuse("this machine is in no group: "
                                               "moonwater link group new makes one\n");
        }
        memory_copy(into, record, sizeof(address_to into));
        crypto_forget(address_of groups, sizeof groups);
        return 0;
}

//      The grants a verb of the group's was given after its words, or what
//      a carried group gives: every one. 0, or a refusal.
static b32 link_group_allowed(string_address address_to words, positive count,
                              p32 address_to may)
{
        address_to may = LINK_GROUP_MAY;
        if (!count)
                return 0;
        if (!string_equals(words[0], "allow") || count == 1)
                return host_usage();
        if (!link_grants_parse(words + 1, count - 1, may, null))
                return host_refuse("a grant is one of shell run files log input\n");
        return 0;
}

/*      A group's key fingerprint, said where a group is joined (and by link
        group NAME again): what a person holds against the other machine's,
        or a stick's build, to see that the two keys are one. */
static fn link_group_fingerprint_say(string_address namespace, const p8 address_to key)
{
        p8 fingerprint[WATERLINK_GROUP_FINGERPRINT_TEXT];

        waterlink_group_fingerprint(key, fingerprint);
        host_say(log, host_label "group %s's key fingerprint is %s: a machine with the "
                                 "same key says the same (moonwater link, and the stamp "
                                 "line of a build), and one with another key does not\n",
                 namespace, (string_address)fingerprint);
}

/*      GROUP-KEY, said where a group's key was replaced here: what the old
        key paired with no longer links with this machine. */
static fn link_group_replaced_say(string_address namespace, const p8 address_to key,
                                  string_address was)
{
        p8 now[WATERLINK_GROUP_FINGERPRINT_TEXT];

        waterlink_group_fingerprint(key, now);
        host_say(log, host_label "GROUP-KEY: group %s had another key here (fingerprint "
                                 "%s) and has this one now (%s): a machine that still "
                                 "carries the old key is not in the group with this one\n",
                 namespace, was, (string_address)now);
}

static fn link_group_say(string_address namespace, p32 may, const p8 address_to key)
{
        p8 grants[96];

        link_grants_text(may, grants, sizeof grants);
        host_say(log, host_label "in group %s; its members may %s here\n", namespace,
                 (string_address)grants);
        link_group_fingerprint_say(namespace, key);
        if (!link_switch_is_on())
                host_say(log, host_label "the listener is off: moonwater link on starts "
                                         "it\n");
}

/*
        group new [NAME] [allow GRANT...]

        A group of a key of 256 random bits, joined here and carried (see
        above); NAME is the one group this machine is in when it is in one,
        which is made again, and this machine's own name when it is in none.
        Made again, the machines the old key paired are forgotten here, which
        is the point: it locks out a stick that was lost. The key is printed,
        once and for whoever asked, and again by `link group key`.
*/
static b32 link_group_new(string_address address_to words, positive count)
{
        string_address namespace = null;
        p8 own[WATERLINK_NAME_MAX];
        p8 key[32];
        p8 text[LINK_GROUP_TEXT];
        p8 was[WATERLINK_GROUP_FINGERPRINT_TEXT];
        p8 replaced;
        p32 may;
        positive at = 0;
        positive dropped = 0;
        b32 refused;

        scope_exit(crypto_forget(key, sizeof key); crypto_forget(text, sizeof text));
        if (count && !string_equals(words[0], "allow"))
                namespace = words[at++];
        refused = link_group_allowed(words + at, count - at, address_of may);
        if (refused)
                return refused;
        if (!namespace)
        {
                link_groups groups;
                positive found = 0;

                if (!link_groups_for_show(address_of groups))
                        return host_refuse("%s could not be read: %s\n",
                                           LINK_GROUPS_PATH, link_unread_why());
                for (positive g = 0; g < groups.count; g++)
                        if (!(groups.record[g].flags & LINK_GROUP_ONCE))
                        {
                                string_copy_bounded((string_address)own,
                                                    groups.record[g].namespace,
                                                    sizeof own);
                                found++;
                        }
                crypto_forget(address_of groups, sizeof groups);
                if (found > 1)
                        return host_refuse("this machine is in %p groups: moonwater link "
                                           "group new NAME says which\n", found);
                if (!found)
                        link_machine_name(own);
                namespace = (string_address)own;
        }
        if (!link_group_name_good(namespace))
                return link_refuse_name(namespace, "group name");
        return_if(system_random_fill(key, sizeof key, 0) < 0, host_fail("randomness", -EIO));
        refused = link_group_store(namespace, key, may, address_of replaced, was, null);
        if (refused)
                return refused;
        if (replaced)
        {
                bipolar forgot = link_group_forget_members(link_group_mark(namespace));

                link_group_replaced_say(namespace, key, (string_address)was);

                //      The new key is in the file already; the machines the old
                //      one paired are the point of making it again, and are said
                //      to be kept when the peers file did not take their going,
                //      not counted as none and forgotten.
                if (forgot < 0)
                {
                        link_group_carry(namespace, key, may);
                        return host_refuse("group %s has a new key, but %s could not be "
                                           "locked, read or written, so the machines "
                                           "the old key paired are still linked: run "
                                           "moonwater link group new again to forget "
                                           "them\n",
                                           namespace, LINK_PEERS_PATH);
                }
                dropped = (positive)forgot;
                host_say(log, host_label "group %s has a new key, and the %p machines "
                                         "the old one paired are forgotten here: "
                                         "anything that carries the old key is out of "
                                         "the group\n",
                         namespace, dropped);
        }
        link_group_carry(namespace, key, may);
        link_group_text(namespace, key, text);
        host_say(log, host_label "the key of group %s, which anybody who has it can "
                                 "join with: %s\n",
                 namespace, (string_address)text);
        host_say(log, host_label "on another machine, with the key on standard "
                                 "input: moonwater link group add -; in an image: "
                                 "moonwater link group stamp IMAGE\n");
        link_group_say(namespace, may, key);
        return 0;
}

//      group key [NAME]: the key of a group, which is all there is to say of it.
static b32 link_group_key(string_address namespace)
{
        struct link_group_record record;
        p8 text[LINK_GROUP_TEXT];
        b32 refused = link_group_pick(namespace, address_of record);

        if (refused)
                return refused;
        link_group_text(record.namespace, record.key, text);
        host_say(log, "%s\n", (string_address)text);
        crypto_forget(text, sizeof text);
        crypto_forget(address_of record, sizeof record);
        return 0;
}

#define LINK_GROUP_LINE (LINK_GROUP_TEXT + WATERLINK_NAME_MAX)

/*
        A key text taken from where it is given: the line, wiped from argv
        once it is copied (a key there is in /proc/PID/cmdline for every user,
        and the tight tier refuses it), or "-", one line of standard input.
        Whether it is a group's key is the caller's to say. 0, or a refusal.
*/
static b32 link_group_text_take(string_address word, p8 address_to made)
{
        p8 typed[LINK_GROUP_LINE + 1];

        scope_exit(crypto_forget(typed, sizeof typed));
        memory_zero(made, LINK_GROUP_LINE);
        if (string_equals(word, "-"))
        {
                return_if(radio_password_read(typed, sizeof typed, "group key", false,
                                              true) < 0,
                          host_refuse("nothing saved\n"));
                //      A line that fills the room has no end in made, which is
                //      read as text to its end (link_group_text_parse): past
                //      made, into the caller's stack. No key is that long.
                return_if(string_length((string_address)typed) >= LINK_GROUP_LINE,
                          host_refuse("that is not a group's key\n"));
                memory_copy(made, typed, LINK_GROUP_LINE);
                return 0;
        }
        {
                positive length = string_length(word);

                return_if(MOONWATER_STRICT_NET >= STRICT_TIGHT,
                          host_refuse("a key on the command line is refused: give it "
                                      "on standard input with -\n"));
                if (length < LINK_GROUP_LINE)
                        memory_copy(made, word, length + 1);
                crypto_forget(word, length);
                return_if(length >= LINK_GROUP_LINE,
                          host_refuse("that is not a group's key\n"));
        }
        return 0;
}

static b32 link_group_parse_key_and_grants(string_address address_to words,
                                           positive count, p8 address_to name,
                                           p8 address_to key, p32 address_to may)
{
        p8 made[LINK_GROUP_LINE];
        b32 refused;

        scope_exit(crypto_forget(made, sizeof made));
        refused = link_group_text_take(words[0], made);
        if (refused)
                return refused;
        if (!link_group_text_parse((string_address)made, name, key))
                return host_refuse("that is not a group's key: NAME:KEY, as moonwater "
                                   "link group key prints it\n");
        return link_group_allowed(words + 1, count - 1, may);
}

/*
        group add NAME:KEY|- [allow GRANT...]

        A group by its key text, joined and carried. "-" reads the text from
        standard input, as a secret is. Another key than a group this machine
        is in has is a change of its key, asked twice at the terminal first
        (link_key_gate_check), and refused where there is none.
*/
static b32 link_group_add(string_address address_to words, positive count)
{
        p8 name[WATERLINK_NAMESPACE_MAX];
        p8 key[32];
        p8 expect[32];
        p8 was[WATERLINK_GROUP_FINGERPRINT_TEXT];
        p8 replaced;
        p32 may;
        b32 refused;

        scope_exit(crypto_forget(key, sizeof key); crypto_forget(expect, sizeof expect));
        refused = link_group_parse_key_and_grants(words, count, name, key, address_of may);
        if (refused)
                return refused;
        refused = link_key_gate_check((string_address)name, key, expect);
        if (refused)
                return refused;
        refused = link_group_store((string_address)name, key, may, address_of replaced, was,
                                   expect);
        if (refused)
                return refused;
        //      Another key under the name before: what it paired is on it still.
        if (replaced)
                link_group_replaced_say((string_address)name, key, (string_address)was);
        link_group_carry((string_address)name, key, may);
        link_group_say((string_address)name, may, key);
        return 0;
}

/*
        group stamp IMAGE [NAME|NAME:KEY|-] [allow GRANT...]

        The group put in an image that is a file, which a stick is written
        from: the machines that start from it are in the group. The group is
        one this machine is in (NAME, or the only one), or one a key text
        names, on the line or on standard input with -, which takes nothing
        of this machine's own and so needs no root: a build machine that was
        never in the group stamps the images it builds. The key is not
        printed. Linux only, where the image's settings are read; a Mac gives
        its key to a machine that runs Moonwater (`link group key`).
*/
static b32 link_group_stamp(string_address address_to words, positive count)
{
#if defined(MACOS)
        (void)words;
        (void)count;
        return host_refuse("an image is stamped on a machine that runs Moonwater: "
                           "moonwater link group key here, and there moonwater link "
                           "group stamp IMAGE NAME:KEY\n");
#else
        struct link_group_record record;
        host_settings settings;
        string_address failed;
        p8 name[WATERLINK_NAMESPACE_MAX];
        p8 key[32];
        p32 may = LINK_GROUP_MAY;
        b32 refused;
        b32 read;
        bipolar stamped;

        scope_exit(crypto_forget(key, sizeof key);
                   crypto_forget(address_of record, sizeof record));
        memory_zero(address_of record, sizeof record);
        if (count > 1 && (string_equals(words[1], "-") || string_first_of(words[1], ':')))
        {
                refused = link_group_parse_key_and_grants(words + 1, count - 1,
                                                          name, key, address_of may);
                if (refused)
                        return refused;
        }
        else
        {
                refused = count > 2 ? host_usage()
                                    : link_group_pick(count > 1 ? words[1] : null,
                                                      address_of record);
                if (refused)
                        return refused;
                string_copy_bounded((string_address)name, record.namespace, sizeof name);
                memory_copy(key, record.key, 32);
                may = record.may;
        }
        read = host_settings_image(words[0], address_of settings);
        if (read < 0)
                return host_refuse("%s is not an image with settings in it\n", words[0]);
        failed = link_group_entry_put(address_of settings, (string_address)name, key, may);
        if (failed)
        {
                refused = host_settings_refused("group", failed, address_of settings);
                crypto_forget(address_of settings, sizeof settings);
                return refused;
        }
        settings.generation = (read == 1 ? settings.generation : 0) + 1;
        stamped = host_settings_stamp(words[0], address_of settings);
        crypto_forget(address_of settings, sizeof settings);
        if (stamped)
                return host_refuse("%s could not be written\n", words[0]);
        //      With the key's fingerprint, which a member's moonwater link
        //      says too: the build's line and the member's, side by side.
        {
                p8 fingerprint[WATERLINK_GROUP_FINGERPRINT_TEXT];

                waterlink_group_fingerprint(key, fingerprint);
                host_say(log, host_label "%s carries group %s (key fingerprint %s): a "
                                         "machine that starts from it is in the group, "
                                         "and so is anybody who has a copy of it\n",
                         words[0], (string_address)name, (string_address)fingerprint);
        }
        return 0;
#endif
}

/*
        A code, and the machines that use it.

        pair [NAME] makes eight symbols, forty bits, and waits; NAME CODE is
        said on the other machine. Both sides are the same group of one: the
        namespace is the name of the machine that is waiting, the secret is
        the code, and the key is what PBKDF2 makes of the two, the same slow
        derivation any group has, so a code can be guessed no faster than a
        group's secret can and has five minutes to be. A name typed wrong
        derives another key and finds nobody. The group lets in one machine
        and is gone (nearby.c), and the two know each other by the names they
        are called, which is what `link NAME` takes after.

        Why forty bits: the waiting machine greets every host of its subnet
        (nearby.c's sweep), and a greeting is a guessing oracle for anyone on
        the link who hears one, offline, at one PBKDF2 a guess. Thirty bits
        were a day of one graphics card; forty are a thousand times that. A
        password-authenticated exchange (CPace) would leave nothing to guess
        offline at all, and is the proper end of this; it is not built.

        Crockford's alphabet: no u, and o, i and l read as 0 and 1, so a code
        read off one screen and typed on another survives a misread letter.
*/
static const char link_code_alphabet[] = "0123456789abcdefghjkmnpqrstvwxyz";
#define LINK_CODE_LENGTH 8
//      Printed as two halves and a hyphen, abcd-efgh, and that and its end
//      is the room the text takes.
#define LINK_CODE_HALF (LINK_CODE_LENGTH / 2)
#define LINK_CODE_TEXT (LINK_CODE_LENGTH + 2)
#define LINK_PAIR_MAY WATERLINK_MAY_ALL

_Static_assert(5 * LINK_CODE_LENGTH <= 64, "a code's symbols come from one 64-bit draw");

static p8 link_code_make(p8 address_to code)
{
        p64 bits;

        if (system_random_fill(address_of bits, sizeof(bits), 0) < 0)
                return false;
        for (positive at = 0; at < LINK_CODE_LENGTH; at++)
                code[at] = (p8)link_code_alphabet[(bits >> (5 * at)) & 31];
        code[LINK_CODE_LENGTH] = 0;
        crypto_forget(address_of bits, sizeof(bits));
        return true;
}

/*      A code as typed: capitals folded, hyphens and spaces left out, the
        look-alikes read as what they stand for. False unless it comes to
        exactly LINK_CODE_LENGTH symbols of the alphabet, which is also how a
        word after a machine's name is told from a command. */
static p8 link_code_clean(string_address text, p8 address_to code)
{
        positive used = 0;

        for (positive at = 0; text[at]; at++)
        {
                p8 c = byte_to_lower((p8)text[at]);

                if (c == '-' || c == ' ')
                        continue;
                if (c == 'o')
                        c = '0';
                else if (c == 'i' || c == 'l')
                        c = '1';
                if (used == LINK_CODE_LENGTH || !string_first_of(link_code_alphabet, c))
                        return false;
                code[used++] = c;
        }
        code[used] = 0;
        return used == LINK_CODE_LENGTH;
}

//      A machine's name as the other one prints it: lowercase.
static fn link_fold_name(string_address name, p8 address_to into)
{
        positive length = string_length_max(name, WATERLINK_NAME_MAX - 1);

        memory_copy(into, name, length);
        memory_to_lower_ascii(into, length);
        into[length] = 0;
}

//      abcd-efgh, as it is said aloud and typed: LINK_CODE_TEXT bytes.
static fn link_code_text(p8 address_to code, p8 address_to text)
{
        memory_copy(text, code, LINK_CODE_HALF);
        text[LINK_CODE_HALF] = '-';
        memory_copy(text + LINK_CODE_HALF + 1, code + LINK_CODE_HALF,
                    LINK_CODE_LENGTH - LINK_CODE_HALF);
        text[LINK_CODE_LENGTH + 1] = 0;
}

/*      Five minutes, or less when the environment says so, which is how a
        test sees a code run out. A longer wait is never taken.
        WATERLINK_PAIR_SECONDS is test-only: the link lane of
        test/differential.py sets it, and nothing on a machine does. */
static p64 link_pair_seconds(void)
{
        bipolar seconds = link_decimal(
            file_environment((string_address) "WATERLINK_PAIR_SECONDS"));

        return seconds > 0 && seconds < LINK_PAIR_SECONDS ? (p64)seconds
                                                          : LINK_PAIR_SECONDS;
}

/*      This machine's side of a code in the groups file, under the lock the
        listener takes for it: a code for this namespace made before is
        replaced once it has run out, and while it still waits the new one is
        refused with LINK_PAIR_WAITING, and made says when that one runs out.
        Answers 0, or why not: -ENOSPC when the file holds its eight groups,
        -ENOLCK when the lock was not had, -ENODATA when it is there and
        cannot be read, which leaves it as it is (link_unread_why says why),
        and -EIO when it cannot be written. there is the code typed here
        (link NAME CODE), whose expect is the name typed: the waiting
        machine's (LINK_GROUP_THERE). */
#define LINK_PAIR_WAITING 1

typedef struct
{
        p32 mark;
        p64 expires; // seconds since boot
        link_peers had; // the machines linked before the code was made
        p8 expect[WATERLINK_NAME_MAX]; // the one name the code is for, or none
} link_pair_made;

static p8 link_pair_waiting(struct link_group_record address_to record,
                            string_address namespace, p64 now)
{
        return !(record->flags & LINK_GROUP_DONE) &&
               !link_group_spent(record, now) &&
               (record->flags & LINK_GROUP_ONCE) &&
               string_equals(record->namespace, namespace);
}

static bipolar link_pair_open(string_address namespace, p8 address_to code,
                              string_address expect, p8 there,
                              link_pair_made address_to made)
{
        link_groups groups;
        struct link_group_record address_to record;
        struct waterlink_group_keys keys;
        p8 key[32];
        p64 now = link_boot_seconds();
        bipolar lock;
        bipolar answer = -ENOSPC;

        //      The slow part, before the lock is taken.
        waterlink_group_derive(namespace, code, LINK_CODE_LENGTH,
                               WATERLINK_GROUP_ROUNDS, key);
        scope_exit(crypto_forget(key, sizeof key);
                   crypto_forget(address_of groups, sizeof groups));

        lock = link_peers_lock();
        if (lock < 0)
                return -ENOLCK;
        scope_exit(link_peers_unlock(lock));
        if (!link_groups_for_change(address_of groups))
                return -ENODATA;
        for (positive at = 0; at < groups.count; at++)
                if (link_pair_waiting(groups.record + at, namespace, now))
                {
                        made->expires = groups.record[at].expires;
                        return LINK_PAIR_WAITING;
                }
        for (positive at = 0; at < groups.count; at++)
                if (link_group_spent(groups.record + at, now) ||
                    ((groups.record[at].flags & LINK_GROUP_ONCE) &&
                     string_equals(groups.record[at].namespace, namespace)))
                        groups.record[at--] = groups.record[--groups.count];

        if (groups.count < LINK_GROUPS_MAX)
        {
                p64 boot = link_boot_token();

                record = link_group_append(address_of groups, namespace);
                memory_copy(record->key, key, 32);
                record->may = LINK_PAIR_MAY;
                record->flags = LINK_GROUP_ONCE | (there && expect ? LINK_GROUP_THERE : 0);
                record->expires = now + link_pair_seconds();
                memory_copy(record->boot, address_of boot, sizeof boot);
                record->expect = expect ? link_name_check(expect, WATERLINK_NAME_MAX)
                                        : 0;
                answer = link_groups_save(address_of groups) < 0 ? -EIO : 0;
                waterlink_group_keys_from(address_of keys, key, namespace);
                made->mark = keys.mark;
                made->expires = record->expires;
                crypto_forget(address_of keys, sizeof keys);
        }
        return answer;
}

//      The code taken back, when nobody used it.
static fn link_pair_close(p32 mark)
{
        link_groups groups;
        struct waterlink_group_keys keys;
        bipolar lock = link_peers_lock();

        //      Without the lock, or with a file that cannot be read, the file
        //      is left as it is: the code runs out by itself, and the
        //      listener drops it then.
        if (lock < 0)
                return;
        if (link_groups_for_change(address_of groups))
        {
                for (positive at = 0; at < groups.count; at++)
                {
                        waterlink_group_keys_from(address_of keys,
                                                  groups.record[at].key,
                                                  groups.record[at].namespace);
                        if ((groups.record[at].flags & LINK_GROUP_ONCE) &&
                            keys.mark == mark)
                                groups.record[at--] = groups.record[--groups.count];
                        crypto_forget(address_of keys, sizeof keys);
                }
                (void)link_groups_save(address_of groups);
        }
        link_peers_unlock(lock);
        crypto_forget(address_of groups, sizeof groups);
}

/*      The listener as it was before a code turned it on: whether it ran,
        and what the switch said, if anything. A code nobody used leaves it so,
        and not on for good. */
typedef struct
{
        p8 running;
        p8 word[16];
} link_before;

static fn link_before_take(link_before address_to before)
{
        before->word[0] = 0;
        (void)host_read_word(LINK_SWITCH_PATH, before->word, sizeof before->word);
        before->running = host_lock_owner(LINK_LOCK_PATH) > 0;
}

static fn link_before_restore(link_before address_to before)
{
        if (!before->running)
                (void)link_switch(false, false);
        if (before->word[0])
                (void)radio_write_word(LINK_SWITCH_PATH, (string_address)before->word);
        else
                (void)system_remove_at(AT_FDCWD, LINK_SWITCH_PATH, 0);
}

/*      A pair that is killed (SIGKILL, the OOM killer) cannot take its code
        back or put the listener as it was: the switch stayed on for good and
        the code lasted its five minutes with nobody waiting for it. So a
        process of its own, in a session of its own, holds the read end of a
        pipe the waiting command holds the write end of; the command writes a
        byte when it has done what it does, and an end without one is a
        command that did not, which the process then does for it. */
static bipolar link_pair_leash = -1;

static fn link_pair_guard(p32 mark, link_before address_to before,
                          string_address hinted)
{
        b32 ends[2];
        p8 done;

#if defined(MACOS)
        if (pipe(ends) < 0)
                return;
        (void)fcntl(ends[0], F_SETFD, FD_CLOEXEC);
        (void)fcntl(ends[1], F_SETFD, FD_CLOEXEC);
#else
        if (system_pipe(ends, O_CLOEXEC) < 0)
                return;
#endif
        if (host_detach((p32)ends[0], descriptors_none))
        {
                if (system_read_retry((positive)ends[0], address_of done, 1) != 1)
                {
                        link_pair_close(mark);
                        link_before_restore(before);
                        if (hinted)
                                link_hint_drop(hinted);
                }
#if defined(MACOS)
                _exit(0);
#else
                system_call_1(syscall(exit_group), 0);
#endif
        }
        system_close((bipolar)ends[0]);
        link_pair_leash = (bipolar)ends[1];
}

static fn link_pair_release(void)
{
        p8 done = 1;

        if (link_pair_leash < 0)
                return;
        system_write_all((positive)link_pair_leash, address_of done, 1);
        system_close(link_pair_leash);
        link_pair_leash = -1;
}

//      What the groups file says of this namespace's codes: closed when one was
//      used and is kept its half minute, and live while one still waits. A
//      file that cannot be read says nothing, so it is taken as live. The
//      flags of the codes it found, together, are the answer: whether one
//      turned away a machine under another name (LINK_GROUP_STRANGER), or
//      one under a name a machine here has (LINK_GROUP_TAKEN, and taken is
//      the check of that name).
static p32 link_pair_look(string_address namespace, p8 address_to closed,
                          p8 address_to live, p32 address_to taken)
{
        link_groups groups;
        p32 flags = 0;

        address_to closed = false;
        address_to live = false;
        address_to taken = 0;
        //      A look polls every quarter second with no lock held, so it reads the
        //      groups and never scrubs them (link_groups_for_show).
        if (!link_groups_for_show(address_of groups))
                address_to live = true;
        else
                for (positive at = 0; at < groups.count; at++)
                        if ((groups.record[at].flags & LINK_GROUP_ONCE) &&
                            string_equals(groups.record[at].namespace, namespace))
                        {
                                flags |= groups.record[at].flags;
                                if (groups.record[at].flags & LINK_GROUP_TAKEN)
                                        memory_copy(taken, groups.record[at].taken,
                                                    sizeof(address_to taken));
                                if (groups.record[at].flags & LINK_GROUP_DONE)
                                        address_to closed = true;
                                else
                                        address_to live = true;
                        }
        crypto_forget(address_of groups, sizeof groups);
        return flags;
}

/*      The name a code turned away because a machine here has it, from the
        check the listener kept of it: one of the machines linked before the
        code was made (only those could have had it), or none. */
static string_address link_pair_taken_name(link_pair_made address_to made,
                                           p32 taken)
{
        for (positive at = 0; at < made->had.count; at++)
                if (link_name_check((string_address)made->had.peer[at].name,
                                    WATERLINK_NAME_MAX) == taken)
                        return (string_address)made->had.peer[at].name;
        return null;
}

/*      The countdown on a terminal, once a second: the line goes back to its
        start and is written over, so the wait is one line that counts down. */
static fn link_pair_show(p64 left)
{
        string_format(log, "\r" host_label "waiting for the other machine: %p "
                           "seconds left   ", (positive)left);
        log_flush();
}

/*      A pairing's refusal opens with a tag: capitals and hyphens, a colon
        and a blank (CODE-LENGTH: wrong code length: ...), which a program
        that shows it says as it is (Settings' pairing pop-ups). The tag is
        what failed and stays; the words after it are a person's and may
        change. No tag says what the other machine did with a name or a code:
        a name is judged by its spelling alone, and the other machine says
        nothing of whether a code waits for it, so a wait that nothing
        answered says only what this machine knows of its own -- a machine it
        has linked before and where that was last heard, the address the
        person typed, and what the network said of either (NET-SUBNET,
        LISTENER-OFF, NO-ROUTE) -- and NO-ANSWER when that is nothing. */
#define LINK_TAG(tag) tag ": "

//      This machine's first IPv4 address, as the other machine would type it
//      after a code; empty when it has none.
static fn link_own_address(p8 address_to text)
{
        link_subnets subnets;

        link_subnets_read(address_of subnets);
        text[0] = 0;
        if (subnets.count)
                text[host_into(text, subnets.address[0])] = 0;
}

/*      The first words of every refusal of a code typed here that nothing
        answered, whatever is said after them. */
#define LINK_UNANSWERED "no answer: no machine answered to %s and this code in %p seconds, so none was linked"

/*
        Why a code typed here found nobody, as far as this machine can know
        it, as one tagged line. Looked at: the address typed with the code,
        or else where the machine of that name was last heard, if it is one
        this machine has linked; then whether that place is on a subnet of
        this machine's (NET-SUBNET when it is not and was not typed: neither
        multicast nor the sweep went there), and what an empty datagram to it
        brings back (LISTENER-OFF when nothing listens there, NO-ROUTE when
        there is no way there). Nothing known is NO-ANSWER, as it was: a wrong
        name or code, a code no longer waiting and a machine elsewhere look
        the same from here.
*/
static b32 link_pair_unanswered(string_address name, const link_pair_place address_to typed)
{
        link_peers peers;
        struct waterlink_peer address_to peer;
        link_subnets subnets;
        link_probe probe;
        link_probe also = {0};
        positive probes = 1;
        positive reach;
        p8 place[64];
        p8 here[LINK_SUBNETS * LINK_SUBNET_TEXT];
        positive seconds = (positive)link_pair_seconds();

        memory_zero(address_of probe, sizeof probe);
        link_peers_load(address_of peers);
        peer = link_peer_named(address_of peers, name);
        if (typed && typed->given)
        {
                memory_copy(probe.address, typed->address, 16);
                probe.port = typed->port;
        }
        else if (peer && peer->port && link_address_unicast(peer->address))
        {
                memory_copy(probe.address, peer->address, 16);
                probe.port = peer->port;
                //      A record's port can be a client's own that it was heard
                //      from: the link port is asked too, and the link is said
                //      to be off only when both are closed.
                if (peer->port != link_port())
                {
                        memory_copy(also.address, peer->address, 16);
                        also.port = link_port();
                        probes = 2;
                }
        }
        else
                return host_refuse(LINK_TAG("NO-ANSWER") LINK_UNANSWERED ". A name or code "
                                   "typed other than the other machine printed it, a code "
                                   "it no longer waits on (a code lasts five minutes, and "
                                   "moonwater link cancel there ends it), and a machine on "
                                   "another network all look the same from here, and a "
                                   "machine does not say which  next: moonwater link pair "
                                   "there, and type its name and code as it prints them; "
                                   "from another subnet or /24, which the sweep does not "
                                   "greet and multicast may not reach, its address after "
                                   "them: moonwater link %s CODE HOST\n",
                                   name, seconds, name);

        link_place_text(probe.address, probe.port, place);
        {
                link_probe both[2] = {probe, also};

                link_probe_places(both, probes, 1000000000ull);
                probe.said = both[0].said;
                if (probes == 2 && both[1].said != LINK_PROBE_CLOSED &&
                    probe.said == LINK_PROBE_CLOSED)
                        probe.said = both[1].said;
        }
        if (probe.said == LINK_PROBE_CLOSED)
                return host_refuse(LINK_TAG("LISTENER-OFF") LINK_UNANSWERED ", and %s answers "
                                   "that nothing listens on udp %p there%s: the link there is "
                                   "off  next: on %s, moonwater link on (moonwater link pair "
                                   "turns it on too), and check that its port (moonwater link "
                                   "port, there) is %p\n",
                                   name, seconds, (string_address)place, (positive)probe.port,
                                   typed && typed->given ? (string_address) "" : (string_address) ", where it was last heard",
                                   name, (positive)probe.port);
        if (probe.said == LINK_PROBE_NO_ROUTE)
                return host_refuse(LINK_TAG("NO-ROUTE") LINK_UNANSWERED ", and this machine has "
                                   "no route to %s%s  next: moonwater link doctor\n",
                                   name, seconds, (string_address)place,
                                   typed && typed->given ? (string_address) "" : (string_address) ", where it was last heard");
        link_subnets_read(address_of subnets);
        reach = link_subnet_reach(address_of subnets, probe.address);
        if (!(typed && typed->given) && reach != LINK_REACH_NEAR)
        {
                p8 host[48];
                string_address words = link_reach_words(address_of subnets, reach, here,
                                                        sizeof here);

                host[host_into(host, network_load_32(probe.address + 12))] = 0;
                return host_refuse(LINK_TAG("NET-SUBNET") LINK_UNANSWERED ". %s was last heard "
                                   "at %s, and %s (this machine: %s)  next: moonwater link %s "
                                   "CODE %s, with its address now and a code it waits on\n",
                                   name, seconds, name, (string_address)place, words,
                                   (string_address)here, name, (string_address)host);
        }
        if (typed && typed->given)
                return host_refuse(LINK_TAG("NO-ANSWER") LINK_UNANSWERED ", at %s either, "
                                   "where it was greeted directly. A name or code typed other "
                                   "than the other machine printed it, a code it no longer waits "
                                   "on, and a machine there that drops the link's port look the "
                                   "same from here  next: moonwater link pair there, and type "
                                   "its name, its code and its address as it prints them\n",
                                   name, seconds, (string_address)place);
        return host_refuse(LINK_TAG("NO-ANSWER") LINK_UNANSWERED ". %s was last heard at %s, on "
                           "a subnet of this machine's, and nothing there says its link is off. "
                           "A name or code typed other than the other machine printed it, a "
                           "code it no longer waits on, and a machine that has moved look the "
                           "same from here  next: moonwater link pair there, and type its name "
                           "and code as it prints them, with its address after them if it is "
                           "elsewhere now\n",
                           name, seconds, name, (string_address)place);
}

/*      Until a machine carrying the mark is among the ones this machine
        knows, the code has run out, or somebody stops it. The listener does
        the pairing and writes the file this reads, a few times a second.
        The listener closes the code before it writes the machine, both under
        the peers lock (nearby.c, link_pair_keep), so a closed code seen with
        no machine behind it is looked at once more with that lock had, which
        is after the listener's turn that closed it: then a closed code with
        no new machine is one used by a machine that was already linked,
        which keeps what it had, one that turned a machine away for a name a
        machine here has (TAKEN), or one whose machine the peers file did not
        take (KEPT).

        The wait ends in one of three ways, and says which: linked (0),
        expired (the code's five minutes ran out with nobody using it), or no
        answer (stopped, cancelled with link cancel, or used by a machine that
        was already linked). A code that a cancel removed is seen gone within a
        quarter of a second; one that runs out is removed by the listener. */
static b32 link_pair_wait(link_pair_made address_to made, string_address namespace,
                          link_before address_to before, p8 there,
                          const link_pair_place address_to typed)
{
        bipolar signals = link_signals_open(false);
        b32 stopped = 0;
        p8 closed = false;
        p8 live = true;
        p8 tty = stream_is_terminal(1);
        p8 strangers = false;
        p8 settled = false;
        p64 shown = 0;
        p32 seen = 0;
        p32 taken = 0;

        scope_exit(if (signals >= 0) link_signals_close(signals));
        scope_exit(link_pair_release());
        //      The place given with the code is the wait's, and goes with it.
        scope_exit(if (there) link_hint_drop(namespace));

        for (;;)
        {
                link_peers peers;
                timespec limit = {0, 250000000};
                p64 now = link_boot_seconds();

                seen = link_pair_look(namespace, address_of closed,
                                      address_of live, address_of taken);

                //      A machine had the code and gave another name than the
                //      one it is for: the listener refused it, and the wait
                //      goes on for the name, which is said here once.
                if ((seen & LINK_GROUP_STRANGER) && !strangers && made->expect[0])
                {
                        strangers = true;
                        if (tty && shown)
                                host_say(log, "\n");
                        shown = 0;
                        host_say(log, there ? host_label "refused: a machine that "
                                                         "has this code answered "
                                                         "under another name than "
                                                         "%s, and is not linked; "
                                                         "still looking for %s\n"
                                            : host_label "refused: a machine used "
                                                         "the code under another "
                                                         "name than %s, and is not "
                                                         "linked; still waiting for "
                                                         "%s\n",
                                 (string_address)made->expect,
                                 (string_address)made->expect);
                }
                link_peers_load(address_of peers);
                //      A machine this code linked: one with the mark that was
                //      not here before. The mark is the name's alone, the same
                //      for every code this machine makes, so a machine an
                //      earlier code linked carries it too, and the wait said
                //      "linked with" that one at once and left the new code
                //      open its five minutes with nobody watching.
                for (positive at = 0; at < peers.count; at++)
                        if (peers.peer[at].group == made->mark &&
                            !link_peer_keyed(address_of made->had,
                                             peers.peer[at].key))
                        {
                                if (tty && shown)
                                        host_say(log, "\n");
                                //      The name was known by another key: the
                                //      listener kept the machine under it, and
                                //      the old key went (link_peer_returned).
                                if (link_peer_named(address_of made->had,
                                                    (string_address)peers.peer[at].name))
                                        host_say(log, host_label "%s's key "
                                                      "changed; the new one "
                                                      "replaces it\n",
                                                 (string_address)peers.peer[at].name);
                                host_say(log, host_label "linked with %s: it and "
                                                         "this machine may each "
                                                         "use a terminal, "
                                                         "commands, files and "
                                                         "the log of the other\n",
                                         (string_address)peers.peer[at].name);
                                return 0;
                        }
                //      Closed, and no machine yet: the listener may be between
                //      the two writes it makes under the peers lock. With the
                //      lock had once, its turn is over, and the next look is
                //      the last.
                if (closed && !settled)
                {
                        link_peers_unlock(link_peers_lock());
                        settled = true;
                        continue;
                }
                if (closed || !live || now >= made->expires)
                        break;
                if (tty && now != shown)
                {
                        link_pair_show(made->expires - now);
                        shown = now;
                }
                if (signals < 0)
                        host_pause(250000000);
                else
                {
                        (void)link_wait_readable(signals, address_of limit);
                        link_signals_take(signals, address_of stopped);
                        if (stopped)
                                break;
                }
        }

        if (tty && shown)
                host_say(log, "\n");
        //      The code goes before the listener does, as the leash's process
        //      does it: putting the switch back waits up to three seconds for
        //      the listener to stop, and a code that was stopped, cancelled or
        //      out of time still opened for a machine for all of them. A code
        //      a machine used is closed already, and kept its half minute.
        if (!closed)
                link_pair_close(made->mark);
        link_before_restore(before);
        //      Five ways a wait ends, and each says which, with its own next
        //      step: used (above), refused (a machine had the code and was
        //      already linked, or gave a name a machine here has), stopped,
        //      cancelled, or expired.
        if (closed && (seen & LINK_GROUP_TAKEN))
        {
                string_address name = link_pair_taken_name(made, taken);

                if (!name)
                        name = (string_address) "NAME";
                return there ? host_refuse("refused: %s answered with this code, but "
                                           "the machine called %s here is switched "
                                           "off or blocked, and is kept as it was; "
                                           "already linked, forget it first  next: "
                                           "moonwater link remove %s, then link %s "
                                           "CODE again\n",
                                           name, name, name, name)
                             : host_refuse("refused: a machine used the code under "
                                           "the name %s, which a machine linked here "
                                           "already has; %s is kept as it was, and "
                                           "nothing was linked: already linked, "
                                           "forget it first  next: moonwater link "
                                           "remove %s, then pair again, or moonwater "
                                           "link pair %s to give %s its new key\n",
                                           name, name, name, name, name);
        }
        if (closed && (seen & LINK_GROUP_KEPT))
                return host_refuse("refused: a machine used the code, but %s could "
                                   "not be written, so it is not linked, and the "
                                   "code is spent  next: moonwater link doctor, "
                                   "then pair again\n",
                                   LINK_PEERS_PATH);
        if (closed)
                return host_refuse(LINK_TAG("ALREADY-LINKED") "refused: a machine used the code, but it is "
                                   "already linked, and keeps what it may do  "
                                   "next: moonwater link shows it\n");
        if (stopped)
                return there ? host_refuse(LINK_TAG("STOPPED") "no answer: stopped before the other "
                                           "machine answered, and this machine "
                                           "looks for it no more  next: moonwater "
                                           "link NAME CODE again, while the other "
                                           "machine still waits\n")
                             : host_refuse(LINK_TAG("STOPPED") "no answer: stopped before a machine "
                                           "used the code, and the code no longer "
                                           "works  next: moonwater link pair makes "
                                           "another\n");
        if (!live && link_boot_seconds() < made->expires)
                return there ? host_refuse(LINK_TAG("CANCELLED") "no answer: moonwater link cancel ended "
                                           "the wait before the other machine "
                                           "answered, and this machine looks for it "
                                           "no more  next: moonwater link NAME CODE "
                                           "again, while the other machine still "
                                           "waits\n")
                             : host_refuse(LINK_TAG("CANCELLED") "no answer: moonwater link cancel ended "
                                           "the wait before a machine used the "
                                           "code, and the code no longer works  "
                                           "next: moonwater link pair makes "
                                           "another\n");
        //      The machine that typed NAME CODE did not make the code: what
        //      it can say is that nothing answered, and not whose fault. A
        //      wrong code, a wrong name, a machine that is not waiting, and
        //      one on another network look alike from here, and the other
        //      machine says nothing of which to anyone, so none is guessed.
        if (there)
                return link_pair_unanswered(namespace, typed);
        //      This machine keeps no record of a try it refused, so the one
        //      thing an expiry can say is that nobody got the code through,
        //      and how a machine the sweep did not reach gets it through.
        {
                p8 own[48];

                link_own_address(own);
                return host_refuse(LINK_TAG("EXPIRED") "expired: nobody used the code in %p seconds, so no "
                                   "machine was linked. This machine keeps no record of a "
                                   "try it refused, so it cannot say whether one came  "
                                   "next: moonwater link pair, and type the code as it is "
                                   "printed; from outside this machine's /24, which the "
                                   "sweep does not greet and multicast may not reach, with "
                                   "this machine's address after it: moonwater link %s "
                                   "CODE %s\n",
                                   (positive)link_pair_seconds(), namespace,
                                   own[0] ? (string_address)own : (string_address) "HOST");
        }
}

//      The code in the groups file and the listener on, or why not.
static b32 link_pair_start(string_address namespace, p8 address_to code,
                           string_address expect, p8 there,
                           link_pair_made address_to made,
                           link_before address_to before)
{
        bipolar opened;

        memory_zero(made->expect, sizeof made->expect);
        if (expect)
                string_copy_bounded((string_address)made->expect, expect,
                                    sizeof made->expect);
        //      Before the code exists, so nothing it links is among them.
        link_peers_load(address_of made->had);
        opened = link_pair_open(namespace, code, expect, there, made);

        if (opened == LINK_PAIR_WAITING)
        {
                p64 now = link_boot_seconds();
                p64 left = made->expires > now ? made->expires - now : 0;

                return host_refuse(LINK_TAG("CODE-WAITING") "a code for %s is already waiting, %p seconds "
                                   "left: moonwater link cancel ends that wait, "
                                   "then pair again\n",
                                   namespace, (positive)left);
        }
        if (opened == -ENOSPC)
                return host_refuse(LINK_TAG("GROUPS-FULL") "this machine is in 8 groups already\n");
        if (opened == -ENOLCK)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        if (opened == -ENODATA)
                return host_refuse(LINK_TAG("GROUPS-UNREADABLE") "%s could not be read: %s\n",
                                   LINK_GROUPS_PATH, link_unread_why());
        if (opened < 0)
                return host_refuse(LINK_TAG("GROUPS-UNWRITABLE") "%s could not be written\n", LINK_GROUPS_PATH);
        //      The leash first: starting the listener waits up to three seconds,
        //      and a command killed in them left the code in the file and the
        //      switch on, with nothing to take either back.
        link_before_take(before);
        link_pair_guard(made->mark, before, there ? namespace : null);
        if (!link_switch(true, false))
                return 0;
        link_pair_close(made->mark);
        link_before_restore(before);
        link_pair_release();
        //      The listener said why above; this is the pairing's tag of it.
        return host_refuse(LINK_TAG("LISTENER-OFF") "the listener could not be turned on, so the "
                                                    "code was taken back\n");
}

//      The symbols a code is typed as: all but the hyphens and spaces that may
//      be put among them, which are not counted.
static positive link_code_symbols(string_address text)
{
        positive length = string_length(text);

        return length - memory_count(text, length, '-') -
               memory_count(text, length, ' ');
}

static p8 link_has_route(void)
{
        return (discovery_lan_reach() & DISCOVERY_LAN_ROUTE) != 0;
}

static b32 link_pair_here(string_address expect)
{
        p8 name[WATERLINK_NAME_MAX];
        p8 code[LINK_CODE_LENGTH + 1];
        p8 said[LINK_CODE_TEXT];
        b32 refused;
        p8 only[WATERLINK_NAME_MAX];
        link_pair_made made;
        link_before before;

        scope_exit(crypto_forget(code, sizeof code); crypto_forget(said, sizeof said));
        //      Names are lowercase on both machines. One too long for a name
        //      is refused, and not cut to its first 31 characters and paired
        //      as those: the code would then admit the machine with that
        //      shorter name, which is not the one typed.
        if (expect && string_length(expect) >= WATERLINK_NAME_MAX)
                return host_refuse(LINK_TAG("NAME-UNKNOWN") "%s is not a machine name\n", expect);
        if (expect)
        {
                link_fold_name(expect, only);
                expect = (string_address)only;
        }
        if (expect && !link_name_good(expect))
                return host_refuse(LINK_TAG("NAME-UNKNOWN") "%s is not a machine name\n", expect);

        //      What peers will call this machine, which is what the other
        //      one types; a machine called by one of link's own words is
        //      told how to be called something else.
        link_machine_name(name);
        if (!link_name_good((string_address)name))
                return host_refuse(LINK_TAG("NAME-UNUSABLE") "%s is not a name to link by: moonwater name "
                                   "NEW gives one that is\n",
                                   (string_address)name);
        return_if(!link_code_make(code), host_fail(LINK_TAG("NO-RANDOMNESS") "randomness", -EIO));

        refused = link_pair_start((string_address)name, code, expect, false,
                                  address_of made, address_of before);
        if (refused)
        {
                crypto_forget(code, sizeof code);
                return refused;
        }

        //      The name the other machine is given is this machine's own, in
        //      full, so it is typed as it is printed here.
        link_code_text(code, said);
        host_say(log, host_label "code %s; this machine is called %s\n",
                 (string_address)said, (string_address)name);
        if (expect)
                host_say(log, host_label "only the machine called %s may use it\n",
                         (string_address)expect);
        host_say(log, host_label "on the other machine, run: moonwater link %s %s\n",
                 (string_address)name, (string_address)said);
        //      Multicast and the sweep reach this machine's subnets alone; a
        //      machine elsewhere is told where this one is, with the code.
        {
                p8 own[48];

                link_own_address(own);
                if (own[0])
                        host_say(log, host_label "from outside this machine's /24, which "
                                                 "the sweep does not greet and multicast may "
                                                 "not reach: moonwater link %s %s %s\n",
                                 (string_address)name, (string_address)said,
                                 (string_address)own);
        }
        host_say(log, host_label "waiting five minutes for it; the code runs out "
                                 "after %p seconds, and moonwater link cancel ends "
                                 "the wait\n",
                 (positive)link_pair_seconds());
        crypto_forget(code, sizeof code);
        return link_pair_wait(address_of made, (string_address)name,
                              address_of before, false, null);
}

/*      Said by each refusal that comes before anything is sent: the other
        machine is not reached, so a person is not left to wonder whether it
        was. */
#define LINK_UNSENT "nothing was sent, so the other machine was not reached"

/*      A typed word as a refusal says it back: itself while it is short and
        printable, else only that it was a word, so escape codes in a name or
        a megabyte in a code are never written to the terminal. */
static string_address link_typed_shown(string_address text, positive most)
{
        positive length = string_length(text);

        for (positive at = 0; at < length; at++)
                if ((p8)text[at] < 32 || (p8)text[at] > 126)
                        return (string_address) "that word";
        return length > most ? (string_address) "that word" : text;
}

/*
        link NAME CODE [HOST[:PORT]]: the code the machine called NAME printed,
        and, from a subnet multicast and the sweep do not reach, where it is.
        HOST is judged with the name and the code, before anything is sent
        (link_hint_parse); the listener greets it with the code besides the
        network for as long as the code waits (nearby.c, link_hint_take), and
        nothing keeps it after: the machine is kept, as any is, where its
        greeting came from, and only when the code is used.
*/
static b32 link_pair_there(string_address typed_name, string_address typed,
                           string_address host)
{
        p8 code[LINK_CODE_LENGTH + 1];
        p8 name[WATERLINK_NAME_MAX];
        p8 own[WATERLINK_NAME_MAX];
        p8 transport[16];
        positive symbols = link_code_symbols(typed);
        link_pair_made made;
        b32 refused;
        link_before before;
        link_pair_place place = {0};

        scope_exit(crypto_forget(code, sizeof code));
        //      The name, the code and the route are judged here, before
        //      anything goes on the air: a refusal that comes after the wait
        //      says nothing of what was wrong with them.
        if (string_length(typed_name) >= WATERLINK_NAME_MAX)
                return host_refuse(LINK_TAG("NAME-UNKNOWN") "unknown name: %s is not a machine name; "
                                   "letters, digits, . - _, up to 31; " LINK_UNSENT "\n",
                                   link_typed_shown(typed_name,
                                                    WATERLINK_NAME_MAX - 1));
        link_fold_name(typed_name, name);
        if (!link_name_good((string_address)name))
                return host_refuse(LINK_TAG("NAME-UNKNOWN") "unknown name: %s is not a machine name; "
                                   "letters, digits, . - _, up to 31, and not one "
                                   "of the words link uses; " LINK_UNSENT "\n",
                                   link_typed_shown(typed_name,
                                                    WATERLINK_NAME_MAX - 1));
        link_machine_name(own);
        if (string_equals((string_address)own, (string_address)name))
                return host_refuse(LINK_TAG("NAME-SELF") "%s is this machine's own name; " LINK_UNSENT "\n",
                                   (string_address)name);
        if (symbols != LINK_CODE_LENGTH)
                return host_refuse(LINK_TAG("CODE-LENGTH") "wrong code length: %s has %p symbols, and a code "
                                   "has %p, as moonwater link pair prints it: "
                                   "abcd-efgh; " LINK_UNSENT "\n",
                                   link_typed_shown(typed, 2 * LINK_CODE_LENGTH),
                                   (positive)symbols,
                                   (positive)LINK_CODE_LENGTH);
        if (!link_code_clean(typed, code))
                return host_refuse(LINK_TAG("CODE-REJECTED") "code not accepted: %s has a character that no "
                                   "code uses; a code is letters and digits, and "
                                   "no u. Copy it again from moonwater link pair; "
                                   LINK_UNSENT "\n",
                                   link_typed_shown(typed, 2 * LINK_CODE_LENGTH));
        //      The code is in /proc/PID/cmdline for the five minutes this
        //      waits, which every user reads below the locked tier, and it
        //      opens every grant a code gives: wiped, as a group's secret is.
        crypto_forget(typed, string_length(typed));
        if (host)
        {
                positive wrong = link_hint_parse(host, place.address, address_of place.port);

                if (wrong == LINK_HINT_BAD_PORT)
                        return host_refuse(LINK_TAG("HOST-REJECTED") "not an address: %s has no port "
                                           "1 to 65535 after its colon; give HOST or HOST:PORT, "
                                           "as 192.168.1.20:%p; " LINK_UNSENT "\n",
                                           link_typed_shown(host, 64), (positive)LINK_PORT);
                if (wrong == LINK_HINT_NOT_ONE)
                        return host_refuse(LINK_TAG("HOST-REJECTED") "not an address: %s is not one "
                                           "machine's address (no 0.0.0.0, multicast or "
                                           "broadcast); " LINK_UNSENT "\n",
                                           link_typed_shown(host, 64));
                if (wrong)
                        return host_refuse(LINK_TAG("HOST-REJECTED") "not an address: %s is not an "
                                           "IP address; give the other machine's address in "
                                           "digits (192.168.1.20, 192.168.1.20:%p or "
                                           "[fe80::1]:%p), as a name is not looked up; "
                                           LINK_UNSENT "\n",
                                           link_typed_shown(host, 64), (positive)LINK_PORT,
                                           (positive)LINK_PORT);
                place.given = true;
        }
        host_read_word(LINK_TRANSPORT_PATH, transport, sizeof transport);
        if (!string_equals((string_address)transport, "modem") && !link_has_route())
                return host_refuse(LINK_TAG("NO-ROUTE") "peer not reachable: this machine has no route to "
                                   "a network, so %s cannot be reached from here; "
                                   LINK_UNSENT ". moonwater link doctor says why\n",
                                   (string_address)name);

        //      The code is for the machine typed and no other: one that holds
        //      it and answers under another name (a third machine that has
        //      the code too) is refused, as the waiting side refuses a name
        //      link pair NAME did not name. The name it answers under is the
        //      one sealed in its greeting, which only a holder of the code
        //      could seal (nearby.c, link_pair_keep).
        refused = link_pair_start((string_address)name, code,
                                  (string_address)name, true, address_of made,
                                  address_of before);
        crypto_forget(code, sizeof code);
        if (refused)
                return refused;

        //      The code is this name's one wait now (another is refused as
        //      CODE-WAITING), so the place handed for it, or one a wait
        //      that was killed left, is this wait's to set or take away.
        if (place.given && link_hint_hand((string_address)name, place.address, place.port))
        {
                host_say(log, host_label "the listener could not be handed the "
                                         "address to greet; looking on this "
                                         "network alone\n");
                place.given = false;
        }
        if (!place.given)
                link_hint_drop((string_address)name);

        if (place.given)
        {
                p8 shown[64];
                link_subnets subnets;
                link_probe probe = {0};

                link_place_text(place.address, place.port, shown);
                link_subnets_read(address_of subnets);
                host_say(log, host_label "looking for %s on this network and at %s%s, "
                                         "for five minutes at most; the code runs out "
                                         "after %p seconds\n",
                         (string_address)name, (string_address)shown,
                         link_subnet_reach(address_of subnets, place.address) == LINK_REACH_NEAR
                             ? (string_address) ""
                             : (string_address) ", which the sweep does not reach, greeted there directly",
                         (positive)link_pair_seconds());
                //      What the place says at once, so a wait that cannot
                //      be answered there is known now and not in five minutes.
                memory_copy(probe.address, place.address, 16);
                probe.port = place.port;
                link_probe_places(address_of probe, 1, 300000000ull);
                if (probe.said == LINK_PROBE_CLOSED)
                        host_say(log, host_label "%s answers that nothing listens on udp "
                                                 "%p there: is that %s's address and link "
                                                 "port? still looking\n",
                                 (string_address)shown, (positive)place.port,
                                 (string_address)name);
                else if (probe.said == LINK_PROBE_NO_ROUTE)
                        host_say(log, host_label "this machine has no route to %s; still "
                                                 "looking on this network\n",
                                 (string_address)shown);
        }
        else
        {
                link_peers peers;
                struct waterlink_peer address_to known;
                link_subnets subnets;

                host_say(log, host_label "looking for %s on this network, for five "
                                         "minutes at most; the code runs out after %p "
                                         "seconds\n",
                         (string_address)name, (positive)link_pair_seconds());
                //      A machine linked before, last heard on a subnet that
                //      nothing here reaches, is said at once with the way
                //      around it, and not only when the wait is over.
                link_peers_load(address_of peers);
                known = link_peer_named(address_of peers, (string_address)name);
                link_subnets_read(address_of subnets);
                if (known && known->port && link_address_unicast(known->address) &&
                    link_subnet_reach(address_of subnets, known->address) != LINK_REACH_NEAR)
                {
                        p8 shown[64];
                        p8 host_text[24];
                        p8 here[LINK_SUBNETS * LINK_SUBNET_TEXT];
                        string_address words = link_reach_words(
                                address_of subnets,
                                link_subnet_reach(address_of subnets, known->address),
                                here, sizeof here);

                        link_place_text(known->address, known->port, shown);
                        host_text[host_into(host_text, network_load_32(known->address + 12))] = 0;
                        host_say(log, host_label "%s was last heard at %s, and %s (NET-SUBNET; "
                                                 "this machine: %s): if it is there now, stop "
                                                 "this and run moonwater link %s CODE %s\n",
                                 (string_address)name, (string_address)shown, words,
                                 (string_address)here, (string_address)name,
                                 (string_address)host_text);
                }
        }
        return link_pair_wait(address_of made, (string_address)name,
                              address_of before, true, address_of place);
}

/*      The codes this machine has waiting, cleared: a pairing that is waiting
        ends with no answer, and the switch goes back as it was, which the
        waiting command does when it sees its code gone. A code that was taken
        keeps its half minute, as the listener keeps it. */
static b32 link_cancel(void)
{
        link_groups groups;
        positive cleared = 0;
        bipolar lock = link_peers_lock();

        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        if (!link_groups_for_change(address_of groups))
        {
                link_peers_unlock(lock);
                return host_refuse("%s could not be read: %s\n",
                                   LINK_GROUPS_PATH, link_unread_why());
        }
        for (positive at = 0; at < groups.count;)
                if ((groups.record[at].flags & LINK_GROUP_ONCE) &&
                    !(groups.record[at].flags & LINK_GROUP_DONE))
                {
                        groups.record[at] = groups.record[--groups.count];
                        cleared++;
                }
                else
                        at++;
        if (cleared && link_groups_save(address_of groups) < 0)
        {
                link_peers_unlock(lock);
                crypto_forget(address_of groups, sizeof groups);
                return host_refuse("%s could not be written\n", LINK_GROUPS_PATH);
        }
        link_peers_unlock(lock);
        crypto_forget(address_of groups, sizeof groups);
        if (!cleared)
                host_say(log, host_label "no code is waiting\n");
        else
                host_say(log, host_label "%p code%s cleared: a wait for one ends with "
                                         "no answer\n",
                         (positive)cleared, cleared == 1 ? "" : "s");
        return 0;
}

// Whether a name is a machine this one is linked with.
static p8 link_known(string_address name)
{
        link_peers peers;

        link_peers_load(address_of peers);
        return link_peer_named(address_of peers, name) != null;
}

/*
        moonwater link paths: the ways in this machine has, and where each
        machine linked was last heard. The local addresses and the public
        mapping are what the network's discovery kept (src/net/discovery.c,
        `moonwater network discovery`), read and never asked of the network
        here. Settings' Waterlink rows read this page, a row a line.
*/
//      Where each machine linked was last heard: its record's place, then
//      the others the listener kept for it, each with its age.
static fn link_paths_places(string_address prefix)
{
        link_peers peers;
        link_places places;
        positive shown = 0;

        link_peers_load(address_of peers);
        link_places_load(address_of places);
        string_format(log, "%splaces", prefix);
        for (positive at = 0; at < peers.count; at++)
        {
                struct waterlink_peer address_to peer = peers.peer + at;
                p8 place[64];
                p8 ago[32];

                if (!link_address_unicast(peer->address))
                        continue;
                link_place_text(peer->address, peer->port, place);
                string_format(log, "%s %s %s", shown++ ? ";" : "",
                              (string_address)peer->name, (string_address)place);
                for (positive seen = 0; seen < places.count; seen++)
                {
                        if (link_place_is_route(places.place + seen) ||
                            !crypto_same(places.place[seen].key, peer->key, 32) ||
                            link_place_same(places.place[seen].address,
                                            places.place[seen].port,
                                            peer->address, peer->port))
                                continue;
                        link_place_text(places.place[seen].address,
                                        places.place[seen].port, place);
                        discovery_ago(places.place[seen].seen, ago);
                        string_format(log, ", %s %s", (string_address)place,
                                      (string_address)ago);
                }
        }
        string_format(log, "%s\n", shown ? "" : " none: no machine linked has "
                                                "been heard yet");
}

static fn link_paths_report(const discovery_settings address_to settings,
                            const discovery_found address_to found,
                            const discovery_here address_to here,
                            string_address prefix)
{
        positive first = found->answered & 1 ? 0 : 1;
        positive mine = 0;
        p8 text[48];

        for (positive at = 0; at < here->owns; at++)
                mine += here->own[at].scope != NET_SCOPE_LOOPBACK;
        string_format(log, "%spaths udp %p on %p local address%s", prefix,
                      (positive)link_port(), mine, mine == 1 ? "" : "es");
        //      The local network's two switches (discovery_lan_allowed).
        if ((settings->ask & DISCOVERY_ASK_ANNOUNCE) && (settings->ask & DISCOVERY_ASK_LISTEN))
                string_format(log, "; multicast discovery on the network");
        else if (settings->ask & (DISCOVERY_ASK_ANNOUNCE | DISCOVERY_ASK_LISTEN))
                string_format(log, "; multicast discovery on the network, %s only",
                              settings->ask & DISCOVERY_ASK_LISTEN ? "listening" : "announcing");
        if (found->answered)
        {
                discovery_address_text(found->mapped[first], text);
                string_format(log, "; public %s:%p, %s", (string_address)text,
                              (positive)found->mapped_port[first],
                              found->nat == DISCOVERY_NAT_INDEPENDENT ||
                                      found->nat == DISCOVERY_NAT_NONE
                                  ? "a hole can be punched"
                                  : "no hole can be punched yet");
        }
        string_format(log, "\n");
        link_paths_places(prefix);
}

static b32 link_paths_verb(void)
{
        discovery_settings settings;
        discovery_found found;
        discovery_here here;

        discovery_settings_read(address_of settings);
        discovery_found_read(address_of found);
        discovery_here_read(address_of here);
        link_paths_report(address_of settings, address_of found, address_of here, "");
        return 0;
}

/*      link doctor's checks: read only. The listener's state and the port
        are read; the addresses and their subnets come from the same walk the
        network setup uses; the route is a connect that sends nothing;
        discovery is one multicast join on a socket closed again; a machine
        linked that the running listener has not heard is sent one empty
        datagram, which asks nothing and carries nothing, to see whether its
        port is closed (link_probe_places). No pairing request is sent.
        After the checks the network's discovery looks again at how the
        machine is reached, as far as its switches allow (moonwater network
        discovery refresh), and the link says its paths. */
#define LINK_DOCTOR_CHECKS "seven"

/*
        The machines linked, against this machine's subnets and the network.
        One last heard outside every /24 around this machine's addresses is
        NET-SUBNET (link_subnet_reach): a code's sweep does not reach it, and
        multicast and a group's greeting may not (on no subnet of this
        machine's, do not), so a code pairs with it for certain only by its
        address. One the running listener has not heard since it started is
        asked with an empty datagram at its last address, and at the link
        port there too when the record's port is another (a client's own it
        was heard from): both closed is LISTENER-OFF, no way there NO-ROUTE.
        Warnings, not failures: a session goes to a machine's address on
        whatever subnet it is. The warnings said.
*/
static positive link_doctor_machines(bipolar owner, const link_subnets address_to subnets)
{
        link_peers peers;
        link_state state;
        link_probe probes[2 * LINK_PEERS_MAX];
        positive asked[2 * LINK_PEERS_MAX];
        positive count = 0;
        positive warned = 0;
        positive addressed = 0;
        positive reach;
        p8 here[LINK_SUBNETS * LINK_SUBNET_TEXT];
        p8 running = link_state_read(owner, address_of state);

        link_peers_load(address_of peers);
        for (positive at = 0; at < peers.count; at++)
        {
                struct waterlink_peer address_to peer = peers.peer + at;
                p8 place[64];

                if ((peer->flags & WATERLINK_PEER_OFF) || !peer->port ||
                    !link_address_unicast(peer->address))
                        continue;
                addressed++;
                link_place_text(peer->address, peer->port, place);
                reach = link_subnet_reach(subnets, peer->address);
                if (reach != LINK_REACH_NEAR)
                {
                        p8 host[24];
                        string_address words = link_reach_words(subnets, reach, here, sizeof here);

                        host[host_into(host, network_load_32(peer->address + 12))] = 0;
                        warned++;
                        string_format(log, "  warn  NET-SUBNET: %s was last heard at %s, and %s "
                                           "(this machine: %s)\n"
                                           "        fix: moonwater link %s CODE %s pairs with it "
                                           "by its address; moonwater link %s goes to that "
                                           "address as it is\n",
                                      (string_address)peer->name, (string_address)place, words,
                                      (string_address)here, (string_address)peer->name,
                                      (string_address)host, (string_address)peer->name);
                }
                if (!running || link_peer_heard(peer, address_of state))
                        continue;
                memory_zero(probes + count, sizeof probes[0]);
                memory_copy(probes[count].address, peer->address, 16);
                probes[count].port = peer->port;
                asked[count++] = at;
                if (peer->port != link_port())
                {
                        memory_zero(probes + count, sizeof probes[0]);
                        memory_copy(probes[count].address, peer->address, 16);
                        probes[count].port = link_port();
                        asked[count++] = at;
                }
        }
        for (positive at = 0; at < count; at += LINK_PROBES)
                link_probe_places(probes + at, count - at < LINK_PROBES ? count - at : LINK_PROBES,
                                  1000000000ull);
        for (positive at = 0; at < count;)
        {
                struct waterlink_peer address_to peer = peers.peer + asked[at];
                p8 said = probes[at].said;
                p8 place[64];

                //      The record's port and the link port, when the two differ:
                //      off only when both are closed.
                if (at + 1 < count && asked[at + 1] == asked[at])
                {
                        if (said == LINK_PROBE_CLOSED && probes[at + 1].said != LINK_PROBE_CLOSED)
                                said = probes[at + 1].said;
                        at++;
                }
                at++;
                link_place_text(peer->address, peer->port, place);
                if (said == LINK_PROBE_CLOSED)
                {
                        warned++;
                        string_format(log, "  warn  LISTENER-OFF: %s, not heard since the listener "
                                           "started, answers at %s that nothing listens on its "
                                           "port: its link is off\n"
                                           "        fix: on %s, moonwater link on\n",
                                      (string_address)peer->name, (string_address)place,
                                      (string_address)peer->name);
                }
                else if (said == LINK_PROBE_NO_ROUTE)
                {
                        warned++;
                        string_format(log, "  warn  NO-ROUTE: %s was last heard at %s, and this "
                                           "machine has no route there now\n"
                                           "        fix: join the network it is on, or moonwater "
                                           "link add %s KEY HOST with where it is now\n",
                                      (string_address)peer->name, (string_address)place,
                                      (string_address)peer->name);
                }
        }
        if (!warned)
                string_format(log, addressed ? "  pass  machines: each one linked was last heard "
                                               "where multicast and a code's sweep reach\n"
                                             : "  pass  machines: none linked has an address "
                                               "to judge yet\n");
        crypto_forget(address_of peers, sizeof peers);
        return warned;
}

/*      Each group's key fingerprint, to hold against another member's or a
        stick's build, and GROUP-KEY for each place that announces a link
        listener and has not answered the group (link_group_silent_say). The
        warnings said. */
static positive link_doctor_groups(bipolar owner)
{
        link_groups groups;
        struct link_silent silent[LINK_SILENT];
        positive silent_count = owner > 0 ? link_silent_load(silent) : 0;
        positive warned = 0;
        positive shown = 0;

        if (!link_groups_for_show(address_of groups))
                return 0;
        for (positive g = 0; g < groups.count; g++)
        {
                p8 fingerprint[WATERLINK_GROUP_FINGERPRINT_TEXT];

                if (groups.record[g].flags & LINK_GROUP_ONCE)
                        continue;
                if (!shown++)
                        string_format(log, "  groups (a member with the same key says the same "
                                           "fingerprint; a stick's is its build's stamp line):\n");
                waterlink_group_fingerprint(groups.record[g].key, fingerprint);
                string_format(log, "        %s: key fingerprint %s\n",
                              (string_address)groups.record[g].namespace,
                              (string_address)fingerprint);
                warned += link_group_silent_say("  warn  ", groups.record[g].namespace,
                                                link_group_mark(groups.record[g].namespace),
                                                (string_address)fingerprint, silent,
                                                silent_count);
        }
        crypto_forget(address_of groups, sizeof groups);
        return warned;
}

/*      Whether the port is free to take: a socket bound to it, closed again. */
static b32 link_doctor_port_free(void)
{
        bipolar handle = link_socket_open(link_port(), true);

        if (handle < 0)
                return false;
        socket_close((b32)handle);
        return true;
}

/*      Which carriers there are here, and which one each peer the listener
        has open is on: said, not counted among the checks. */
static fn link_doctor_carriers(bipolar owner, positive port)
{
        link_state state;
        positive shown = 0;
        p8 carrier = link_carrier(0);
        p8 proxy[96];
        discovery_settings settings;

        discovery_settings_read(address_of settings);
        string_format(log, "  carriers (moonwater link transport %s):\n",
                      link_carrier_names[carrier]);
        string_format(log, "        udp %p: %s\n", port,
                      carrier == LINK_CARRIER_TCP ? (string_address) "the listener's; a client run dials tcp"
                                                  : (string_address) "yes");
        if (carrier == LINK_CARRIER_NETWORK)
                string_format(log, "        tcp: no; moonwater link transport tcp or auto "
                                   "listens on tcp %p and dials over it\n",
                              port);
        else
                string_format(log, "        tcp %p: %s, and %s\n", port,
                              owner > 0 ? (string_address) "the listener takes connections"
                                        : (string_address) "the listener takes connections once it is on",
                              carrier == LINK_CARRIER_TCP
                                      ? (string_address) "a client dials over tcp"
                                      : (string_address) "a client dials over tcp when udp is not answered in a second");
        if (discovery_proxy(address_of settings, proxy, sizeof proxy))
                string_format(log, "        proxy %s: a tcp dial goes through its CONNECT "
                                   "(moonwater network proxy off, or NO_PROXY=*, goes around it)\n",
                              (string_address)proxy);
        else
                string_format(log, "        proxy: none, a tcp dial goes straight there\n");
        link_bluetooth_doctor();

        if (!link_state_read(owner, address_of state))
                return;
        for (positive at = 0; at < state.open_count && at < LINK_SESSIONS; at++)
        {
                link_open_entry address_to open = state.open + at;

                open->name[WATERLINK_NAME_MAX - 1] = 0;
                open->carrier[sizeof open->carrier - 1] = 0;
                if (!link_name_good((string_address)open->name))
                        continue;
                if (!shown++)
                        string_format(log, "        peers the listener has open:\n");
                string_format(log, "          %s over %s\n", (string_address)open->name,
                              open->carrier[0] ? (string_address)open->carrier
                                               : (string_address) "udp");
        }
}

/*      The checks print the words the status line prints, for the same state
        of the same thing, so a check and the status cannot disagree. */
/*      What the running listener did with each initiation and greeting that
        came since it started (link_drops): how many it took, and each reason
        it dropped some for, with the last place, the carrier and when. The
        drops are warnings, a line each; nothing at all come is one too. */
static const string_address link_drop_words[LINK_DROPS] = {
    "not a datagram of the link's (another program's traffic on this port, or a mangled one)",
    "to no key held here: another machine's key, or a code or group secret that is not this "
    "machine's (a code typed wrong, or for another machine; a group with another key)",
    "it passed the gate and its handshake did not open (a damaged or forged one)",
    "from a key no machine linked here has (link remove there and pair again, or link add)",
    "from a machine switched off or blocked here (moonwater link on NAME)",
    "older than one already taken from the same key (a copy played back, or a clock that went back)",
    "a greeting whose clock is more than an hour from this machine's (set the clock there)",
    "a greeting the code or group would not keep: a name the code does not wait for, or one taken "
    "here by another key (moonwater link remove NAME, then pair again)",
    "answered with a cookie, under load: the next try carries it",
    "no session free for it: every one is in use",
};

static positive link_doctor_drops(bipolar owner, positive port)
{
        link_state state;
        link_drops address_to drops = address_of state.drops;
        positive warned = 0;
        positive total = 0;
        p8 since[32];

        if (!link_state_read(owner, address_of state))
                return 0;
        discovery_ago(drops->since, since);
        for (positive at = 0; at < LINK_DROPS; at++)
                total += drops->count[at];
        string_format(log, "  greetings and initiations (since the listener started, %s):\n",
                      (string_address)since);
        string_format(log, "        taken: %p greeting%s of a code or group, %p initiation%s of a session\n",
                      (positive)drops->greeted, drops->greeted == 1 ? "" : "s",
                      (positive)drops->opened, drops->opened == 1 ? "" : "s");
        if (!total && !drops->greeted && !drops->opened)
        {
                string_format(log, "  warn  nothing came: no greeting or initiation reached udp or tcp "
                                   "%p since the listener started; one sent to another port or address, "
                                   "or one the network drops on the way, never arrives here\n"
                                   "        fix: on the other machine, moonwater link doctor; from it, "
                                   "this machine's address and link port %p\n",
                              port, port);
                return 1;
        }
        for (positive at = 0; at < LINK_DROPS; at++)
        {
                p8 place[64];
                p8 when[32];

                if (!drops->count[at])
                        continue;
                link_place_text(drops->last[at].address, drops->last[at].port, place);
                discovery_ago(drops->last[at].at, when);
                string_format(log, "  warn  dropped %p %s: %s; the last from %s over %s, %s\n",
                              (positive)drops->count[at], link_drop_tags[at], link_drop_words[at],
                              (string_address)place, drops->last[at].tcp ? "tcp" : "udp",
                              (string_address)when);
                warned++;
        }
        if (!warned)
                string_format(log, "        dropped: none\n");
        return warned;
}

static b32 link_doctor(void)
{
        bipolar owner = host_lock_owner(LINK_LOCK_PATH);
        positive failed = 0;
        positive warned = 0;
        positive port = (positive)link_port();
        positive listener = link_listener_status(owner);
        positive reach = discovery_lan_reach();
        link_subnets subnets;
        p8 text[LINK_SUBNETS * LINK_SUBNET_TEXT];

        if (listener == LINK_LISTENER_ON || listener == LINK_LISTENER_BY_HAND)
                string_format(log, "  pass  listener: %s\n",
                              (string_address)link_listener_names[listener]);
        else
        {
                failed++;
                string_format(log, "  fail  listener: %s\n"
                                   "        fix: %s\n",
                              (string_address)link_listener_names[listener],
                              (string_address)link_listener_next[listener]);
        }

        if (owner > 0)
                string_format(log, "  pass  udp %p: the listener has it\n", port);
        else if (link_doctor_port_free())
                string_format(log, "  pass  udp %p: free for the listener\n", port);
        else
        {
                failed++;
                string_format(log, "  fail  udp %p: another program has it\n"
                                   "        fix: moonwater link port N, for a N that "
                                   "is free, then moonwater link on\n",
                              port);
        }

        link_subnets_read(address_of subnets);
        if (subnets.count)
        {
                link_subnets_text(address_of subnets, true, false, text, sizeof text);
                string_format(log, "  pass  addresses: %s\n", (string_address)text);
                link_subnets_text(address_of subnets, false, false, text, sizeof text);
                string_format(log, "  pass  subnets: %s, which multicast discovery reaches as "
                                   "far as the network passes it, and no further; ",
                              (string_address)text);
                link_subnets_text(address_of subnets, false, true, text, sizeof text);
                string_format(log, "a code's sweep greets %s; a machine elsewhere is reached "
                                   "by its address (moonwater link NAME CODE HOST)\n",
                              (string_address)text);
        }
        else
        {
                failed += 2;
                string_format(log, "  fail  addresses: none but loopback\n"
                                   "        fix: join a network (moonwater wifi, or the "
                                   "cable), then moonwater link doctor\n"
                                   "  fail  subnets: none, so neither multicast nor a code's "
                                   "sweep reaches any machine\n"
                                   "        fix: as above\n");
        }

        if (reach & DISCOVERY_LAN_ROUTE)
                string_format(log, "  pass  route: a route to a network\n");
        else
        {
                failed++;
                string_format(log, "  fail  route: no route to a network\n"
                                   "        fix: join a network (moonwater wifi, or the "
                                   "cable), then moonwater link doctor\n");
        }

        if (reach & DISCOVERY_LAN_JOINS)
                string_format(log, "  pass  discovery: multicast works, so machines "
                                   "find each other with no address\n");
        else
        {
                failed++;
                string_format(log, "  fail  discovery: multicast is refused here\n"
                                   "        fix: moonwater link add NAME KEY HOST[:PORT], "
                                   "with the other machine's address, or moonwater link "
                                   "NAME CODE HOST[:PORT] for a code; neither needs "
                                   "discovery\n");
        }

        warned += link_doctor_machines(owner, address_of subnets);
        warned += link_doctor_groups(owner);

        link_doctor_carriers(owner, port);
        warned += link_doctor_drops(owner, port);

        {
                discovery_settings settings;
                discovery_found found;
                discovery_here here;

                string_format(log, "  how this machine is reached "
                                   "(moonwater network discovery):\n");
                discovery_settings_read(address_of settings);
                discovery_gather(address_of settings, address_of found, address_of here);
                discovery_report(log, address_of settings, address_of found,
                                 address_of here, "        ");
                link_paths_report(address_of settings, address_of found, address_of here,
                                  "        ");
        }

        if (failed)
                return host_refuse("%p of the " LINK_DOCTOR_CHECKS " checks fail; each fix "
                                   "is above\n",
                                   (positive)failed);
        if (warned)
                host_say(log, host_label "all " LINK_DOCTOR_CHECKS " checks pass, with %p "
                                         "warning%s above, each with its fix\n",
                         warned, warned == 1 ? "" : "s");
        else
                host_say(log, host_label "all " LINK_DOCTOR_CHECKS " checks pass\n");
        return 0;
}

/*
        moonwater link port [N|auto]: the udp port the listener takes, and the
        one `link add NAME KEY HOST` means where HOST has no :PORT -- a fleet
        on one other port says it once and not at every add. Kept in
        /root/link.port, read when the listener starts: one that is running
        keeps the port it has until it is switched off and on. auto goes back
        to the default.
*/
static b32 link_port_verb(string_address word)
{
        p8 text[16];
        bipolar port;
        bipolar failed;
        p8 running = host_lock_owner(LINK_LOCK_PATH) > 0;
        positive before = (positive)link_port();

        if (word && !string_equals(word, "auto"))
        {
                port = link_decimal(word);
                if (port <= 0 || port > 65535)
                        return host_refuse("%s is not a port: 1 to 65535, or auto for %p\n",
                                           word, (positive)LINK_PORT);
                text[positive_into(text, (positive)port)] = end;
                failed = radio_write_word(LINK_PORT_PATH, (string_address)text);
                return_if(failed < 0, host_fail("link port", failed));
        }
        else if (word)
        {
                failed = system_remove_at(AT_FDCWD, LINK_PORT_PATH, 0);
                return_if(failed < 0 && failed != -ENOENT, host_fail("link port", failed));
        }

        port = (bipolar)link_port();
        string_format(log, host_label "link port %p%s", (positive)port,
                      (positive)port == LINK_PORT ? ", the default" : "");
        if (running && before != (positive)port)
                string_format(log, "; the listener running keeps udp %p until "
                                   "link off, then link on", before);
        host_say(log, "\n");
        return 0;
}

/*
        moonwater link public [on|off]: the public route (service.c,
        link_public_on), kept in /root/link.public, off when nothing is kept.
        Said as "public on" or "public off", the word the Settings row reads.
        Turning it on opens nothing: it says the person has opened the link
        port to the internet, and from then on this machine tells the machines
        it links with its public address and dials theirs last.
*/
static b32 link_public_verb(string_address word)
{
        bipolar failed;

        if (!word)
        {
                host_say(log, host_label "public %s\n", link_public_on() ? "on" : "off");
                return 0;
        }
        if (!string_equals(word, "on") && !string_equals(word, "off"))
                return host_refuse("link public is on or off, not %s\n", word);
        failed = radio_write_word(LINK_PUBLIC_PATH, word);
        return_if(failed < 0, host_fail("link public", failed));
        host_say(log, host_label "public %s%s\n", word,
                 string_equals(word, "on")
                         ? ": this machine tells the machines it links with its public address, and dials "
                           "theirs last; only where its link port is open to the internet does that reach it"
                         : "");
        return 0;
}

/*
        moonwater link transport [network|tcp|auto|modem]: how linked machines
        reach each other, kept in /root/link.transport, network when nothing is
        kept. network is UDP; tcp is the link's datagrams on a TCP connection,
        to the peer's port and through HTTPS_PROXY's CONNECT when one is named,
        and a listener on TCP beside UDP; auto is UDP first and TCP when a
        second has gone unanswered, with the same listener (stream.c).
        The audio modem is one of the transports: the sound card carries the
        link when it is ready, and a word that asks for it is refused while it
        is not, with the reason. The state is the one place that says so, so a
        row that shows it is never wrong.
*/
//      The forward declarations of the two things this part calls that are
//      made later in the one unit: the sound server's page, and the send
//      (the send section of src/waterlink/modem.c, after the sound server's client).
static b32 modem_send_file(string_address path);
int audio_test_page(struct audio_state *copy);
static void link_modem_streams_say(void);

/*
        The reason the audio modem is not ready, in words, or null when it is.
        It is ready when the sound server has a sound card open for it to play
        on: its page is there, the output is a card and not a clock (a clock is
        where the sound goes to nothing), and the card has a device. A server
        that is not running leaves no page to read.
*/
static string_address link_modem_why(void)
{
#if defined(MACOS)
        //      The modem plays through Moonwater's sound server, which a Mac
        //      has none of; the Mac's side is the receiver (tools/modem_rx.c).
        return (string_address) "a Mac has no Moonwater sound server to play on";
#else
        struct audio_state page;

        if (!audio_test_page(&page))
                return (string_address) "the sound server is not running";
        if (!(page.output_state & AUDIO_STATE_OUT_CARD))
                return (string_address) "no sound card is open on the sound server";
        if (page.device[0] == 0)
                return (string_address) "the sound card has no device";
        return null;
#endif
}

/*
        The transport is the modem when /root/link.transport says so and the
        modem is ready: what is said is what is used.
*/
static p8 link_modem_in_use(void)
{
        p8 kept[16];

        host_read_word(LINK_TRANSPORT_PATH, kept, sizeof kept);
        return string_equals((string_address)kept, "modem") && !link_modem_why();
}

/*
        The modem's key, made on first use and said in hex: the receiver is
        given the same, in a file of its own. It is root's, as the link key is.
*/
static b32 link_modem_key_verb(void)
{
        p8 key[32];
        p8 text[65];
        bipolar got = link_secret_at(LINK_MODEM_PATH, key, true);

        scope_exit(crypto_forget(key, sizeof key); crypto_forget(text, sizeof text));
        if (got == -EPERM)
                return host_refuse("%s is not a modem key: it must be a 32-byte "
                                   "file only root can read\n", LINK_MODEM_PATH);
        return_if(got < 0, host_fail(LINK_MODEM_PATH, got));
        memory_into_hex(text, key, 32);
        text[64] = 0;
        host_say(log, "%s\n", (string_address)text);
        return 0;
}

static b32 link_modem_send(string_address path)
{
        string_address why = link_modem_why();

        if (why)
                return host_refuse("the audio modem is not ready: %s (moonwater "
                                   "audio says which)\n", why);
        return modem_send_file(path);
}

static const string_address link_transport_names[] = {"network", "tcp", "auto", "modem", "bluetooth"};

static b32 link_transport_verb(string_address word)
{
        bipolar failed;

        if (!word)
        {
                string_address why = link_modem_why();

                //      What is said is what is used: a file written by hand as
                //      modem, when the modem is not there, is network.
                host_say(log, host_label "transport %s\n",
                         link_modem_in_use() ? (string_address) "modem"
                         : link_bluetooth_said() ? link_bluetooth_said() : link_carrier_names[link_carrier(0)]);
                if (why)
                        host_say(log, host_label "audio modem not ready: %s\n", why);
                else
                {
                        host_say(log, host_label "audio modem ready\n");
                        if (link_modem_in_use())
                                link_modem_streams_say();
                }
                return 0;
        }
        {
                positive at = string_table_find(word, link_transport_names,
                                                sizeof link_transport_names[0],
                                                array_count(link_transport_names));

                if (at == array_count(link_transport_names))
                        return host_refuse("transport is network, tcp, auto, modem or bluetooth, not %s\n", word);
                if (at == 4 && link_bluetooth_refused())
                        return 1;
                if (at == 3)
                {
                        string_address why = link_modem_why();

                        if (why)
                                return host_refuse("the audio modem is not ready: %s, so "
                                                   "the transport stays network\n", why);
                }
        }
        failed = radio_write_word(LINK_TRANSPORT_PATH, word);
        return_if(failed < 0, host_fail("link transport", failed));
        host_say(log, host_label "transport %s\n", word);
        return 0;
}

static b32 link_policy_verb(p8 allow, string_address address_to words, positive count)
{
        p32 mask;
        p32 change = 0;
        p8 grants[96];
        string_address bad = null;
        bipolar lock;

        if (!count)
                return host_usage();
        if (!link_grants_parse(words, count, address_of change, address_of bad))
                return host_refuse("unknown grant %s (expected shell, run, files, log, input, or all)\n",
                                   bad);
        //      Read, changed and written under the lock every other change to
        //      what this machine keeps is made under: two of these at once
        //      each read the same mask and the last write kept one change, so
        //      a deny-all was lost to an allow-all beside it. A policy that is
        //      there and cannot be read is no mask to change (it reads as
        //      nothing allowed): saved over, it would make one up.
        lock = link_peers_lock();
        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        {
                p32 held;
                positive got = 0;
                bipolar read = link_read_private_records(
                        LINK_POLICY_PATH, (p8 address_to)address_of held,
                        sizeof held, sizeof held, address_of got);

                if (read < 0 && read != -ENOENT)
                {
                        link_peers_unlock(lock);
                        return host_refuse("%s could not be read: %s\n",
                                           LINK_POLICY_PATH, link_unread_why());
                }
        }
        mask = link_policy_load();
        mask = allow ? (mask | change) : (mask & ~change);
        if (!link_policy_save(mask))
        {
                link_peers_unlock(lock);
                return host_refuse("%s could not be written\n", LINK_POLICY_PATH);
        }
        link_peers_unlock(lock);
        link_grants_text(mask, grants, sizeof grants);
        host_say(log, "this machine allows %s\n", (string_address)grants);
        return 0;
}

static b32 link_modem_dispatch(string_address address_to arguments, positive count)
{
        static const struct
        {
                string_address word;
                positive exact;
        } sub[] = {
            {"key", 4},
            {"send", 5},
        };
        positive at = string_table_find(arguments[3], sub, sizeof sub[0],
                                        array_count(sub));

        if (at == array_count(sub) || count != sub[at].exact)
                return host_usage();
        return at == 0 ? link_modem_key_verb() : link_modem_send(arguments[4]);
}

static b32 link_group_dispatch(string_address address_to arguments, positive count)
{
        if (count == 3)
                return link_status();
        positive at = string_table_find(arguments[3], link_group_subcommands,
                                        sizeof link_group_subcommands[0],
                                        array_count(link_group_subcommands));
        if (at == array_count(link_group_subcommands))
                return link_group_join(arguments + 3, count - 3);
        if (count < link_group_subcommands[at].least ||
            count > link_group_subcommands[at].most)
                return host_usage();
        switch (at)
        {
        case 0: return count == 5 || string_equals(arguments[5], "forget")
                           ? link_group_leave(arguments[4], count == 6) : host_usage();
        case 1: return link_group_new(arguments + 4, count - 4);
        case 2: return link_group_key(count == 5 ? arguments[4] : null);
        case 3: return link_group_add(arguments + 4, count - 4);
        case 4: return link_group_stamp(arguments + 4, count - 4);
        }
        return host_usage();
}

static b32 link_peers_dispatch(p8 op, string_address address_to arguments, positive count)
{
        struct waterlink_peer where;
        bipolar lock;
        b32 answer;

        //      An address is looked up before the lock, not under it.
        memory_zero(address_of where, sizeof where);
        if (op == 0 && count == 6 &&
            !link_parse_place(arguments[5], where.address, address_of where.port))
                return host_refuse("%s is not an address this can reach\n", arguments[5]);

        lock = link_peers_lock();
        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        answer = op == 0 ? link_add_locked(arguments[3], arguments[4],
                                           count == 6 ? address_of where : null)
               : op == 1 ? link_remove_locked(arguments[3])
               : op == 2 ? link_purge_locked()
               : op == 5 || op == 6 ? link_peer_switch_locked(arguments[3], op == 5)
                         : link_grant_locked(arguments[3], op == 3,
                                             arguments + 4, count - 4);
        link_peers_unlock(lock);
        return answer;
}

/*
        THE KEYS

        `moonwater keys` says every key the machine keeps, an area a table
        (src/sh/host/keys.c; on a Mac, where the link is all moonwater is,
        keys_main below): each key one line, its id, its kind, its name, its
        state, its fingerprint where it has one, and what may be done with
        it. The link's area is this file's, `keys waterlink`. Nothing here
        is a store of its own: a line is read from the file that keeps the
        key, and an action is that file's own verb under its own lock and
        rules (link on|off NAME, link group leave, link remove, link add,
        link group add's gate), so a key is described in one place and kept
        in one.

        A key's id is the first ten hexadecimal digits of the SHA-256 of its
        bytes: a machine's public key, so this machine's id here is its id
        on every machine it is linked with; the 32 bytes a group keeps, which
        its fingerprint is made from under a label of its own; an ssh key's
        blob; an anchor's SubjectPublicKeyInfo. Forty bits of a hash say
        nothing of the bytes behind them, as the fingerprint's thirty two do
        not. No line prints a key, public or secret: export writes one to a
        file, owner only, and link key and link group key print them as they
        always have.

        The link's kinds:

            this-machine  link.key, this machine's own; its on and off are the listener's
            group         a group of link.groups; its fingerprint is link group NAME's
            code          a pairing code waiting (a group of one), or one spent and kept
            machine       a machine of link.peers: on, off (link off NAME) or blocked
            bluetooth     a Bluetooth address of link.bluetooth whose key no machine has
            hardware      a hardware id of link.hwids whose key no machine has: blocked or kept
            modem         the audio modem's key, link.modem

        and what may be done (keys_action_words), each refused with why for
        a kind it is not for:

            enable, disable   a machine switched on or off, kept with its key
                              and grants; this machine's, the listener
            block             a machine refused by its key from now on: no link
                              to it or from it, a group it is in does not link
                              it again, and its hardware is marked, so a new key
                              on the same machine is refused too
            unblock           the block lifted, its grants as they were
            remove            forgotten. A group's says what becomes of its
                              machines, leave (kept) or forget, as link group
                              leave does; a blocked machine is unblocked first,
                              since one forgotten is linked again by a group it
                              is in; this machine's key and the modem's are
                              asked at the terminal first, as a group's key
                              changed is (link_key_gate_*), and a new one is
                              made in place of this machine's
            export FILE       a group's key (NAME:KEY, as build.sh keeps it in
                              .moonwater-groups and link group key prints it)
                              or a machine's public key (NAME KEY) written to
                              FILE, 0600, never over a file that is there
                              unless replace follows
            import FILE       a key file of either form: a group's joined,
                              through the gate when it changes the key of a
                              group this machine is in; a machine's, link add
            new-group NAME    a group of a new key, 256 random bits, as link
                              group new makes one, refused for a group that is
                              here; its key is not printed (export writes it)
*/
#define LINK_KEYS_ID 10
#define LINK_KEYS_ID_TEXT (LINK_KEYS_ID + 1)
#define LINK_KEYS_FILE_MOST 256 // a key file read: NAME:KEY or NAME KEY is a line of under a hundred
#define LINK_KEYS_GATE_PHRASE "remove anyway"
#define LINK_KEYS_MOST (1 + LINK_GROUPS_MAX + LINK_PEERS_MAX + LINK_BLUETOOTH_MOST + LINK_HWIDS_MAX + 1)

enum
{
        LINK_KEYS_THIS,
        LINK_KEYS_GROUP,
        LINK_KEYS_CODE,
        LINK_KEYS_MACHINE,
        LINK_KEYS_BLUETOOTH,
        LINK_KEYS_HARDWARE,
        LINK_KEYS_MODEM,
        LINK_KEYS_KINDS
};
static const string_address link_keys_kinds[LINK_KEYS_KINDS] = {"this-machine", "group", "code", "machine",
                                                                 "bluetooth", "hardware", "modem"};

enum
{
        LINK_KEYS_ON,
        LINK_KEYS_OFF,
        LINK_KEYS_BLOCKED,
        LINK_KEYS_WAITING,
        LINK_KEYS_SPENT,
        LINK_KEYS_KEPT,
        LINK_KEYS_STATES
};
static const string_address link_keys_states[LINK_KEYS_STATES] = {"on", "off", "blocked", "waiting", "spent", "kept"};

//      What may be done with a key, a bit each, as the table's last column
//      says it: the words, a comma apart, and GATED a ! after remove, which
//      is asked at a terminal (Settings offers it not).
enum
{
        KEYS_ENABLE = 1,
        KEYS_DISABLE = 2,
        KEYS_BLOCK = 4,
        KEYS_UNBLOCK = 8,
        KEYS_REMOVE = 16,
        KEYS_EXPORT = 32,
        KEYS_GATED = 64
};
static const string_address keys_action_words[] = {"enable", "disable", "block", "unblock", "remove", "export"};

//      A key's id: the first LINK_KEYS_ID hexadecimal digits of the SHA-256 of its bytes.
static fn link_keys_id(const p8 address_to bytes, positive length, p8 address_to text)
{
        crypto_sha256 hash;
        p8 digest[32];

        crypto_sha256_open(address_of hash);
        digest_write(address_of hash, (p8 address_to)bytes, length);
        digest_close(address_of hash, digest);
        memory_into_hex(text, digest, LINK_KEYS_ID / 2);
        text[LINK_KEYS_ID] = 0;
        crypto_forget(address_of hash, sizeof hash);
        crypto_forget(digest, sizeof digest);
}

/*      A key's state, from what its record says: its kind, the record's flags
        (a machine's and a hardware id's WATERLINK_PEER_*, a code's
        LINK_GROUP_*) and live, which is this machine's listener switched on,
        or a code not spent. */
static p8 link_keys_state(p8 kind, p32 flags, p8 live)
{
        switch (kind)
        {
        case LINK_KEYS_THIS:
                return live ? LINK_KEYS_ON : LINK_KEYS_OFF;
        case LINK_KEYS_GROUP:
                return LINK_KEYS_ON;
        case LINK_KEYS_CODE:
                return (flags & LINK_GROUP_DONE) || !live ? LINK_KEYS_SPENT : LINK_KEYS_WAITING;
        case LINK_KEYS_MACHINE:
                return (flags & WATERLINK_PEER_BLOCKED) ? LINK_KEYS_BLOCKED
                       : (flags & WATERLINK_PEER_OFF)   ? LINK_KEYS_OFF
                                                        : LINK_KEYS_ON;
        case LINK_KEYS_HARDWARE:
                return (flags & WATERLINK_PEER_BLOCKED) ? LINK_KEYS_BLOCKED : LINK_KEYS_KEPT;
        default:
                return LINK_KEYS_KEPT;
        }
}

/*      What the table offers for a key in a state: the one switch that turns
        it (enable for one off), block or unblock, remove and export. A
        machine that is blocked offers unblock and export alone: forgotten,
        it would be linked again by a group it is in. */
static p32 link_keys_offers(p8 kind, p8 state)
{
        switch (kind)
        {
        case LINK_KEYS_THIS:
                return (state == LINK_KEYS_ON ? KEYS_DISABLE : KEYS_ENABLE) | KEYS_REMOVE | KEYS_GATED | KEYS_EXPORT;
        case LINK_KEYS_GROUP:
                return KEYS_REMOVE | KEYS_EXPORT;
        case LINK_KEYS_MACHINE:
                return state == LINK_KEYS_BLOCKED ? KEYS_UNBLOCK | KEYS_EXPORT
                                                  : (state == LINK_KEYS_OFF ? KEYS_ENABLE : KEYS_DISABLE) |
                                                            KEYS_BLOCK | KEYS_REMOVE | KEYS_EXPORT;
        case LINK_KEYS_HARDWARE:
                return (state == LINK_KEYS_BLOCKED ? KEYS_UNBLOCK : KEYS_BLOCK) | KEYS_REMOVE;
        case LINK_KEYS_MODEM:
                return KEYS_REMOVE | KEYS_GATED;
        default:
                return KEYS_REMOVE; // a code, a Bluetooth address
        }
}

//      The actions as the table's last column says them: enable,block,remove!
static fn keys_actions_text(p32 actions, p8 address_to text, positive room)
{
        text[0] = 0;
        for (positive at = 0; at < array_count(keys_action_words); at++)
                if (actions & (1u << at))
                {
                        if (text[0])
                                string_append_bounded((string_address)text, ",", room);
                        string_append_bounded((string_address)text, keys_action_words[at], room);
                        if ((1u << at) == KEYS_REMOVE && (actions & KEYS_GATED))
                                string_append_bounded((string_address)text, "!", room);
                }
        if (!text[0])
                string_copy_bounded((string_address)text, "-", room);
}

/*
        An area's table, as it is said: a line of the area's word and how many
        keys it has (or why it could not be read), then a line of the columns'
        names and a line a key. Grown as it fills; each area's keys.c or this
        file fills.
*/
typedef struct
{
        p8 id[LINK_KEYS_ID_TEXT];
        p8 kind[16];
        p8 name[64];
        p8 state[12];
        p8 fingerprint[72];
        p32 actions;
} keys_row;

typedef struct
{
        keys_row address_to row;
        positive count, room;
        p8 why[160]; // the area could not be read, and why: said in place of a count
} keys_area;

static fn keys_row_put(keys_area address_to area, string_address id, string_address kind, string_address name,
                       string_address state, string_address fingerprint, p32 actions)
{
        keys_row address_to row;

        if (!array_store_reserve(area->row, area->room, area->count, area->count + 1, 16))
                return;
        row = area->row + area->count++;
        memory_zero(row, sizeof(address_to row));
        string_copy_bounded((string_address)row->id, id, sizeof row->id);
        string_copy_bounded((string_address)row->kind, kind, sizeof row->kind);
        string_copy_bounded((string_address)row->name, name && name[0] ? name : (string_address) "-", sizeof row->name);
        string_copy_bounded((string_address)row->state, state, sizeof row->state);
        string_copy_bounded((string_address)row->fingerprint, fingerprint && fingerprint[0] ? fingerprint : (string_address) "-",
                            sizeof row->fingerprint);
        row->actions = actions;
}

static fn keys_area_free(keys_area address_to area)
{
        if (area->row)
                memory_zero(area->row, area->room * sizeof(area->row[0]));
        array_store_release(area->row, area->room, area->count);
        area->why[0] = 0;
}

//      A cell of a line: the word and blanks to its width, and two after.
static fn keys_cell(p8 address_to line, positive room, string_address word, positive width)
{
        positive length = string_length(word);

        string_append_bounded((string_address)line, word, room);
        while (length++ < width)
                string_append_bounded((string_address)line, " ", room);
        string_append_bounded((string_address)line, "  ", room);
}

//      A key's line of the table, as it is said (and as Settings reads it back: settings_state.h's settings_keys_line).
static fn keys_row_line(const keys_row address_to row, p8 address_to line, positive room)
{
        p8 actions[64];

        keys_actions_text(row->actions, actions, sizeof actions);
        line[0] = 0;
        string_append_bounded((string_address)line, "  ", room);
        keys_cell(line, room, (string_address)row->id, LINK_KEYS_ID);
        keys_cell(line, room, (string_address)row->kind, 12);
        keys_cell(line, room, (string_address)row->name, 17);
        keys_cell(line, room, (string_address)row->state, 7);
        keys_cell(line, room, (string_address)row->fingerprint, 11);
        string_append_bounded((string_address)line, (string_address)actions, room);
}

static fn keys_area_say(string_address word, const keys_area address_to area)
{
        p8 line[384];

        if (area->why[0])
        {
                string_format(log, "%s: %s\n", word, (string_address)area->why);
                return;
        }
        string_format(log, "%s: %p key%s\n", word, area->count, area->count == 1 ? "" : "s");
        if (!area->count)
                return;
        line[0] = 0;
        string_append_bounded((string_address)line, "  ", sizeof line);
        keys_cell(line, sizeof line, "ID", LINK_KEYS_ID);
        keys_cell(line, sizeof line, "KIND", 12);
        keys_cell(line, sizeof line, "NAME", 17);
        keys_cell(line, sizeof line, "STATE", 7);
        keys_cell(line, sizeof line, "FINGERPRINT", 11);
        string_append_bounded((string_address)line, "ACTIONS", sizeof line);
        string_format(log, "%s\n", (string_address)line);
        for (positive at = 0; at < area->count; at++)
        {
                keys_row_line(area->row + at, line, sizeof line);
                string_format(log, "%s\n", (string_address)line);
        }
}

/*      The row of an area a word names: its id or the start of it (four
        digits at least), or its name; the area's verb says which word it
        refuses, and why, when none is or more than one is. */
static b32 keys_row_pick(const keys_area address_to area, string_address area_word, string_address word,
                         positive address_to at)
{
        positive length = string_length(word);
        p8 hex = length >= 4 && length <= LINK_KEYS_ID && string_span_of_set(word, "0123456789abcdef") == length;
        positive found = 0;

        for (positive look = 0; look < area->count; look++)
                if ((hex && !memory_compare(area->row[look].id, word, length)) ||
                    string_equals((string_address)area->row[look].name, word))
                {
                        address_to at = look;
                        found++;
                }
        if (!found)
                return host_refuse("no key of %s is %s: moonwater keys %s lists them, each by its id\n", area_word, word,
                                   area_word);
        if (found > 1)
                return host_refuse("%s names %p keys of %s: give the id moonwater keys %s says\n", word, found,
                                   area_word, area_word);
        return 0;
}

/*      The link's keys, as they are read: each with its key's bytes, to act
        on (forgotten with the table). Read and never written: the groups for
        show, which never scrub, the identity never made, the switch's word
        and no lock looked at. */
typedef struct
{
        p8 kind, state;
        p32 flags;
        p8 name[WATERLINK_NAME_MAX];
        p8 key[32];
} link_keys_entry;

static link_keys_entry link_keys_entries[LINK_KEYS_MOST];

static link_keys_entry address_to link_keys_entry_add(positive address_to count, p8 kind, const p8 address_to key,
                                                      string_address name)
{
        link_keys_entry address_to entry = link_keys_entries + address_to count;

        if (address_to count >= LINK_KEYS_MOST)
                return null;
        (address_to count)++;
        memory_zero(entry, sizeof(address_to entry));
        entry->kind = kind;
        memory_copy(entry->key, key, 32);
        string_copy_bounded((string_address)entry->name, name, sizeof entry->name);
        return entry;
}

static fn link_keys_forget(void)
{
        crypto_forget(link_keys_entries, sizeof link_keys_entries);
}

//      Every key the link keeps, into the table; why says the first file that
//      is there and could not be read, and the area's line says it.
static positive link_keys_gather(keys_area address_to area)
{
        struct waterlink_identity me;
        link_groups groups;
        link_peers peers;
        link_bluetooth_records records;
        link_hwid_entry hwids[LINK_HWIDS_MAX];
        p8 secret[32];
        positive count = 0, hwid_count;
        bipolar read;
        link_keys_entry address_to entry;

        area->why[0] = 0;
        if (link_identity(address_of me, false) >= 0)
        {
                p8 own[WATERLINK_NAME_MAX];

                link_machine_name(own);
                entry = link_keys_entry_add(address_of count, LINK_KEYS_THIS, me.public, (string_address)own);
                if (entry)
                        entry->state = link_keys_state(LINK_KEYS_THIS, 0, link_switch_is_on());
                crypto_forget(address_of me, sizeof me);
        }
        if (!link_groups_for_show(address_of groups))
                (void)string_join(area->why, sizeof area->why, LINK_GROUPS_PATH, " could not be read: ", link_unread_why());
        for (positive at = 0; at < groups.count; at++)
        {
                struct link_group_record address_to record = groups.record + at;
                p8 once = (record->flags & LINK_GROUP_ONCE) != 0;

                entry = link_keys_entry_add(address_of count, once ? LINK_KEYS_CODE : LINK_KEYS_GROUP, record->key,
                                            record->namespace);
                if (!entry)
                        break;
                entry->flags = record->flags;
                entry->state = link_keys_state(entry->kind, record->flags,
                                               once && !link_group_spent(record, link_boot_seconds()));
        }
        crypto_forget(address_of groups, sizeof groups);
        read = link_peers_read(address_of peers);
        if (read < 0 && read != -ENOENT && !area->why[0])
                (void)string_join(area->why, sizeof area->why, LINK_PEERS_PATH, " could not be read: ", link_unread_why());
        for (positive at = 0; at < peers.count; at++)
        {
                entry = link_keys_entry_add(address_of count, LINK_KEYS_MACHINE, peers.peer[at].key, peers.peer[at].name);
                if (!entry)
                        break;
                entry->flags = peers.peer[at].flags;
                entry->state = link_keys_state(LINK_KEYS_MACHINE, entry->flags, false);
        }
        if (link_bluetooth_read(address_of records) >= 0)
                for (positive at = 0; at < records.count; at++)
                        if (!link_peer_keyed(address_of peers, records.record[at].key))
                        {
                                p8 address[18];

                                link_bluetooth_address_text(address, records.record[at].device);
                                entry = link_keys_entry_add(address_of count, LINK_KEYS_BLUETOOTH,
                                                            records.record[at].key, (string_address)address);
                                if (entry)
                                        entry->state = LINK_KEYS_KEPT;
                        }
        hwid_count = link_hwids_load(hwids);
        for (positive at = 0; at < hwid_count; at++)
                if (!link_peer_keyed(address_of peers, hwids[at].key))
                {
                        p8 hex[33];

                        link_hwid_text(hwids[at].hwid, hex);
                        hex[12] = 0;
                        entry = link_keys_entry_add(address_of count, LINK_KEYS_HARDWARE, hwids[at].key, (string_address)hex);
                        if (!entry)
                                break;
                        entry->flags = hwids[at].flags;
                        entry->state = link_keys_state(LINK_KEYS_HARDWARE, entry->flags, false);
                }
        if (link_secret_at(LINK_MODEM_PATH, secret, false) >= 0)
        {
                entry = link_keys_entry_add(address_of count, LINK_KEYS_MODEM, secret, (string_address) "modem");
                if (entry)
                        entry->state = LINK_KEYS_KEPT;
        }
        crypto_forget(secret, sizeof secret);
        crypto_forget(address_of peers, sizeof peers);
        crypto_forget(hwids, sizeof hwids);

        for (positive at = 0; at < count; at++)
        {
                link_keys_entry address_to look = link_keys_entries + at;
                p8 id[LINK_KEYS_ID_TEXT];
                p8 fingerprint[WATERLINK_GROUP_FINGERPRINT_TEXT] = {0};

                link_keys_id(look->key, 32, id);
                if (look->kind == LINK_KEYS_GROUP)
                        waterlink_group_fingerprint(look->key, fingerprint);
                keys_row_put(area, (string_address)id, link_keys_kinds[look->kind], (string_address)look->name,
                             link_keys_states[look->state], (string_address)fingerprint,
                             link_keys_offers(look->kind, look->state));
        }
        return count;
}

/*      The asking before a key is removed that is not had back: this
        machine's own, which every machine linked knows it by, and the
        modem's, which its receiver holds. As a group's key changed is asked
        (link_key_gate_ask): a banner, then LINK_KEYS_GATE_PHRASE typed twice
        at the controlling terminal in time; anything else, no terminal or
        not its foreground refuses and removes nothing. */
static fn link_keys_gate_banner(writer write, string_address what, string_address id, string_address after)
{
        static const char bar[] = "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!"
                                  "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n";

        string_format(write, "\n%s%s", (string_address)bar, (string_address)bar);
        string_format(write, "!!\n!!  WARNING: %s IS BEING REMOVED (key id %s)\n!!\n", what, id);
        string_format(write, "!!  IF IT IS:\n!!  - %s\n"
                             "!!  - NOTHING CAN BE UNDONE BY THIS COMMAND: the key is not kept\n!!\n",
                      after);
        string_format(write, "%s%s\n", (string_address)bar, (string_address)bar);
}

static b32 link_keys_gate_ask(string_address what, string_address id, string_address after)
{
        p8 typed[LINK_KEY_GATE_LINE];
        p64 seconds = link_key_gate_seconds();
        link_key_gate gate;
        bipolar got = 0;
        bipolar tty;

        log_flush();
        tty = system_open_at(AT_FDCWD, (string_address) "/dev/tty", FILE_READ_WRITE | O_CLOEXEC);
        if (tty < 0 || !link_key_gate_foreground(tty))
        {
                p8 none = tty < 0;

                if (tty >= 0)
                        system_close((positive)tty);
                link_keys_gate_banner(log_error, what, id, after);
                return host_refuse("not removed: key %s is kept: %s; a key that is not had back is removed only "
                                   "when a person types %s twice at the terminal the command runs in, in its "
                                   "foreground\n",
                                   id,
                                   none ? "this command has no terminal to ask at"
                                        : "this command is not in its terminal's foreground",
                                   LINK_KEYS_GATE_PHRASE);
        }
        link_key_gate_tty = tty;
        link_keys_gate_banner(link_key_gate_write, what, id, after);
        link_key_gate_open(address_of gate, link_boot_seconds(), seconds);
        string_format(link_key_gate_write, "To remove key %s, type %s and Enter; anything else keeps it (%p seconds): ",
                      id, LINK_KEYS_GATE_PHRASE, seconds);
        while (gate.state == LINK_KEY_GATE_FIRST || gate.state == LINK_KEY_GATE_SECOND)
        {
                got = link_key_gate_line(tty, typed, sizeof typed, gate.until);
                (void)link_key_gate_step_phrase(address_of gate, got >= 0 ? (string_address)typed : null,
                                                link_boot_seconds(), LINK_KEYS_GATE_PHRASE);
                if (gate.state == LINK_KEY_GATE_SECOND)
                        string_format(link_key_gate_write,
                                      "\n!!!! ONCE MORE: KEY %s IS REMOVED, AND NOTHING HERE BRINGS IT BACK !!!!\n"
                                      "To remove it, type %s again and Enter: ",
                                      id, LINK_KEYS_GATE_PHRASE);
        }
        if (got < 0)
                string_format(link_key_gate_write, "\n");
        link_key_gate_tty = -1;
        system_close((positive)tty);
        if (gate.state == LINK_KEY_GATE_CONFIRMED)
                return 0;
        if (got == -2)
                return host_refuse("not removed: key %s is kept: %p seconds passed before both answers\n", id,
                                   seconds);
        return host_refuse("not removed: key %s is kept: %s\n", id,
                           got < 0 ? "no answer came from the terminal"
                                   : "the answer was not " LINK_KEYS_GATE_PHRASE);
}

//      An action a kind of key does not take, and why, in the words of what it does take.
static b32 link_keys_cannot(const link_keys_entry address_to entry, string_address id, p32 action)
{
        string_address word = action == KEYS_ENABLE    ? "enable"
                              : action == KEYS_DISABLE ? "disable"
                              : action == KEYS_BLOCK   ? "block"
                              : action == KEYS_UNBLOCK ? "unblock"
                              : action == KEYS_EXPORT  ? "export"
                                                       : "remove";
        string_address why = entry->kind == LINK_KEYS_GROUP
                                 ? "a group has no switch and no block of its own: its machines are each switched "
                                   "or blocked by their ids, and a group whose key is where it should not be is made "
                                   "again (moonwater link group new NAME), which forgets what the old key linked"
                             : entry->kind == LINK_KEYS_THIS
                                 ? "this machine's own key is not blocked here: remove replaces it with a new one"
                             : entry->kind == LINK_KEYS_HARDWARE
                                 ? "a hardware id is blocked, unblocked or removed, and is no key to switch or export"
                                 : "it is only kept, and is removed or left as it is";

        return host_refuse("key %s (%s %s) is not one to %s: %s\n", id, link_keys_kinds[entry->kind],
                           (string_address)entry->name, word, why);
}

//      A machine's or this machine's link switched on or off: its own verb.
static b32 link_keys_switch(const link_keys_entry address_to entry, string_address id, p8 on)
{
        bipolar lock;
        b32 answer;

        if (entry->kind == LINK_KEYS_THIS)
                return link_switch(on, true);
        if (entry->kind != LINK_KEYS_MACHINE)
                return link_keys_cannot(entry, id, on ? KEYS_ENABLE : KEYS_DISABLE);
        lock = link_peers_lock();
        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        answer = link_peer_switch_locked((string_address)entry->name, on);
        link_peers_unlock(lock);
        return answer;
}

/*      A machine blocked by its key or unblocked, and its hardware with it
        (link_hwid_set_block, as a machine denied every grant has it); a
        hardware id of no machine blocked or unblocked alone. */
static b32 link_keys_block(const link_keys_entry address_to entry, string_address id, p8 block)
{
        link_peers peers;
        struct waterlink_peer address_to peer;
        unsigned short was;
        bipolar lock;

        if (entry->kind != LINK_KEYS_MACHINE && entry->kind != LINK_KEYS_HARDWARE)
                return link_keys_cannot(entry, id, block ? KEYS_BLOCK : KEYS_UNBLOCK);
        lock = link_peers_lock();
        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        if (entry->kind == LINK_KEYS_HARDWARE)
        {
                link_hwid_set_block(entry->key, block);
                link_peers_unlock(lock);
                host_say(log, host_label "hardware %s is %s\n", (string_address)entry->name,
                         block ? "blocked: a machine of it is refused under any key" : "no longer blocked");
                return 0;
        }
        if (!link_peers_for_change(address_of peers))
        {
                link_peers_unlock(lock);
                return host_refuse("%s could not be read: %s\n", LINK_PEERS_PATH, link_unread_why());
        }
        peer = link_peer_keyed(address_of peers, (p8 address_to)entry->key);
        if (!peer)
        {
                link_peers_unlock(lock);
                return host_refuse("no machine has key %s now: moonwater keys waterlink lists them again\n", id);
        }
        was = peer->flags;
        if (block)
                peer->flags |= WATERLINK_PEER_BLOCKED | LINK_PEER_KEY_BLOCKED;
        else
        {
                peer->flags &= (unsigned short)~LINK_PEER_KEY_BLOCKED;
                if (peer->may)
                        peer->flags &= (unsigned short)~WATERLINK_PEER_BLOCKED;
        }
        if (peer->flags == was)
        {
                link_peers_unlock(lock);
                host_say(log, host_label "%s is %s already\n", (string_address)entry->name,
                         block ? "blocked" : "not blocked by its key");
                return 0;
        }
        if (link_peers_save(address_of peers) < 0)
        {
                link_peers_unlock(lock);
                return host_refuse("%s could not be written\n", LINK_PEERS_PATH);
        }
        link_hwid_set_block(entry->key, (peer->flags & WATERLINK_PEER_BLOCKED) != 0);
        link_peers_unlock(lock);
        if (block)
                host_say(log, host_label "%s is blocked: no link to it or from it, a group it is in does not link it "
                                         "again, and its hardware is marked, so a new key on it is refused too "
                                         "(moonwater keys waterlink unblock %s)\n",
                         (string_address)entry->name, id);
        else if (peer->flags & WATERLINK_PEER_BLOCKED)
                host_say(log, host_label "%s is no longer blocked by its key, and may do nothing, which still "
                                         "blocks it: moonwater link allow %s GRANT...\n",
                         (string_address)entry->name, (string_address)entry->name);
        else
                host_say(log, host_label "%s is unblocked, with its grants as they were\n", (string_address)entry->name);
        return 0;
}

//      What else a machine forgotten leaves keyed by its key: its Bluetooth
//      address, and its hardware id unless that is blocked. Under the lock.
static fn link_keys_forget_traces(const p8 address_to key)
{
        link_bluetooth_records records;
        link_hwid_entry hwids[LINK_HWIDS_MAX];
        positive count = link_hwids_load(hwids), kept = 0;

        if (link_bluetooth_read(address_of records) >= 0)
        {
                positive before = records.count;

                for (positive at = 0; at < records.count;)
                        if (crypto_same(records.record[at].key, (p8 address_to)key, 32))
                                records.record[at] = records.record[--records.count];
                        else
                                at++;
                if (records.count != before)
                        (void)link_file_replace(LINK_BLUETOOTH_PATH, records.record,
                                                records.count * sizeof(struct link_bluetooth_record), true);
        }
        for (positive at = 0; at < count; at++)
                if (!crypto_same(hwids[at].key, (p8 address_to)key, 32) || (hwids[at].flags & WATERLINK_PEER_BLOCKED))
                        hwids[kept++] = hwids[at];
        if (kept != count)
                link_hwids_save(hwids, kept);
        crypto_forget(hwids, sizeof hwids);
}

//      A record of the groups file, a code's, taken out by its key.
static b32 link_keys_code_clear(const link_keys_entry address_to entry)
{
        link_groups groups;
        positive before;
        bipolar lock = link_peers_lock();

        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        if (!link_groups_for_change(address_of groups))
        {
                link_peers_unlock(lock);
                return host_refuse("%s could not be read: %s\n", LINK_GROUPS_PATH, link_unread_why());
        }
        before = groups.count;
        for (positive at = 0; at < groups.count;)
                if ((groups.record[at].flags & LINK_GROUP_ONCE) &&
                    crypto_same(groups.record[at].key, (p8 address_to)entry->key, 32))
                        groups.record[at] = groups.record[--groups.count];
                else
                        at++;
        if (groups.count != before && link_groups_save(address_of groups) < 0)
        {
                link_peers_unlock(lock);
                crypto_forget(address_of groups, sizeof groups);
                return host_refuse("%s could not be written\n", LINK_GROUPS_PATH);
        }
        link_peers_unlock(lock);
        crypto_forget(address_of groups, sizeof groups);
        host_say(log, host_label "the code for %s is cleared: a wait for it ends with no answer\n",
                 (string_address)entry->name);
        return 0;
}

//      A Bluetooth address or a hardware id of no machine, forgotten.
static b32 link_keys_trace_clear(const link_keys_entry address_to entry)
{
        link_bluetooth_records records;
        link_hwid_entry hwids[LINK_HWIDS_MAX];
        positive count, kept = 0;
        bipolar saved = 0;
        bipolar lock = link_peers_lock();

        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        if (entry->kind == LINK_KEYS_BLUETOOTH)
        {
                if (link_bluetooth_read(address_of records) >= 0)
                {
                        for (positive at = 0; at < records.count;)
                                if (crypto_same(records.record[at].key, (p8 address_to)entry->key, 32))
                                        records.record[at] = records.record[--records.count];
                                else
                                        at++;
                        saved = link_file_replace(LINK_BLUETOOTH_PATH, records.record,
                                                  records.count * sizeof(struct link_bluetooth_record), true);
                }
        }
        else
        {
                count = link_hwids_load(hwids);
                for (positive at = 0; at < count; at++)
                        if (!crypto_same(hwids[at].key, (p8 address_to)entry->key, 32))
                                hwids[kept++] = hwids[at];
                link_hwids_save(hwids, kept);
                crypto_forget(hwids, sizeof hwids);
        }
        link_peers_unlock(lock);
        return_if(saved < 0, host_fail(LINK_BLUETOOTH_PATH, saved));
        host_say(log, host_label "%s %s is forgotten\n", link_keys_kinds[entry->kind], (string_address)entry->name);
        return 0;
}

/*      This machine's own key replaced, or the modem's forgotten, each asked
        first. This machine's new key is made at once, and a listener that
        runs is started again with it. */
static b32 link_keys_secret_remove(const link_keys_entry address_to entry, string_address id)
{
        p8 own = entry->kind == LINK_KEYS_THIS;
        b32 refused = link_keys_gate_ask(own ? "THIS MACHINE'S OWN KEY" : "THE AUDIO MODEM'S KEY", id,
                                         own ? "EVERY MACHINE LINKED WITH THIS ONE STOPS KNOWING IT, until each "
                                               "links it again"
                                             : "THE RECEIVER CANNOT READ WHAT THE MODEM SENDS until it is given "
                                               "the new key");
        struct waterlink_identity me;
        p8 made[LINK_KEYS_ID_TEXT];
        bipolar removed;
        p8 running;

        if (refused)
                return refused;
        running = own && link_switch_is_on() && host_lock_owner(LINK_LOCK_PATH) > 0;
        removed = system_remove_at(AT_FDCWD, own ? LINK_KEY_PATH : LINK_MODEM_PATH, 0);
        if (removed < 0 && removed != -ENOENT)
                return host_fail(own ? LINK_KEY_PATH : LINK_MODEM_PATH, removed);
        if (!own)
        {
                host_say(log, host_label "the audio modem's key %s is forgotten: moonwater link modem key makes a "
                                         "new one, and the receiver is given it\n",
                         id);
                return 0;
        }
        if (link_identity(address_of me, true) < 0)
                return host_refuse("%s could not be made: moonwater link on makes it\n", LINK_KEY_PATH);
        link_keys_id(me.public, 32, made);
        crypto_forget(address_of me, sizeof me);
        if (running && !link_switch(false, false))
                (void)link_switch(true, false);
        host_say(log, host_label "this machine's key %s is replaced by key %s%s: every machine linked with it knows "
                                 "it by the old one, and on each it is removed (moonwater link remove NAME) and "
                                 "linked again (moonwater link pair here)\n",
                 id, (string_address)made, running ? ", and the listener runs with it" : "");
        return 0;
}

static b32 link_keys_remove(const link_keys_entry address_to entry, string_address id, string_address word)
{
        bipolar lock;
        b32 answer;

        if (entry->kind == LINK_KEYS_GROUP)
        {
                if (!word || (!string_equals(word, "leave") && !string_equals(word, "forget")))
                        return host_refuse("key %s is group %s's, and removed it leaves the group: say what becomes "
                                           "of the machines it linked, moonwater keys waterlink remove %s leave "
                                           "(they are kept) or forget (they are forgotten too), as link group "
                                           "leave does\n",
                                           id, (string_address)entry->name, id);
                return link_group_leave((string_address)entry->name, string_equals(word, "forget"));
        }
        if (word)
                return host_usage();
        switch (entry->kind)
        {
        case LINK_KEYS_THIS:
        case LINK_KEYS_MODEM:
                return link_keys_secret_remove(entry, id);
        case LINK_KEYS_CODE:
                return link_keys_code_clear(entry);
        case LINK_KEYS_BLUETOOTH:
        case LINK_KEYS_HARDWARE:
                return link_keys_trace_clear(entry);
        }
        if (entry->state == LINK_KEYS_BLOCKED)
                return host_refuse("%s is blocked, and forgotten a group it is in would link it again at its next "
                                   "greeting: it stays as it is; moonwater keys waterlink unblock %s first, then "
                                   "remove it\n",
                                   (string_address)entry->name, id);
        lock = link_peers_lock();
        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        answer = link_remove_locked((string_address)entry->name);
        if (!answer)
                link_keys_forget_traces(entry->key);
        link_peers_unlock(lock);
        return answer;
}

/*      A key written to a file of its own: a group's as NAME:KEY, a
        machine's public key as NAME KEY, one line, 0600, never over a file
        that is there unless replace says so, and never through a link that
        is there (a new name is made beside it and renamed into place). */
static b32 link_keys_export(const link_keys_entry address_to entry, string_address id, string_address path,
                            string_address word)
{
        p8 text[LINK_GROUP_LINE + 4];
        p8 group = entry->kind == LINK_KEYS_GROUP;
        p8 replace = word && string_equals(word, "replace");
        positive length;
        bipolar written;

        if (word && !replace)
                return host_usage();
        if (!group && entry->kind != LINK_KEYS_MACHINE && entry->kind != LINK_KEYS_THIS)
                return link_keys_cannot(entry, id, KEYS_EXPORT);
        memory_zero(text, sizeof text);
        if (group)
                link_group_text((string_address)entry->name, (p8 address_to)entry->key, text);
        else
        {
                length = string_length((string_address)entry->name);
                memory_copy(text, entry->name, length);
                text[length] = ' ';
                link_key_text((p8 address_to)entry->key, text + length + 1);
        }
        length = string_length((string_address)text);
        text[length++] = '\n';
        written = file_publish_with(path, text, length, 0600, true,
                                   replace ? FILE_STAGED_EXACT_MODE : FILE_STAGED_NO_REPLACE);
        crypto_forget(text, sizeof text);
        if (written == -ERROR_EXISTS)
                return host_refuse("%s is there already, and nothing was written: moonwater keys waterlink export "
                                   "%s %s replace writes over it\n",
                                   path, id, path);
        return_if(written < 0, host_fail(path, written));
        if (group)
        {
                p8 fingerprint[WATERLINK_GROUP_FINGERPRINT_TEXT];

                waterlink_group_fingerprint(entry->key, fingerprint);
                host_say(log, host_label "group %s's key is in %s, its owner's alone (0600); its fingerprint is %s\n",
                         (string_address)entry->name, path, (string_address)fingerprint);
                host_say(log, "KEY-SECRET: %s is group %s's key: anybody who has a copy of it can join the group, "
                              "with every grant it gives; keep it as the key is kept, and delete it where it is "
                              "not needed\n",
                         path, (string_address)entry->name);
        }
        else
                host_say(log, host_label "%s's public key is in %s: on another machine, moonwater keys waterlink "
                                         "import %s links it\n",
                         (string_address)entry->name, path, path);
        return 0;
}

/*      A group's key taken here, from a file or made: a group this machine
        is in with this key already is left as it is; one with another key is
        asked first (link_key_gate_check, as link group add asks), then the
        key stored, carried, and the fingerprint said. */
static b32 link_keys_join(string_address name, p8 address_to key, p32 may)
{
        link_groups groups;
        struct link_group_record address_to record = null;
        p8 expect[32];
        p8 was[WATERLINK_GROUP_FINGERPRINT_TEXT];
        p8 replaced;
        b32 refused;

        if (link_groups_for_show(address_of groups))
                record = link_group_named(address_of groups, name);
        if (record && crypto_same(record->key, key, 32))
        {
                p8 fingerprint[WATERLINK_GROUP_FINGERPRINT_TEXT];

                crypto_forget(address_of groups, sizeof groups);
                waterlink_group_fingerprint(key, fingerprint);
                host_say(log, host_label "this machine is in group %s with this key already (fingerprint %s): "
                                         "nothing changed\n",
                         name, (string_address)fingerprint);
                return 0;
        }
        crypto_forget(address_of groups, sizeof groups);
        refused = link_key_gate_check(name, key, expect);
        if (!refused)
                refused = link_group_store(name, key, may, address_of replaced, was, expect);
        crypto_forget(expect, sizeof expect);
        if (refused)
                return refused;
        if (replaced)
                link_group_replaced_say(name, key, (string_address)was);
        link_group_carry(name, key, may);
        link_group_say(name, may, key);
        return 0;
}

/*      A key file: one line, NAME:KEY (a group's) or NAME KEY (a machine's
        public key), read from the file itself and never through a link, no
        larger than LINK_KEYS_FILE_MOST. Anything else is refused, and why. */
static b32 link_keys_import(string_address path)
{
        p8 text[LINK_KEYS_FILE_MOST + 1];
        p8 name[WATERLINK_NAMESPACE_MAX];
        p8 key[32];
        file_facts facts;
        bipolar handle;
        bipolar got;
        positive length;
        string_address space;
        b32 answer;

        scope_exit(crypto_forget(text, sizeof text); crypto_forget(key, sizeof key));
        handle = system_open_at(AT_FDCWD, path, FILE_READ | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        if (handle == -ELOOP)
                return host_refuse("%s is a symbolic link: a key is read from its file alone, never through a "
                                   "link\n",
                                   path);
        return_if(handle < 0, host_fail(path, handle));
        if (!file_look(handle, (string_address) "", AT_EMPTY_PATH, address_of facts) ||
            (facts.mode & MODE_FORMAT) != MODE_FILE)
        {
                system_close((positive)handle);
                return host_refuse("%s is not a plain file, and a key is one\n", path);
        }
        if (facts.size > LINK_KEYS_FILE_MOST)
        {
                system_close((positive)handle);
                return host_refuse("%s is %p bytes, and a key file is one line of %p at most: it was not read\n",
                                   path, (positive)facts.size, (positive)LINK_KEYS_FILE_MOST);
        }
        got = system_read_retry((positive)handle, text, (positive)facts.size);
        system_close((positive)handle);
        if (got != (bipolar)facts.size)
                return host_refuse("%s could not be read whole\n", path);
        length = (positive)got;
        if (length && text[length - 1] == '\n')
                length--;
        if (length && text[length - 1] == '\r')
                length--;
        text[length] = 0;
        for (positive at = 0; at < length; at++)
                if (text[at] < 0x20 || text[at] == 0x7f)
                        return host_refuse("%s is not a key file: a key file is one line\n", path);
        if (string_first_of((string_address)text, ':'))
        {
                if (!link_group_text_parse((string_address)text, name, key))
                        return host_refuse("%s is not a group's key: NAME:KEY, a group's name and 44 characters "
                                           "of base64, as moonwater keys waterlink export writes it and build.sh "
                                           "keeps it\n",
                                           path);
                return link_keys_join((string_address)name, key, LINK_GROUP_MAY);
        }
        space = string_first_of((string_address)text, ' ');
        if (space)
        {
                *space = 0;
                if (link_name_good((string_address)text) && link_key_parse(space + 1, key))
                {
                        bipolar lock = link_peers_lock();

                        if (lock < 0)
                                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
                        answer = link_add_locked((string_address)text, space + 1, null);
                        link_peers_unlock(lock);
                        return answer;
                }
        }
        return host_refuse("%s is not a key file this reads: one line, NAME:KEY for a group's key (as moonwater "
                           "keys waterlink export writes it, and build.sh keeps it) or NAME KEY for a machine's "
                           "public key\n",
                           path);
}

//      keys waterlink new-group NAME [allow GRANT...]: a group of a new key, for a name that is no group here.
static b32 link_keys_new_group(string_address address_to words, positive count)
{
        string_address name = words[0];
        link_groups groups;
        p8 key[32];
        p8 id[LINK_KEYS_ID_TEXT];
        p8 there = false;
        p32 may;
        b32 refused;

        if (!link_group_name_good(name))
                return link_refuse_name(name, "group name");
        refused = link_group_allowed(words + 1, count - 1, address_of may);
        if (refused)
                return refused;
        if (!link_groups_for_show(address_of groups))
                return host_refuse("%s could not be read: %s\n", LINK_GROUPS_PATH, link_unread_why());
        there = link_group_named(address_of groups, name) != null;
        crypto_forget(address_of groups, sizeof groups);
        if (there)
                return host_refuse("this machine is in group %s already: moonwater keys waterlink export ID FILE "
                                   "copies its key, and moonwater link group new %s makes it again, which forgets "
                                   "the machines its key linked\n",
                                   name, name);
        return_if(system_random_fill(key, sizeof key, 0) < 0, host_fail("randomness", -EIO));
        refused = link_keys_join(name, key, may);
        link_keys_id(key, sizeof key, id);
        crypto_forget(key, sizeof key);
        if (refused)
                return refused;
        host_say(log, host_label "group %s is made, key %s; its key is not printed: moonwater keys waterlink "
                                 "export %s FILE writes it to a file for the other machines\n",
                 name, (string_address)id, (string_address)id);
        return 0;
}

/*
        keys waterlink [ACTION ID|NAME [WORD]]: words are those after
        waterlink. Bare, the table; an action finds its key in the table read
        now, and acts through the file's own verb.
*/
static b32 link_keys_verb(string_address address_to words, positive count)
{
        static const struct
        {
                string_address word;
                positive least, most;
        } verbs[] = {
            {"enable", 2, 2}, {"disable", 2, 2}, {"block", 2, 2},  {"unblock", 2, 2},
            {"remove", 2, 3}, {"export", 3, 4},  {"import", 2, 2}, {"new-group", 2, ~(positive)0},
        };
        keys_area area = {0};
        positive verb, at = 0;
        b32 answer;

        host_need_root();
        verb = count ? string_table_find(words[0], verbs, sizeof verbs[0], array_count(verbs)) : 0;
        if (count && (verb == array_count(verbs) || count < verbs[verb].least || count > verbs[verb].most))
                return host_usage();
        if (count && verb == 6)
                return link_keys_import(words[1]);
        if (count && verb == 7)
                return link_keys_new_group(words + 1, count - 1);
        (void)link_keys_gather(address_of area);
        if (!count)
        {
                string_format(log, "keys %p: waterlink %p\n", area.count, area.count);
                keys_area_say("waterlink", address_of area);
                keys_area_free(address_of area);
                link_keys_forget();
                return 0;
        }
        answer = keys_row_pick(address_of area, "waterlink", words[1], address_of at);
        if (!answer)
        {
                const link_keys_entry address_to entry = link_keys_entries + at;
                string_address id = (string_address)area.row[at].id;
                string_address more = count > 2 ? words[2] : null;

                answer = verb <= 1   ? link_keys_switch(entry, id, verb == 0)
                         : verb <= 3 ? link_keys_block(entry, id, verb == 2)
                         : verb == 4 ? link_keys_remove(entry, id, more)
                                     : link_keys_export(entry, id, words[2], count > 3 ? words[3] : null);
        }
        keys_area_free(address_of area);
        link_keys_forget();
        return answer;
}

#if defined(MACOS)
/*      moonwater keys [waterlink [ACTION ...]] on a Mac, where the link is
        all moonwater is: its keys are the only ones there. */
static b32 keys_main(string_address address_to arguments, positive count)
{
        if (count >= 3 && !string_equals(arguments[2], "waterlink"))
                return host_refuse("a Mac's moonwater keeps the link's keys alone: moonwater keys waterlink\n");
        return link_keys_verb(arguments + 3, count > 3 ? count - 3 : 0);
}
#endif

/*
        Descriptor table for every built-in verb of `moonwater link`: word,
        argument count bounds, mode + flags (SIGPIPE ignore on mutating verbs),
        mode-specific arg, and optional handler pointer. Unifies shape checks,
        SIGPIPE policy, and dispatch without string_equals chains.
*/
#define LINK_VF_CHANGE 1u // ignores SIGPIPE in link_main
enum {
        LINK_DM_FN0, LINK_DM_FN1, LINK_DM_ARGS, LINK_DM_SWITCH,
        LINK_DM_POLICY, LINK_DM_LOCKED, LINK_DM_KIND,
};

typedef struct
{
        string_address word;
        positive least, most;
        p8 mode, flags, arg;
        union {
                b32 (*fn0)(void);
                b32 (*fn1)(string_address);
                b32 (*args)(string_address address_to, positive);
        } run;
} link_verb_desc;

static const link_verb_desc link_verbs[] = {
    {"on",        3, 4,            LINK_DM_SWITCH, LINK_VF_CHANGE, 1, {0}},
    {"off",       3, 4,            LINK_DM_SWITCH, LINK_VF_CHANGE, 0, {0}},
    {"key",       3, 3,            LINK_DM_FN0,    0,              0, {.fn0 = link_key_verb}},
    {"serve",     3, 4,            LINK_DM_FN1,    0,              1, {.fn1 = link_serve}},
    {"port",      3, 4,            LINK_DM_FN1,    LINK_VF_CHANGE, 0, {.fn1 = link_port_verb}},
    {"transport", 3, 4,            LINK_DM_FN1,    LINK_VF_CHANGE, 0, {.fn1 = link_transport_verb}},
    {"public",    3, 4,            LINK_DM_FN1,    LINK_VF_CHANGE, 0, {.fn1 = link_public_verb}},
    {"modem",     4, 5,            LINK_DM_ARGS,   0,              0, {.args = link_modem_dispatch}},
    {"bluetooth", 3, 6,            LINK_DM_ARGS,   LINK_VF_CHANGE, 0, {.args = link_bluetooth_dispatch}},
    {"pair",      3, 4,            LINK_DM_FN1,    LINK_VF_CHANGE, 0, {.fn1 = link_pair_here}},
    {"add",       5, 6,            LINK_DM_LOCKED, LINK_VF_CHANGE, 0, {0}},
    {"remove",    4, 4,            LINK_DM_LOCKED, LINK_VF_CHANGE, 1, {0}},
    {"purge",     3, 3,            LINK_DM_LOCKED, LINK_VF_CHANGE, 2, {0}},
    {"allow",     5, ~(positive)0, LINK_DM_LOCKED, LINK_VF_CHANGE, 3, {0}},
    {"deny",      5, ~(positive)0, LINK_DM_LOCKED, LINK_VF_CHANGE, 4, {0}},
    {"allow-all", 4, ~(positive)0, LINK_DM_POLICY, LINK_VF_CHANGE, 1, {0}},
    {"deny-all",  4, ~(positive)0, LINK_DM_POLICY, LINK_VF_CHANGE, 0, {0}},
    {"shell",     4, 4,            LINK_DM_KIND,   0,              LINK_KIND_SHELL, {0}},
    {"run",       5, ~(positive)0, LINK_DM_KIND,   0,              LINK_KIND_RUN,   {0}},
    {"push",      6, 6,            LINK_DM_KIND,   0,              LINK_KIND_PUSH,  {0}},
    {"pull",      6, 6,            LINK_DM_KIND,   0,              LINK_KIND_PULL,  {0}},
    {"log",       4, 4,            LINK_DM_KIND,   0,              LINK_KIND_LOG,   {0}},
    {"bench",     4, 8,            LINK_DM_KIND,   0,              LINK_KIND_BENCH, {0}},
    {"sync",      6, ~(positive)0, LINK_DM_KIND,   0,              LINK_KIND_SYNC,  {0}},
    {"pad",       3, 5,            LINK_DM_ARGS,   LINK_VF_CHANGE, 0, {.args = link_pad_dispatch}},
    {"cancel",    3, 3,            LINK_DM_FN0,    LINK_VF_CHANGE, 0, {.fn0 = link_cancel}},
    {"doctor",    3, 3,            LINK_DM_FN0,    0,              0, {.fn0 = link_doctor}},
    {"paths",     3, 3,            LINK_DM_FN0,    0,              0, {.fn0 = link_paths_verb}},
    {"group",     3, ~(positive)0, LINK_DM_ARGS,   LINK_VF_CHANGE, 1, {.args = link_group_dispatch}},
};

//      The code as it is printed, abcd-efgh: a word of eight letters is as
//      likely to be a command (shutdown, readlink) as a code, and a misspelt
//      machine would otherwise start a five minute wait.
static p8 link_code_shaped(string_address word)
{
        p8 code[LINK_CODE_LENGTH + 1];

        p8 shaped = string_length(word) == LINK_CODE_LENGTH + 1 &&
                    word[LINK_CODE_HALF] == '-' && link_code_clean(word, code);

        crypto_forget(code, sizeof code);
        return shaped;
}

/*      What a refused `link WORD ...` adds when the words look like a code that
        was typed so it is not one: the code alone, where the name goes first;
        eight symbols with no hyphen, which is told from a command by its
        hyphen (shutdown, readlink); or the two halves said as two words. Only
        the typed words are looked at, never the peers: whether a machine is
        known is not told here. */
static string_address link_code_hint(string_address verb,
                                     string_address address_to arguments,
                                     positive count)
{
        p8 code[LINK_CODE_LENGTH + 1];
        p8 joined[LINK_CODE_LENGTH + 1];
        string_address hint = (string_address) "";

        if (count == 3 && link_code_shaped(verb))
                hint = (string_address) ". That word is shaped like a code, and "
                                        "a code comes after the machine's name";
        else if (count == 4 && link_code_clean(arguments[3], code))
                hint = (string_address) ". A code is told from a command by its "
                                        "hyphen: abcd-efgh";
        else if (count == 5 && string_length(arguments[3]) == LINK_CODE_HALF &&
                 string_length(arguments[4]) == LINK_CODE_LENGTH - LINK_CODE_HALF)
        {
                memory_copy(joined, arguments[3], LINK_CODE_HALF);
                memory_copy(joined + LINK_CODE_HALF, arguments[4],
                            LINK_CODE_LENGTH - LINK_CODE_HALF);
                joined[LINK_CODE_LENGTH] = 0;
                if (link_code_clean((string_address)joined, code))
                        hint = (string_address) ". A code is one word, abcd-efgh, "
                                                "and not two";
        }
        crypto_forget(code, sizeof code);
        crypto_forget(joined, sizeof joined);
        return hint;
}

static b32 link_dispatch(string_address address_to arguments, positive count)
{
        string_address verb = count > 2 ? arguments[2] : null;
        p8 folded[WATERLINK_NAME_MAX];
        positive idx = verb ? string_table_find(verb, link_verbs,
                                                sizeof link_verbs[0],
                                                array_count(link_verbs))
                            : array_count(link_verbs);
        const link_verb_desc address_to v =
                idx < array_count(link_verbs) ? link_verbs + idx : null;

        if (v && (count < v->least || count > v->most))
                return host_usage();
        //      serve's one further word is the descriptor link on hands the
        //      listener it starts, digits and nothing else; any other word
        //      started a listener that never came back to say it was wrong.
        if (v && v->mode == LINK_DM_FN1 && v->arg && count == 4)
        {
                positive descriptor;

                if (!string_digits_checked_exact(arguments[3], 10,
                                                 address_of descriptor))
                        return host_usage();
        }

        //      A word that is no verb and no name a machine could have (help
        //      and leave are words of the groups, not verbs) is a machine of
        //      nobody's: what root would be told, anyone is.
        if (verb && !v && !link_name_good(verb))
                return (count == 4 || count == 5) && link_code_shaped(arguments[3])
                           ? host_refuse("unknown name: %s is not a machine name; "
                                         "letters, digits, . - _, up to 31, and "
                                         "not one of the words link uses; "
                                         LINK_UNSENT "\n",
                                         link_typed_shown(verb,
                                                          WATERLINK_NAME_MAX - 1))
                           : host_usage();

        //      The key, the machines and the groups are root's files: for
        //      anyone else the page would say "nobody linked" of a machine
        //      that has a dozen. An image stamped with a key that is given
        //      reads none of them (link_group_stamp).
        if (!(v && v->mode == LINK_DM_ARGS && v->arg && count >= 6 &&
              string_equals(arguments[3], "stamp") &&
              (string_equals(arguments[5], "-") || string_first_of(arguments[5], ':'))))
                host_need_root();

        if (!verb)
                return link_status();

        if (v)
                switch (v->mode)
                {
                case LINK_DM_FN0:    return v->run.fn0();
                case LINK_DM_FN1:    return v->run.fn1(count == 4 ? arguments[3] : null);
                case LINK_DM_ARGS:   return v->run.args(arguments, count);
                //      on and off alone are the listener; with a machine's name, that machine (link_peer_switch_locked).
                case LINK_DM_SWITCH: return count == 4 ? link_peers_dispatch(v->arg ? 5 : 6, arguments, count) : link_switch(v->arg, true);
                case LINK_DM_POLICY: return link_policy_verb(v->arg, arguments + 3, count - 3);
                case LINK_DM_LOCKED: return link_peers_dispatch(v->arg, arguments, count);
                case LINK_DM_KIND:   return link_client_run(arguments[3], v->arg,
                                                            arguments + 4, count - 4);
                }

        //      A word that is none of those is a machine: its terminal, one
        //      command on it, or, if it is not known and the word after it
        //      is a code, the pairing that makes it known. A name that is
        //      neither is told how to become one.
        //      (folded is the function's, not a block's: verb may be left
        //      pointing at it, and a block's array is gone at its brace,
        //      where link BOX-A CODE read whatever took its place.)
        link_fold_name(verb, folded);
        if (!link_known(verb) && link_known((string_address)folded))
                verb = (string_address)folded;
        //      A code after a name pairs, linked or not: a code is never a
        //      command, and the Settings pairing field sends NAME CODE for any
        //      name, so a linked name would otherwise run the code as a command.
        //      A word with a hyphen after a name that is not linked is a code
        //      that was meant: link_pair_there says what is wrong with it, and
        //      nothing goes on the air.
        //      A word after the code is the other machine's address (link
        //      NAME CODE HOST), which link_pair_there judges with the rest.
        if ((count == 4 || count == 5) &&
            (link_code_shaped(arguments[3]) ||
             (!link_known(verb) && string_first_of(arguments[3], '-'))))
                return link_pair_there(verb, arguments[3], count == 5 ? arguments[4] : null);
        //      link NAME --sync DIR:PATH COMMAND...: PATH made DIR's, then the
        //      command in PATH, in the one session (sync.c).
        if (link_known(verb) && count >= 6 && string_equals(arguments[3], "--sync"))
                return link_client_run(verb, LINK_KIND_SYNC, arguments + 3, count - 3);
        if (link_known(verb))
                return link_client_run(verb,
                                       count == 3 ? LINK_KIND_SHELL : LINK_KIND_RUN,
                                       arguments + 3, count - 3);
        return host_refuse("no machine is called %s: moonwater link pair "
                           "on it, then moonwater link NAME CODE here%s\n",
                           verb, link_code_hint(verb, arguments, count));
}

/*
        The verbs that change what the machine keeps end what they began when
        the reader of their output has gone, as host_main's finishing verbs do:
        `link group lab SECRET | true` died of SIGPIPE at its first line, with
        the group not joined and the listener not started. The ones that carry
        a stream (a terminal, a command, push, pull, log, serve) keep the
        signal as they found it, since ending with the reader is what they
        are for.
*/
static b32 link_main(string_address address_to arguments, positive count)
{
        string_address verb = count > 2 ? arguments[2] : null;
        positive idx = verb ? string_table_find(verb, link_verbs,
                                                sizeof link_verbs[0],
                                                array_count(link_verbs))
                            : array_count(link_verbs);
        positive previous[4];
        p8 ignored = false;
        b32 answer;

        if (idx < array_count(link_verbs) && (link_verbs[idx].flags & LINK_VF_CHANGE))
                ignored = system_signal_install(13, 1, 0, 0, previous);
        answer = link_dispatch(arguments, count);
        if (ignored)
        {
                log_flush();
                system_signal_action(13, previous, null, 8);
        }
        return answer;
}

/*
        The machine process's side, once a loop: the listener runs while the
        switch is on and something is not already running it, restarted after
        one second, then two, four and on to a minute if it keeps dying; and
        stopped when the switch is off. Whoever holds the lock is the
        listener, whoever started it -- `link on`, this, or a person running
        `link serve` by hand.
*/
static p64 link_keep_next;
static p64 link_keep_wait = 1;

static fn link_keep_machine(void)
{
        p64 now = system_clock_ns(HOST_CLOCK_BOOTTIME) / 1000000000ull;
        p8 word[16];
        bipolar owner;

        //      No switch at all is nobody's decision: a listener somebody ran
        //      by hand is left alone. Off is somebody's.
        host_read_word(LINK_SWITCH_PATH, word, sizeof word);
        if (!string_equals((string_address)word, "on"))
        {
                if (string_equals((string_address)word, "off") &&
                    host_lock_owner(LINK_LOCK_PATH) > 0)
                        (void)host_lock_signal(LINK_LOCK_PATH, 15);
                return;
        }

        owner = host_lock_owner(LINK_LOCK_PATH);

        if (owner > 0)
        {
                link_keep_wait = 1;
                return;
        }

        if (now < link_keep_next)
                return;

        link_keep_next = now + link_keep_wait;
        if (link_keep_wait < 60)
                link_keep_wait *= 2;
        link_serve_start(false, -1);
}

#endif // WATERLINK_COMMAND_INCLUDED
