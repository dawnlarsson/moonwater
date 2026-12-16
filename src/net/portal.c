/*
        portal: a network that asks the person to sign in before it lets
        anything through.

        A café's, a hotel's or a guest network gives an address and a router
        like any other, and then answers every plain-HTTP request with its
        own page, or a redirect to it, until somebody has pressed Accept or
        typed a room number. This is the network half of finding that out and
        of signing in, and nothing here is a command or a window:
        src/sh/host/portal.c runs it (the watcher's prober, moonwater wifi's
        sign-in) and src/canvas/ui/signin.c shows it.

        Whether: one plain-HTTP GET of PORTAL_PROBE_URL, which answers 204
        with no body from anywhere on the internet. It is Cloudflare's, a
        neutral host the machine already asks for the time
        (time.cloudflare.com, locale.c): Moonwater's own db.mw.dawning.dev
        answers plain HTTP only with a redirect to HTTPS, which a portal's
        redirect would be hard to tell from. The request names a host, a path
        and "Moonwater/1", and nothing of the machine, its name or the person;
        no cookie is sent and the one Cloudflare sets is not kept. A 204 is
        the internet; any other answer, a redirect or a page, is a portal; no
        answer at all (no name, no route, nothing back) is no internet, which
        is not a portal and is not said as one. RFC 8910's option 114, when
        the lease has it, names the network's captive-portal API (RFC 8908):
        its JSON says whether the network is captive and where its sign-in
        page is, and is believed only over HTTPS with a checked certificate.

        The sign-in: the page is fetched over the same link (net_bound_device
        and net_bound_resolver, net.c), following redirects over http and
        https only and keeping the cookies each hop sets, and read natively:
        no style and no script, the visible text (the title, headings,
        paragraphs, list items, cells and labels, a link said as its text)
        and the forms. Of the forms, the one that signs in is chosen
        (portal_form_choose): one with a way to submit it, words of
        accepting on it, the fewest things to type, and no search box. The
        page's terms, when a link on it says so and stays on the page's own
        site, are fetched and read the same way. Submitting is what a browser
        does with that form: application/x-www-form-urlencoded, GET or POST,
        the page as Referer and its origin as Origin, the cookies the
        portal set and nothing else, the chosen button's name and value, each
        checkbox that is ticked or that asks to accept terms (and not one that
        asks for a newsletter), each radio group's checked one, each select's
        chosen option, and each field the person filled. The action may be
        the page's own host, a host of the redirect chain that led to it or
        one under the same registrable domain (the Public Suffix List's, as
        TLS reads it), and nothing else.

        All of it is hostile input. The page, its redirects, its cookies and
        the JSON are read in a confined child (net_apart): no file, no exec,
        nobody's ids, one pipe back. What comes back is a record of escaped
        lines (portal_record_*), which the caller reads again as it would a
        packet: every value it uses is unescaped from it and judged there.
        A URL is http or https; a cookie is a token and a value of visible
        bytes and belongs to the host that set it or the registrable domain
        it named; a page is at most HTTP_FETCH_MAX, the HTTP client's own
        most for a body held in memory.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater

        www.dawning.dev
*/

#ifndef STANDARD_MODERN_C_NET_PORTAL
#define STANDARD_MODERN_C_NET_PORTAL

#define PORTAL_PROBE_URL "http://cp.cloudflare.com/generate_204"
//      The one word the requests carry of what sent them.
#define PORTAL_AGENT "Moonwater/1"
#define PORTAL_API_ACCEPT "application/captive+json"
#define PORTAL_PAGE_ACCEPT "text/html,application/xhtml+xml;q=0.9,*/*;q=0.8"
//      RFC 8910's word for a network that has no portal.
#define PORTAL_UNRESTRICTED "urn:ietf:params:capport:unrestricted"

#define PORTAL_ONLINE 0
#define PORTAL_CAPTIVE 1
#define PORTAL_OFFLINE 2

#define PORTAL_FIELD_HIDDEN 1
#define PORTAL_FIELD_TEXT 2
#define PORTAL_FIELD_PASSWORD 3
#define PORTAL_FIELD_CHECKBOX 4
#define PORTAL_FIELD_RADIO 5
#define PORTAL_FIELD_SUBMIT 6
#define PORTAL_FIELD_IMAGE 7
#define PORTAL_FIELD_SELECT 8
#define PORTAL_FIELD_TEXTAREA 9

#define PORTAL_CHECKED 1u
#define PORTAL_REQUIRED 2u
#define PORTAL_PAYMENT 4u
//      A checkbox Accept ticks: required, or saying it accepts terms.
#define PORTAL_TICK 8u

typedef struct
{
        positive at;
        positive length;
} portal_span;

typedef struct
{
        p8 kind;
        p8 flags;
        positive form;
        portal_span name;
        portal_span value;
        portal_span label;
        portal_span type;
        portal_span id;
} portal_field;

typedef struct
{
        portal_span action;
        bool post;
        bool scripted;
} portal_form;

/* A page read: its strings in one store, each name, value and line a span of
   it, so nothing here has a length of its own. */
typedef struct
{
        byte_store strings;
        byte_store text;
        portal_span title;
        portal_span terms;
        portal_form address_to forms;
        positive form_room;
        positive form_count;
        portal_field address_to fields;
        positive field_room;
        positive field_count;
        //      Each <label for=ID>'s words, given to its field once the page
        //      is read: a label is as often before its field as after it.
        portal_span address_to labels;
        positive label_room;
        positive label_count;
        bool scripted;
} portal_page;

static fn portal_page_forget(portal_page address_to page)
{
        byte_store_release(address_of page->strings);
        byte_store_release(address_of page->text);
        array_store_release(page->forms, page->form_room, page->form_count);
        array_store_release(page->fields, page->field_room, page->field_count);
        array_store_release(page->labels, page->label_room, page->label_count);
        memory_fill(page, 0, sizeof *page);
}

//      Bytes added to a store that grows, kept terminated.
static bool portal_put(byte_store address_to store, const address_any data,
                       positive length)
{
        if (!byte_store_reserve(store, store->used + length + 1, 256))
                return false;
        if (length)
                memory_copy(store->bytes + store->used, data, length);
        store->used += length;
        store->bytes[store->used] = end;
        return true;
}

static bool portal_puts(byte_store address_to store, const char address_to text)
{
        return portal_put(store, text, string_length((string_address)text));
}

static portal_span portal_keep(portal_page address_to page,
                               const p8 address_to data, positive length)
{
        portal_span span = {page->strings.used, length};

        if (!portal_put(address_of page->strings, data, length))
                span.length = 0;
        return span;
}

static const p8 address_to portal_at(const portal_page address_to page,
                                     portal_span span)
{
        return span.length ? page->strings.bytes + span.at
                           : (const p8 address_to) "";
}

static bool portal_span_is(const portal_page address_to page, portal_span span,
                           const char address_to word)
{
        positive length = string_length((string_address)word);

        return span.length == length &&
               !memory_compare_ascii_case(portal_at(page, span), word, length);
}

static bool portal_span_has(const portal_page address_to page, portal_span span,
                            const char address_to word)
{
        return span.length &&
               memory_search_ascii_case((address_any)portal_at(page, span),
                                        span.length, word,
                                        string_length((string_address)word));
}

/* ---- the record: what a confined child says, and what is kept ---- */

/*
        A line is a word and its values, each value escaped so it is one
        token of visible ASCII: a byte that is a space, a control, '%' or
        past 0x7e is %XX. The values are the page's bytes as they came; the
        reader unescapes each into a store of its own and terminates it.
*/
static bool portal_put_escaped(byte_store address_to store,
                               const p8 address_to data, positive length)
{
        static const p8 hex[] = "0123456789ABCDEF";

        if (!length)
                return portal_put(store, "-", 1);
        if (length == 1 && data[0] == '-')
                return portal_put(store, "%2D", 3); // a value of "-" is not the empty one
        for (positive at = 0; at < length; at++)
        {
                p8 byte = data[at];
                p8 three[3] = {'%', hex[byte >> 4], hex[byte & 15]};

                if (byte > ' ' && byte < 0x7f && byte != '%')
                {
                        if (!portal_put(store, address_of byte, 1))
                                return false;
                }
                else if (!portal_put(store, three, 3))
                        return false;
        }
        return true;
}

static p8 portal_hex_digit(p8 byte)
{
        return byte >= '0' && byte <= '9'   ? (p8)(byte - '0')
               : byte >= 'a' && byte <= 'f' ? (p8)(byte - 'a' + 10)
               : byte >= 'A' && byte <= 'F' ? (p8)(byte - 'A' + 10)
                                            : 16;
}

/* One escaped token, from at to its space or line end, unescaped into a store
   of its own; "-" is empty. The cursor moves past the token and one space. */
static bool portal_token(const p8 address_to line, positive length,
                         positive address_to at, byte_store address_to into)
{
        positive start = address_to at;
        positive stop = start;

        into->used = 0;
        while (stop < length && line[stop] != ' ')
                stop++;
        address_to at = stop < length ? stop + 1 : stop;
        if (!portal_put(into, "", 0))
                return false;
        if (stop - start == 1 && line[start] == '-')
                return true;
        for (positive i = start; i < stop; i++)
        {
                p8 byte = line[i];

                if (byte <= ' ' || byte >= 0x7f)
                        return false;
                if (byte == '%')
                {
                        p8 high;
                        p8 low;

                        if (i + 2 >= stop ||
                            (high = portal_hex_digit(line[i + 1])) > 15 ||
                            (low = portal_hex_digit(line[i + 2])) > 15)
                                return false;
                        byte = (p8)(high << 4 | low);
                        i += 2;
                }
                if (!portal_put(into, address_of byte, 1))
                        return false;
        }
        return true;
}

/* The next line of a record and its first word: false at the end. */
static bool portal_line_next(const byte_store address_to record,
                             positive address_to cursor,
                             const p8 address_to address_to line,
                             positive address_to length)
{
        positive at = address_to cursor;
        positive stop = at;

        if (at >= record->used)
                return false;
        while (stop < record->used && record->bytes[stop] != '\n')
                stop++;
        address_to line = record->bytes + at;
        address_to length = stop - at;
        address_to cursor = stop + 1;
        return true;
}

static bool portal_line_is(const p8 address_to line, positive length,
                           const char address_to word)
{
        positive size = string_length((string_address)word);

        return length > size && line[size] == ' ' &&
               !memory_compare(line, word, size);
}

/* A record as a child may write one: lines of visible ASCII each, no line
   empty, every value a token portal_token takes. Anything else is not
   believed at all. */
static bool portal_record_believed(const byte_store address_to record)
{
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        byte_store scratch = {0};
        bool good = true;

        while (good && portal_line_next(record, address_of cursor,
                                        address_of line, address_of length))
        {
                positive at = 0;

                good = length != 0;
                while (good && at < length)
                        good = portal_token(line, length, address_of at,
                                            address_of scratch);
        }
        byte_store_release(address_of scratch);
        return good;
}

/* ---- URLs ---- */

//      Whether a URL is http or https and nothing else.
static bool portal_url_web(const p8 address_to url, positive length)
{
        positive scheme = 0;

        while (scheme < length && url[scheme] != ':' && url[scheme] != '/')
                scheme++;
        return scheme < length && url[scheme] == ':' &&
               http_web_scheme((string_address)url, scheme + 1) &&
               scheme + 3 <= length && url[scheme + 1] == '/' &&
               url[scheme + 2] == '/';
}

/* A reference resolved against the URL it was found on, into HTTP_URL_MAX
   bytes: escaped as a request line wants it, then made whole; only http and
   https come out. */
static bipolar portal_resolve(string_address base, const p8 address_to reference,
                              positive length, p8 address_to into)
{
        p8 kept[HTTP_URL_MAX];
        p8 host[256];
        p8 placed[HTTP_URL_MAX];
        string_address path;
        p16 port;
        bool tls;
        bipolar status;

        if (length >= sizeof placed || string_length(base) >= sizeof kept)
                return HTTP_BAD_URL;
        //      Whitespace either side of an attribute's URL is no part of it.
        while (length && (reference[0] <= ' '))
                reference++, length--;
        while (length && reference[length - 1] <= ' ')
                length--;
        string_copy_bounded(kept, base, sizeof kept);
        status = http_split_into(kept, host, sizeof host, address_of port,
                                 address_of path, address_of tls);
        if (status)
                return status;
        memory_copy(placed, reference, length);
        placed[length] = end;
        //      A fragment is the browser's and never goes on the wire.
        {
                string_address hash = string_first_of(placed, '#');

                if (hash)
                        hash[0] = end;
        }
        if (!placed[0])
                string_copy_bounded(placed, base, sizeof placed);
        status = http_url_escape(placed, string_length(placed), false, into,
                                 HTTP_URL_MAX);
        if (!status)
                status = http_absolutize(tls, host, port, path, into, into,
                                         HTTP_URL_MAX);
        if (!status && !portal_url_web(into, string_length(into)))
                status = HTTP_SCHEME;
        //      Its dot segments resolved, as the request will send it.
        if (!status)
        {
                string_address authority = string_find(into, (string_address) "://");
                string_address slash = authority ? string_first_of(authority + 3, '/') : null;

                if (slash)
                        http_parse_path_simplify(slash);
        }
        return status;
}

//      The host of a URL, in lower case, into 256 bytes: false when it has none.
static bool portal_url_host(string_address url, p8 address_to host)
{
        p8 kept[HTTP_URL_MAX];
        string_address path;
        p16 port;
        bool tls;

        if (string_length(url) >= sizeof kept)
                return false;
        string_copy_bounded(kept, url, sizeof kept);
        if (http_split_into(kept, host, 256, address_of port, address_of path,
                            address_of tls))
                return false;
        memory_to_lower_ascii(host, string_length(host));
        return host[0] != end;
}

/* The registrable domain of a host: the shortest name at its end, on a label
   boundary, that is not a public suffix (tls_public_suffix, the ICANN rules).
   An address is its own; a name that is all suffix has none (zero). */
static positive portal_registrable(const p8 address_to host, positive length)
{
        positive at = length;
        positive labels = 0;

        if (string_to_host((string_address)host) >= 0)
                return length;
        while (at)
        {
                at--;
                while (at && host[at - 1] != '.')
                        at--;
                labels++;
                if (labels >= 2 && !tls_public_suffix(host + at, length - at))
                        return length - at;
        }
        return 0;
}

static bool portal_same_site(const p8 address_to a, const p8 address_to b)
{
        positive a_length = string_length((string_address)a);
        positive b_length = string_length((string_address)b);
        positive a_site = portal_registrable(a, a_length);
        positive b_site = portal_registrable(b, b_length);

        if (a_length == b_length && !memory_compare(a, b, a_length))
                return true;
        return a_site && a_site == b_site &&
               !memory_compare(a + a_length - a_site, b + b_length - b_site, a_site);
}

/* ---- cookies ---- */

/*
        What a portal sets and wants back: a line each in a store, the host
        the cookie belongs to, 'h' when only that host gets it or 'd' when
        every name under it does, 's' when only HTTPS carries it, and the
        name=value pair, escaped as a record's values are, so a jar is a
        record's cookie lines as they are. A cookie with Max-Age of zero or
        less takes the one of its name away. Expires is not read: a portal
        session that outlives this sign-in is the portal's to refuse.
*/
static bool portal_cookie_text(const p8 address_to text, positive length,
                               bool name)
{
        for (positive at = 0; at < length; at++)
                if (text[at] < 0x21 || text[at] > 0x7e || text[at] == ';' ||
                    text[at] == '\\' || text[at] == ',' ||
                    (name && text[at] == '='))
                        return false;
        return true;
}

static fn portal_cookie_drop(byte_store address_to jar, const p8 address_to domain,
                             positive domain_length, const p8 address_to name,
                             positive name_length)
{
        byte_store kept = {0};
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        byte_store host = {0};
        byte_store flags = {0};
        byte_store pair = {0};

        while (portal_line_next(jar, address_of cursor, address_of line,
                                address_of length))
        {
                positive at = 7;

                if (!portal_line_is(line, length, "cookie") ||
                    !portal_token(line, length, address_of at, address_of host) ||
                    !portal_token(line, length, address_of at, address_of flags) ||
                    !portal_token(line, length, address_of at, address_of pair))
                        continue;
                if (host.used == domain_length &&
                    !memory_compare(host.bytes, domain, domain_length) &&
                    pair.used > name_length && pair.bytes[name_length] == '=' &&
                    !memory_compare(pair.bytes, name, name_length))
                        continue;
                (void)portal_put(address_of kept, line, length);
                (void)portal_put(address_of kept, "\n", 1);
        }
        byte_store_release(address_of host);
        byte_store_release(address_of flags);
        byte_store_release(address_of pair);
        byte_store_release(jar);
        address_to jar = kept;
}

/* One Set-Cookie value, set by host over tls or not, into the jar. */
static fn portal_cookie_take(byte_store address_to jar, const p8 address_to host,
                             const p8 address_to value, positive length, bool tls)
{
        positive host_length = string_length((string_address)host);
        positive pair_end = 0;
        positive equal;
        const p8 address_to domain = host;
        positive domain_length = host_length;
        bool whole_domain = false;
        bool secure = false;
        bool gone = false;
        positive at;

        while (pair_end < length && value[pair_end] != ';')
                pair_end++;
        {
                positive start = 0;

                while (start < pair_end && (value[start] == ' ' || value[start] == '\t'))
                        start++;
                while (pair_end > start && (value[pair_end - 1] == ' ' ||
                                            value[pair_end - 1] == '\t'))
                        pair_end--;
                value += start;
                length -= start;
                pair_end -= start;
        }
        for (equal = 0; equal < pair_end && value[equal] != '='; equal++)
                ;
        if (!equal || equal == pair_end ||
            !portal_cookie_text(value, equal, true) ||
            !portal_cookie_text(value + equal + 1, pair_end - equal - 1, false))
                return;

        at = pair_end;
        while (at < length)
        {
                positive start;
                positive stop;
                positive name_stop;

                at++;
                while (at < length && (value[at] == ' ' || value[at] == '\t'))
                        at++;
                start = at;
                while (at < length && value[at] != ';')
                        at++;
                stop = at;
                while (stop > start && value[stop - 1] == ' ')
                        stop--;
                for (name_stop = start; name_stop < stop && value[name_stop] != '=';
                     name_stop++)
                        ;
                if (name_stop - start == 6 &&
                    !memory_compare_ascii_case(value + start, "secure", 6))
                        secure = true;
                else if (name_stop - start == 7 && name_stop < stop &&
                         !memory_compare_ascii_case(value + start, "max-age", 7))
                        gone = value[name_stop + 1] == '-' || value[name_stop + 1] == '0';
                else if (name_stop - start == 6 && name_stop + 1 < stop &&
                         !memory_compare_ascii_case(value + start, "domain", 6))
                {
                        const p8 address_to named = value + name_stop + 1;
                        positive named_length = stop - name_stop - 1;

                        if (named_length && named[0] == '.')
                                named++, named_length--;
                        /* The host itself, or a name it is under that is
                           more than a public suffix; anything else is
                           another site's cookie and the whole of it is
                           refused, as a browser refuses it. */
                        if (!named_length || named_length > host_length ||
                            memory_compare_ascii_case(host + host_length - named_length,
                                                      named, named_length) ||
                            (named_length < host_length &&
                             host[host_length - named_length - 1] != '.') ||
                            !portal_registrable(named, named_length))
                                return;
                        domain = host + host_length - named_length;
                        domain_length = named_length;
                        whole_domain = true;
                }
        }

        //      A Secure cookie is HTTPS's to set, as it is only HTTPS's to carry.
        if (secure && !tls)
                return;
        portal_cookie_drop(jar, domain, domain_length, value, equal);
        if (gone)
                return;
        (void)(portal_puts(jar, "cookie ") &&
               portal_put_escaped(jar, domain, domain_length) &&
               portal_puts(jar, whole_domain ? (secure ? " ds " : " d ")
                                             : (secure ? " hs " : " h ")) &&
               portal_put_escaped(jar, value, pair_end) &&
               portal_puts(jar, "\n"));
}

/* The Cookie field's value for a request to host, over tls or not. */
static fn portal_cookie_header(const byte_store address_to jar,
                               const p8 address_to host, bool tls,
                               byte_store address_to into)
{
        positive host_length = string_length((string_address)host);
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        byte_store domain = {0};
        byte_store flags = {0};
        byte_store pair = {0};

        into->used = 0;
        (void)portal_put(into, "", 0);
        while (portal_line_next(jar, address_of cursor, address_of line,
                                address_of length))
        {
                positive at = 7;
                bool match;

                if (!portal_line_is(line, length, "cookie") ||
                    !portal_token(line, length, address_of at, address_of domain) ||
                    !portal_token(line, length, address_of at, address_of flags) ||
                    !portal_token(line, length, address_of at, address_of pair) ||
                    !flags.used)
                        continue;
                match = domain.used == host_length &&
                        !memory_compare_ascii_case(domain.bytes, host, host_length);
                if (!match && flags.bytes[0] == 'd' && domain.used < host_length)
                        match = host[host_length - domain.used - 1] == '.' &&
                                !memory_compare_ascii_case(
                                    host + host_length - domain.used,
                                    domain.bytes, domain.used);
                if (!match || (flags.used > 1 && flags.bytes[1] == 's' && !tls))
                        continue;
                if (into->used)
                        (void)portal_put(into, "; ", 2);
                (void)portal_put(into, pair.bytes, pair.used);
        }
        byte_store_release(address_of domain);
        byte_store_release(address_of flags);
        byte_store_release(address_of pair);
}

/* Every Set-Cookie of a head (the status line and the fields, its blank line
   included), each into the jar. */
static fn portal_cookies_of(byte_store address_to jar, const p8 address_to host,
                            const p8 address_to head, positive size, bool tls)
{
        positive at = 0;

        while (at < size)
        {
                positive stop = at;

                while (stop < size && head[stop] != '\n')
                        stop++;
                if (stop - at > 11 &&
                    !memory_compare_ascii_case(head + at, "set-cookie:", 11))
                {
                        positive value = at + 11;
                        positive tail = stop;

                        if (tail > value && head[tail - 1] == '\r')
                                tail--;
                        portal_cookie_take(jar, host, head + value, tail - value, tls);
                }
                at = stop + 1;
        }
}

/* ---- one exchange: a request, the redirects it leads through, an answer ---- */

typedef struct
{
        byte_store cookies;
        //      The hosts the redirects went through, a "chain HOST" line each.
        byte_store chain;
        http_buffer body;
        p8 url[HTTP_URL_MAX];
        b32 code;
        bool tls;
} portal_session;

static fn portal_session_forget(portal_session address_to session)
{
        byte_store_release(address_of session->cookies);
        byte_store_release(address_of session->chain);
        byte_store_release(address_of session->body);
}

static bool portal_field_value(const p8 address_to value, positive length)
{
        return http_parse_request_component_valid(
                   (const char *)(length ? value : (const p8 address_to) ""),
                   HTTP_REQUEST_FIELD) != 0;
}

/* The request: the method, the target, Host, the agent, what is accepted,
   the cookies the jar has for the host, the Referer and Origin a submit
   carries, and its form. Every field the page chose is held to a field
   value's bytes: no CR, LF or NUL. */
static bipolar portal_request(byte_store address_to out, bool post,
                              string_address host, p16 port, string_address path,
                              bool tls, const char address_to accept,
                              const byte_store address_to cookie,
                              string_address referer,
                              const byte_store address_to form)
{
        p8 target[HTTP_URL_MAX];
        p8 port_text[7];
        p8 number[24];
        bool ok;

        out->used = 0;
        if (!http_parse_request_component_valid((const char *)host, HTTP_REQUEST_HOST) ||
            !http_parse_request_component_valid((const char *)path, HTTP_REQUEST_TARGET) ||
            http_origin_form(path, target, sizeof target) ||
            (cookie && !portal_field_value(cookie->bytes, cookie->used)) ||
            (referer && !portal_field_value(referer, string_length(referer))))
                return HTTP_BAD_URL;
        ok = portal_puts(out, post ? "POST " : "GET ") &&
             portal_puts(out, (const char *)target) &&
             portal_puts(out, " HTTP/1.1\r\nHost: ") &&
             portal_puts(out, (const char *)host) &&
             portal_put(out, port_text, http_port_suffix(port_text, tls, port)) &&
             portal_puts(out, "\r\nUser-Agent: " PORTAL_AGENT "\r\nAccept: ") &&
             portal_puts(out, accept);
        if (ok && cookie && cookie->used)
                ok = portal_puts(out, "\r\nCookie: ") &&
                     portal_put(out, cookie->bytes, cookie->used);
        if (ok && referer)
        {
                p8 origin[HTTP_URL_MAX];
                p8 referer_host[256];
                string_address referer_path;
                p16 referer_port;
                bool referer_tls;

                string_copy_bounded(origin, referer, sizeof origin);
                ok = portal_puts(out, "\r\nReferer: ") &&
                     portal_puts(out, (const char *)referer);
                if (ok && post &&
                    !http_split_into(origin, referer_host, sizeof referer_host,
                                     address_of referer_port,
                                     address_of referer_path,
                                     address_of referer_tls))
                        ok = portal_puts(out, "\r\nOrigin: ") &&
                             portal_puts(out, referer_tls ? "https://" : "http://") &&
                             portal_puts(out, (const char *)referer_host) &&
                             portal_put(out, port_text,
                                        http_port_suffix(port_text, referer_tls,
                                                         referer_port));
        }
        if (ok && post)
        {
                number[positive_into(number, form ? form->used : 0)] = end;
                ok = portal_puts(out, "\r\nContent-Type: application/x-www-form-urlencoded"
                                      "\r\nContent-Length: ") &&
                     portal_puts(out, (const char *)number);
        }
        ok = ok && portal_puts(out, "\r\nConnection: close\r\n\r\n");
        if (ok && post && form && form->used)
                ok = portal_put(out, form->bytes, form->used);
        return ok ? HTTP_OK : HTTP_BAD_URL;
}

/* A host the chain may not reach: this machine, "this network" and
   multicast or reserved space. A portal is on the network, so private and
   link-local space is where it is and stays allowed. */
static bool portal_address_refused(p32 ip)
{
        p8 a = (p8)(ip >> 24);

        return !a || a == 127 || a >= 224;
}

/*
        url fetched as session->url, following redirects: GET, or POST with
        form when form is given. A 303, or a 301 or 302 answering a POST, is
        followed as a GET with nothing in it, as browsers do; a 307 or 308
        repeats the POST, and only to the host that asked for it. The
        cookies each hop sets are kept and each hop is sent the ones that are
        its. The answer's code, its body (at most most bytes) and where it
        ended are the session's.
*/
static bipolar portal_go(portal_session address_to session, string_address url,
                         const byte_store address_to form, string_address referer,
                         const char address_to accept, positive most)
{
        byte_store request = {0};
        byte_store cookie = {0};
        bool post = form != null;
        bipolar status = HTTP_REDIRECTS;
        p8 asked_host[256] = {0};

        if (string_length(url) >= sizeof session->url)
                return HTTP_BAD_URL;
        string_copy_bounded(session->url, url, sizeof session->url);
        session->code = 0;
        session->body.used = 0;

        for (positive hop = 0; hop < HTTP_HOPS; hop++)
        {
                p8 kept[HTTP_URL_MAX];
                p8 host[256];
                p8 head[HTTP_HEAD_MAX];
                string_address path;
                p16 port;
                bool tls;
                p32 ip;
                http_link link;
                http_response response;
                positive header = 0;
                positive used = 0;

                if (!portal_url_web(session->url, string_length(session->url)))
                {
                        status = HTTP_SCHEME;
                        break;
                }
                //      `moonwater security http off` holds here as in wget.
                if (!memory_compare_ascii_case(session->url, "http:", 5) &&
                    tls_switched(TLS_SWITCH_HTTP_OFF))
                {
                        status = HTTP_PLAIN;
                        break;
                }
                string_copy_bounded(kept, session->url, sizeof kept);
                status = http_split_into(kept, host, sizeof host, address_of port,
                                         address_of path, address_of tls);
                if (status)
                        break;
                http_parse_path_simplify((p8 address_to)path);
                memory_to_lower_ascii(host, string_length(host));
                if (post && asked_host[0] && !string_equals(asked_host, host))
                {
                        //      A repeated POST goes nowhere but where it was asked.
                        status = HTTP_PRIVATE;
                        break;
                }
                if (!asked_host[0])
                        string_copy_bounded(asked_host, host, sizeof asked_host);
                portal_cookie_header(address_of session->cookies, host, tls,
                                     address_of cookie);
                status = portal_request(address_of request, post, host, port, path,
                                        tls, accept, address_of cookie, referer,
                                        form);
                if (status)
                        break;
                if (!(ip = http_lookup_wanted(host)))
                {
                        status = HTTP_NO_HOST;
                        break;
                }
                if (portal_address_refused(ip))
                {
                        status = HTTP_PRIVATE;
                        break;
                }
                (void)(portal_puts(address_of session->chain, "chain ") &&
                       portal_put_escaped(address_of session->chain, host,
                                          string_length(host)) &&
                       portal_puts(address_of session->chain, "\n"));
                status = http_link_open(address_of link, ip, port, host, tls, true);
                if (status)
                        break;
                session->tls = tls;
                status = http_link_write(address_of link, request.bytes, request.used);
                if (!status)
                        status = http_response_head(
                            address_of link, head, sizeof head, address_of used,
                            address_of header, address_of response,
                            HTTP_HEAD_SECONDS, 0, false, null);
                if (status)
                {
                        http_link_close(address_of link);
                        break;
                }
                session->code = response.code;
                portal_cookies_of(address_of session->cookies, host, head, header, tls);
                if (http_response_is_redirect(response.code) &&
                    response.location_length)
                {
                        p8 next[HTTP_URL_MAX];

                        http_link_close(address_of link);
                        status = portal_resolve(session->url,
                                                (const p8 address_to)response.location,
                                                response.location_length, next);
                        if (status)
                                break;
                        string_copy_bounded(session->url, next, sizeof session->url);
                        if (response.code == 303 ||
                            (post && (response.code == 301 || response.code == 302)))
                                post = false, form = null;
                        status = HTTP_REDIRECTS;
                        continue;
                }
                if (!http_response_has_no_body(response.code))
                {
                        http_body body = {
                            .link = address_of link,
                            .stash = head + header,
                            .stash_used = used - header,
                            .scratch = head,
                            .store = address_of session->body,
                            .store_limit = most,
                        };

                        if (response.body_kind == HTTP_BODY_LENGTH &&
                            response.body_length > most)
                                status = HTTP_MALFORMED;
                        else if (!network_deadline_begin(address_of body.deadline,
                                                         HTTP_BODY_SECONDS, 0))
                                status = HTTP_NO_REPLY;
                        else
                                status = http_copy_body(address_of body, -1,
                                                        address_of response);
                }
                http_link_close(address_of link);
                break;
        }
        byte_store_release(address_of request);
        byte_store_release(address_of cookie);
        return status;
}

/* ---- the page, read ---- */

/*
        HTML as it is written, not as it is specified: a tag is '<' and a
        letter, its name, its attributes (a name, and a value quoted either
        way or bare) and '>'; "</" closes; a comment runs to "-->"; anything
        else that starts '<' and is no tag is text. script, style and
        template are passed over whole, and so is a textarea's text, which is
        its value; noscript is read as text, as a browser with no script
        reads it, which is where many portals put the form that works
        without one. A character reference is the five named ones that
        matter, &nbsp; and the numeric ones, as UTF-8; any other is left as
        written.
*/
typedef struct
{
        portal_page address_to page;
        //      The form fields are in, or none (~0).
        positive form;
        //      An open <button>, <select>, <option>, <label> and <a>: what
        //      their text goes to.
        positive button;
        positive select;
        bool option_any;
        bool option_selected;
        bool in_option;
        bool in_label;
        positive label_field;
        portal_span label_for;
        positive label_from;
        positive link_from;
        portal_span link_href;
        bool line_ended;
        bool space;
        bool in_title;
} portal_reader;

#define PORTAL_NONE (~(positive)0)

/* An attribute of a tag's text (from after its name to its '>'), raw. */
static bool portal_attribute(const p8 address_to tag, positive length,
                             const char address_to want,
                             const p8 address_to address_to value,
                             positive address_to value_length)
{
        positive want_length = string_length((string_address)want);
        positive at = 0;

        while (at < length)
        {
                positive name;
                positive name_length;
                const p8 address_to found = (const p8 address_to) "";
                positive found_length = 0;

                while (at < length && (tag[at] <= ' ' || tag[at] == '/'))
                        at++;
                name = at;
                while (at < length && tag[at] > ' ' && tag[at] != '=' &&
                       tag[at] != '>' && !(tag[at] == '/' && at > name))
                        at++;
                name_length = at - name;
                if (!name_length)
                {
                        at++;
                        continue;
                }
                while (at < length && tag[at] <= ' ')
                        at++;
                if (at < length && tag[at] == '=')
                {
                        at++;
                        while (at < length && tag[at] <= ' ')
                                at++;
                        if (at < length && (tag[at] == '"' || tag[at] == '\''))
                        {
                                p8 quote = tag[at++];

                                found = tag + at;
                                while (at < length && tag[at] != quote)
                                        at++;
                                found_length = (positive)(tag + at - found);
                                at++;
                        }
                        else
                        {
                                found = tag + at;
                                while (at < length && tag[at] > ' ' && tag[at] != '>')
                                        at++;
                                found_length = (positive)(tag + at - found);
                        }
                }
                if (name_length == want_length &&
                    !memory_compare_ascii_case(tag + name, want, want_length))
                {
                        address_to value = found;
                        address_to value_length = found_length;
                        return true;
                }
        }
        return false;
}

//      A code point as UTF-8, or nothing for one that is no character.
static positive portal_utf8(p32 code, p8 address_to into)
{
        if (!code || code > 0x10ffff || (code >= 0xd800 && code < 0xe000))
                return 0;
        if (code < 0x80)
                return into[0] = (p8)code, 1;
        if (code < 0x800)
                return into[0] = (p8)(0xc0 | code >> 6),
                       into[1] = (p8)(0x80 | (code & 63)), 2;
        if (code < 0x10000)
                return into[0] = (p8)(0xe0 | code >> 12),
                       into[1] = (p8)(0x80 | (code >> 6 & 63)),
                       into[2] = (p8)(0x80 | (code & 63)), 3;
        return into[0] = (p8)(0xf0 | code >> 18),
               into[1] = (p8)(0x80 | (code >> 12 & 63)),
               into[2] = (p8)(0x80 | (code >> 6 & 63)),
               into[3] = (p8)(0x80 | (code & 63)), 4;
}

/* Text with its references decoded into a store, whitespace kept. */
static fn portal_decode(const p8 address_to text, positive length,
                        byte_store address_to into)
{
        static const struct
        {
                const char address_to name;
                p32 code;
        } named[] = {
            {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
            {"nbsp", ' '}, {"copy", 0xa9}, {"reg", 0xae}, {"trade", 0x2122},
            {"euro", 0x20ac}, {"pound", 0xa3}, {"deg", 0xb0}, {"middot", 0xb7},
            {"laquo", 0xab}, {"raquo", 0xbb}, {"hellip", 0x2026}, {"ndash", 0x2013},
            {"mdash", 0x2014}, {"lsquo", 0x2018}, {"rsquo", 0x2019},
            {"ldquo", 0x201c}, {"rdquo", 0x201d}, {"bull", 0x2022},
            {"agrave", 0xe0}, {"aacute", 0xe1}, {"acirc", 0xe2}, {"auml", 0xe4},
            {"aring", 0xe5}, {"ccedil", 0xe7}, {"egrave", 0xe8}, {"eacute", 0xe9},
            {"ecirc", 0xea}, {"iacute", 0xed}, {"ntilde", 0xf1}, {"oacute", 0xf3},
            {"ocirc", 0xf4}, {"ouml", 0xf6}, {"oslash", 0xf8}, {"uacute", 0xfa},
            {"uuml", 0xfc}, {"szlig", 0xdf}, {"Auml", 0xc4}, {"Aring", 0xc5},
            {"Eacute", 0xc9}, {"Ouml", 0xd6}, {"Oslash", 0xd8}, {"Uuml", 0xdc}};

        into->used = 0;
        (void)portal_put(into, "", 0);
        for (positive at = 0; at < length; at++)
        {
                positive stop = at + 1;
                p8 bytes[4];
                positive count = 0;

                if (text[at] != '&')
                {
                        (void)portal_put(into, text + at, 1);
                        continue;
                }
                while (stop < length && stop - at < 12 && text[stop] != ';' &&
                       text[stop] != '&' && text[stop] > ' ')
                        stop++;
                if (stop < length && text[stop] == ';' && stop > at + 1)
                {
                        if (text[at + 1] == '#')
                        {
                                bool hex = stop > at + 2 && (text[at + 2] | 32) == 'x';
                                p32 code = 0;
                                bool digits = stop > at + 2 + hex;

                                for (positive i = at + 2 + hex; digits && i < stop; i++)
                                {
                                        p8 digit = portal_hex_digit(text[i]);

                                        digits = hex ? digit < 16 : digit < 10;
                                        code = code > 0x10ffff ? code
                                                               : code * (hex ? 16 : 10) + digit;
                                }
                                count = digits ? portal_utf8(code, bytes) : 0;
                        }
                        else
                                for (positive i = 0; i < array_count(named) && !count; i++)
                                        if (string_length((string_address)named[i].name) == stop - at - 1 &&
                                            !memory_compare(text + at + 1, named[i].name, stop - at - 1))
                                                count = portal_utf8(named[i].code, bytes);
                }
                if (count)
                {
                        (void)portal_put(into, bytes, count);
                        at = stop;
                }
                else
                        (void)portal_put(into, "&", 1);
        }
}

static portal_span portal_keep_decoded(portal_page address_to page,
                                       const p8 address_to text, positive length)
{
        byte_store decoded = {0};
        portal_span span;

        portal_decode(text, length, address_of decoded);
        span = portal_keep(page, decoded.bytes, decoded.used);
        byte_store_release(address_of decoded);
        return span;
}

static fn portal_text_line(portal_reader address_to reader)
{
        if (!reader->line_ended)
                (void)portal_put(address_of reader->page->text, "\n", 1);
        reader->line_ended = true;
        reader->space = false;
}

/* Visible text, its runs of whitespace one space, to where it is going. */
static fn portal_text(portal_reader address_to reader, const p8 address_to text,
                      positive length)
{
        portal_page address_to page = reader->page;
        byte_store decoded = {0};

        portal_decode(text, length, address_of decoded);
        for (positive at = 0; at < decoded.used; at++)
        {
                p8 byte = decoded.bytes[at];

                if (byte <= ' ')
                {
                        reader->space = reader->in_title || !reader->line_ended;
                        continue;
                }
                if (reader->in_title)
                {
                        //      The title's text is kept apart, after the strings.
                        if (reader->space && page->title.length)
                                (void)portal_put(address_of page->strings, " ", 1),
                                    page->title.length++;
                        if (!page->title.length)
                                page->title.at = page->strings.used;
                        (void)portal_put(address_of page->strings, address_of byte, 1);
                        page->title.length++;
                        reader->space = false;
                        continue;
                }
                if (reader->in_option || reader->select != PORTAL_NONE)
                        continue;
                if (reader->space)
                        (void)portal_put(address_of page->text, " ", 1);
                (void)portal_put(address_of page->text, address_of byte, 1);
                reader->space = false;
                reader->line_ended = false;
        }
        byte_store_release(address_of decoded);
}

static bool portal_tag_is(const p8 address_to name, positive length,
                          const char address_to want)
{
        return length == string_length((string_address)want) &&
               !memory_compare_ascii_case(name, want, length);
}

static bool portal_tag_block(const p8 address_to name, positive length)
{
        static const char address_to const blocks[] = {
            "p", "div", "br", "h1", "h2", "h3", "h4", "h5", "h6", "li", "tr",
            "td", "th", "ul", "ol", "table", "section", "article", "header",
            "footer", "main", "form", "dd", "dt", "blockquote", "center",
            "hr", "fieldset", "legend", "nav", "aside", "address", "pre"};

        for (positive at = 0; at < array_count(blocks); at++)
                if (portal_tag_is(name, length, blocks[at]))
                        return true;
        return false;
}

static portal_field address_to portal_field_add(portal_page address_to page,
                                                p8 kind, positive form)
{
        portal_field address_to field;

        if (!array_store_reserve(page->fields, page->field_room, page->field_count,
                                 page->field_count + 1, 16))
                return null;
        field = page->fields + page->field_count++;
        memory_fill(field, 0, sizeof *field);
        field->kind = kind;
        field->form = form;
        return field;
}

//      The words of a payment card's fields, by name or autocomplete.
static bool portal_payment_named(const p8 address_to text, positive length)
{
        static const char address_to const words[] = {
            "cc-", "card", "cvv", "cvc", "csc", "iban", "expiry", "exp-month",
            "exp-year"};

        for (positive at = 0; at < array_count(words); at++)
                if (memory_search_ascii_case((address_any)text, length, words[at],
                                             string_length((string_address)words[at])))
                        return true;
        return false;
}

static fn portal_input(portal_reader address_to reader, const p8 address_to tag,
                       positive length, bool textarea)
{
        portal_page address_to page = reader->page;
        const p8 address_to type = (const p8 address_to) "text";
        positive type_length = 4;
        const p8 address_to value;
        positive value_length;
        portal_field address_to field;
        p8 kind = PORTAL_FIELD_TEXT;

        if (reader->form == PORTAL_NONE)
                return;
        if (!textarea)
                (void)portal_attribute(tag, length, "type", address_of type,
                                       address_of type_length);
        if (textarea)
                kind = PORTAL_FIELD_TEXTAREA;
        else if (portal_tag_is(type, type_length, "hidden"))
                kind = PORTAL_FIELD_HIDDEN;
        else if (portal_tag_is(type, type_length, "password"))
                kind = PORTAL_FIELD_PASSWORD;
        else if (portal_tag_is(type, type_length, "checkbox"))
                kind = PORTAL_FIELD_CHECKBOX;
        else if (portal_tag_is(type, type_length, "radio"))
                kind = PORTAL_FIELD_RADIO;
        else if (portal_tag_is(type, type_length, "submit"))
                kind = PORTAL_FIELD_SUBMIT;
        else if (portal_tag_is(type, type_length, "image"))
                kind = PORTAL_FIELD_IMAGE;
        else if (portal_tag_is(type, type_length, "button") ||
                 portal_tag_is(type, type_length, "reset") ||
                 portal_tag_is(type, type_length, "file"))
                return;
        if (!(field = portal_field_add(page, kind, reader->form)))
                return;
        field->type = portal_keep(page, type, type_length);
        if (portal_attribute(tag, length, "name", address_of value, address_of value_length))
                field->name = portal_keep_decoded(page, value, value_length);
        if (portal_attribute(tag, length, "id", address_of value, address_of value_length))
                field->id = portal_keep_decoded(page, value, value_length);
        if (portal_attribute(tag, length, "value", address_of value, address_of value_length))
                field->value = portal_keep_decoded(page, value, value_length);
        else if (kind == PORTAL_FIELD_CHECKBOX || kind == PORTAL_FIELD_RADIO)
                field->value = portal_keep(page, (const p8 address_to) "on", 2);
        if (portal_attribute(tag, length, "aria-label", address_of value, address_of value_length) ||
            portal_attribute(tag, length, "placeholder", address_of value, address_of value_length) ||
            portal_attribute(tag, length, "title", address_of value, address_of value_length) ||
            (kind == PORTAL_FIELD_IMAGE &&
             portal_attribute(tag, length, "alt", address_of value, address_of value_length)))
                field->label = portal_keep_decoded(page, value, value_length);
        if (portal_attribute(tag, length, "checked", address_of value, address_of value_length))
                field->flags |= PORTAL_CHECKED;
        if (portal_attribute(tag, length, "required", address_of value, address_of value_length))
                field->flags |= PORTAL_REQUIRED;
        if ((portal_attribute(tag, length, "autocomplete", address_of value, address_of value_length) &&
             portal_payment_named(value, value_length)) ||
            portal_payment_named(portal_at(page, field->name), field->name.length))
                field->flags |= PORTAL_PAYMENT;
        if (reader->in_label && reader->label_field == PORTAL_NONE)
                reader->label_field = page->field_count - 1;
}

/* The words that say a checkbox accepts the terms, and the ones that say it
   asks for something else, which Accept never ticks. */
static bool portal_accept_words(const portal_page address_to page, portal_span span)
{
        static const char address_to const yes[] = {
            "accept", "agree", "terms", "condition", "tos", "policy", "consent",
            "aup", "rules", "agb", "accetto", "acepto", "j'accepte", "akzept"};
        static const char address_to const no[] = {
            "newsletter", "marketing", "offer", "promo", "subscribe", "news",
            "partner", "advert", "updates"};

        for (positive at = 0; at < array_count(no); at++)
                if (portal_span_has(page, span, no[at]))
                        return false;
        for (positive at = 0; at < array_count(yes); at++)
                if (portal_span_has(page, span, yes[at]))
                        return true;
        return false;
}

static fn portal_open_tag(portal_reader address_to reader, const p8 address_to name,
                          positive name_length, const p8 address_to tag,
                          positive length)
{
        portal_page address_to page = reader->page;
        const p8 address_to value;
        positive value_length;

        if (portal_tag_block(name, name_length))
                portal_text_line(reader);
        if (portal_tag_is(name, name_length, "li"))
                (void)portal_put(address_of page->text, "- ", 2), reader->line_ended = false;
        if (portal_tag_is(name, name_length, "form"))
        {
                portal_form address_to form;

                if (!array_store_reserve(page->forms, page->form_room, page->form_count,
                                         page->form_count + 1, 4))
                        return;
                form = page->forms + page->form_count;
                memory_fill(form, 0, sizeof *form);
                if (portal_attribute(tag, length, "action", address_of value, address_of value_length))
                {
                        form->action = portal_keep_decoded(page, value, value_length);
                        form->scripted = portal_span_has(page, form->action, "javascript:");
                }
                if (portal_attribute(tag, length, "method", address_of value, address_of value_length))
                        form->post = portal_tag_is(value, value_length, "post");
                reader->form = page->form_count++;
        }
        else if (portal_tag_is(name, name_length, "input"))
                portal_input(reader, tag, length, false);
        else if (portal_tag_is(name, name_length, "button") && reader->form != PORTAL_NONE)
        {
                const p8 address_to type = (const p8 address_to) "submit";
                positive type_length = 6;
                portal_field address_to field;

                (void)portal_attribute(tag, length, "type", address_of type, address_of type_length);
                if (!portal_tag_is(type, type_length, "submit") ||
                    !(field = portal_field_add(page, PORTAL_FIELD_SUBMIT, reader->form)))
                        return;
                if (portal_attribute(tag, length, "name", address_of value, address_of value_length))
                        field->name = portal_keep_decoded(page, value, value_length);
                if (portal_attribute(tag, length, "value", address_of value, address_of value_length))
                        field->value = portal_keep_decoded(page, value, value_length);
                reader->button = page->field_count - 1;
        }
        else if (portal_tag_is(name, name_length, "select") && reader->form != PORTAL_NONE)
        {
                portal_field address_to field = portal_field_add(page, PORTAL_FIELD_SELECT, reader->form);

                if (!field)
                        return;
                if (portal_attribute(tag, length, "name", address_of value, address_of value_length))
                        field->name = portal_keep_decoded(page, value, value_length);
                reader->select = page->field_count - 1;
                reader->option_any = false;
                reader->option_selected = false;
        }
        else if (portal_tag_is(name, name_length, "option") && reader->select != PORTAL_NONE)
        {
                portal_field address_to field = page->fields + reader->select;
                bool selected = portal_attribute(tag, length, "selected", address_of value,
                                                 address_of value_length);

                /* The option a select sends: the first selected one, or
                   the first there is. */
                reader->in_option = true;
                if ((selected && !reader->option_selected) || !reader->option_any)
                {
                        field->value.length = 0;
                        if (portal_attribute(tag, length, "value", address_of value,
                                             address_of value_length))
                                field->value = portal_keep_decoded(page, value, value_length);
                }
                reader->option_selected |= selected;
                reader->option_any = true;
        }
        else if (portal_tag_is(name, name_length, "label"))
        {
                reader->in_label = true;
                reader->label_field = PORTAL_NONE;
                reader->label_from = page->text.used;
                reader->label_for.length = 0;
                if (portal_attribute(tag, length, "for", address_of value, address_of value_length))
                        reader->label_for = portal_keep_decoded(page, value, value_length);
        }
        else if (portal_tag_is(name, name_length, "a"))
        {
                reader->link_from = page->text.used;
                reader->link_href.length = 0;
                if (portal_attribute(tag, length, "href", address_of value, address_of value_length))
                        reader->link_href = portal_keep_decoded(page, value, value_length);
        }
        else if (portal_tag_is(name, name_length, "img") &&
                 portal_attribute(tag, length, "alt", address_of value, address_of value_length))
                portal_text(reader, value, value_length);
}

static fn portal_close_tag(portal_reader address_to reader, const p8 address_to name,
                           positive name_length)
{
        portal_page address_to page = reader->page;

        if (portal_tag_block(name, name_length))
                portal_text_line(reader);
        if (portal_tag_is(name, name_length, "form"))
                reader->form = PORTAL_NONE;
        else if (portal_tag_is(name, name_length, "select"))
                reader->select = PORTAL_NONE, reader->in_option = false;
        else if (portal_tag_is(name, name_length, "option"))
                reader->in_option = false;
        else if (portal_tag_is(name, name_length, "label") && reader->in_label)
        {
                positive target = reader->label_field;
                portal_span words = {0, 0};
                positive from = reader->label_from;

                reader->in_label = false;
                while (from < page->text.used && page->text.bytes[from] <= ' ')
                        from++;
                if (page->text.used <= from)
                        return;
                words = portal_keep(page, page->text.bytes + from, page->text.used - from);
                if (reader->label_for.length)
                {
                        if (array_store_reserve(page->labels, page->label_room, page->label_count,
                                                page->label_count + 2, 8))
                        {
                                page->labels[page->label_count++] = reader->label_for;
                                page->labels[page->label_count++] = words;
                        }
                        return;
                }
                if (target != PORTAL_NONE && target < page->field_count)
                        page->fields[target].label = words;
        }
        else if (portal_tag_is(name, name_length, "a") && reader->link_href.length)
        {
                /* A link whose words say terms, conditions or policy is the
                   page's terms, the first one. */
                portal_span words = {0, 0};

                if (page->text.used > reader->link_from)
                        words = portal_keep(page, page->text.bytes + reader->link_from,
                                            page->text.used - reader->link_from);
                if (!page->terms.length &&
                    (portal_span_has(page, words, "terms") ||
                     portal_span_has(page, words, "conditions") ||
                     portal_span_has(page, words, "policy") ||
                     portal_span_has(page, words, "agb") ||
                     portal_span_has(page, reader->link_href, "terms")))
                        page->terms = reader->link_href;
                reader->link_href.length = 0;
        }
        else if (portal_tag_is(name, name_length, "button"))
                reader->button = PORTAL_NONE;
}

//      Where the raw text of an element ends: its closing tag, or the page's end.
static positive portal_raw_end(const p8 address_to html, positive size, positive at,
                               const p8 address_to name, positive name_length,
                               positive address_to after)
{
        while (at + 2 + name_length <= size)
        {
                const p8 address_to close = memory_search(html + at, size - at, "</", 2);
                positive found;

                if (!close)
                        break;
                found = (positive)(close - html);
                if (found + 2 + name_length <= size &&
                    !memory_compare_ascii_case(html + found + 2, name, name_length))
                {
                        const p8 address_to gt = memory_first_of(html + found, '>', size - found);

                        address_to after = gt ? (positive)(gt - html) + 1 : size;
                        return found;
                }
                at = found + 2;
        }
        address_to after = size;
        return size;
}

/* A page's HTML into page: its text, its title, its forms and fields, the
   link to its terms, and whether it runs script. */
static fn portal_read(const p8 address_to html, positive size, portal_page address_to page)
{
        portal_reader reader = {.page = page, .form = PORTAL_NONE,
                                .button = PORTAL_NONE, .select = PORTAL_NONE,
                                .label_field = PORTAL_NONE, .line_ended = true};
        positive at = 0;

        memory_fill(page, 0, sizeof *page);
        (void)portal_put(address_of page->strings, "", 0);
        (void)portal_put(address_of page->text, "", 0);
        while (at < size)
        {
                positive start = at;
                const p8 address_to lt = memory_first_of(html + at, '<', size - at);
                positive stop = lt ? (positive)(lt - html) : size;
                positive name;
                positive name_length;
                positive close;
                bool closing;

                if (stop > start)
                {
                        if (reader.button != PORTAL_NONE &&
                            !page->fields[reader.button].label.length)
                        {
                                byte_store decoded = {0};
                                positive from = 0;
                                positive to;

                                portal_decode(html + start, stop - start, address_of decoded);
                                while (from < decoded.used && decoded.bytes[from] <= ' ')
                                        from++;
                                to = decoded.used;
                                while (to > from && decoded.bytes[to - 1] <= ' ')
                                        to--;
                                if (to > from)
                                        page->fields[reader.button].label =
                                            portal_keep(page, decoded.bytes + from, to - from);
                                byte_store_release(address_of decoded);
                        }
                        else if (reader.button == PORTAL_NONE)
                                portal_text(address_of reader, html + start, stop - start);
                }
                if (stop >= size)
                        break;
                at = stop;
                if (at + 4 <= size && !memory_compare(html + at, "<!--", 4))
                {
                        const p8 address_to tail = memory_search(html + at + 4, size - at - 4, "-->", 3);

                        at = tail ? (positive)(tail - html) + 3 : size;
                        continue;
                }
                if (at + 1 < size && (html[at + 1] == '!' || html[at + 1] == '?'))
                {
                        const p8 address_to gt = memory_first_of(html + at, '>', size - at);

                        at = gt ? (positive)(gt - html) + 1 : size;
                        continue;
                }
                closing = at + 1 < size && html[at + 1] == '/';
                name = at + 1 + closing;
                if (name >= size || !((html[name] | 32) >= 'a' && (html[name] | 32) <= 'z'))
                {
                        if (reader.button == PORTAL_NONE)
                                portal_text(address_of reader, html + at, 1);
                        at++;
                        continue;
                }
                name_length = 0;
                while (name + name_length < size && html[name + name_length] > ' ' &&
                       html[name + name_length] != '>' && html[name + name_length] != '/')
                        name_length++;
                //      The tag's end: its '>', outside any quoted value.
                close = name + name_length;
                {
                        p8 quote = 0;

                        while (close < size && (quote || html[close] != '>'))
                        {
                                if (quote && html[close] == quote)
                                        quote = 0;
                                else if (!quote && (html[close] == '"' || html[close] == '\'') &&
                                         close > 0 && (html[close - 1] == '=' || html[close - 1] <= ' '))
                                        quote = html[close];
                                close++;
                        }
                }
                if (closing)
                {
                        portal_close_tag(address_of reader, html + name, name_length);
                        at = close < size ? close + 1 : size;
                        continue;
                }
                portal_open_tag(address_of reader, html + name, name_length,
                                html + name + name_length, close - name - name_length);
                at = close < size ? close + 1 : size;
                if (portal_tag_is(html + name, name_length, "script") ||
                    portal_tag_is(html + name, name_length, "style") ||
                    portal_tag_is(html + name, name_length, "template"))
                {
                        if (portal_tag_is(html + name, name_length, "script"))
                                page->scripted = true;
                        (void)portal_raw_end(html, size, at, html + name, name_length, address_of at);
                }
                else if (portal_tag_is(html + name, name_length, "title"))
                {
                        positive after;
                        positive stop_at = portal_raw_end(html, size, at, html + name,
                                                          name_length, address_of after);

                        if (!page->title.length)
                        {
                                reader.in_title = true;
                                reader.space = false;
                                portal_text(address_of reader, html + at, stop_at - at);
                                reader.in_title = false;
                        }
                        at = after;
                }
                else if (portal_tag_is(html + name, name_length, "textarea"))
                {
                        positive after;
                        positive stop_at = portal_raw_end(html, size, at, html + name,
                                                          name_length, address_of after);

                        if (reader.form != PORTAL_NONE)
                        {
                                portal_input(address_of reader, html + name + name_length,
                                             close - name - name_length, true);
                                if (page->field_count &&
                                    page->fields[page->field_count - 1].kind == PORTAL_FIELD_TEXTAREA)
                                        page->fields[page->field_count - 1].value =
                                            portal_keep_decoded(page, html + at, stop_at - at);
                        }
                        at = after;
                }
        }
        portal_text_line(address_of reader);
        //      The labels named by id, each to its field.
        for (positive at = 0; at + 1 < page->label_count; at += 2)
                for (positive i = 0; i < page->field_count; i++)
                        if (page->fields[i].id.length == page->labels[at].length &&
                            !memory_compare(portal_at(page, page->fields[i].id),
                                            portal_at(page, page->labels[at]),
                                            page->labels[at].length))
                                page->fields[i].label = page->labels[at + 1];
        /* A checkbox ticked by Accept: one already ticked, one that is
           required, or one whose words say it accepts terms. */
        for (positive i = 0; i < page->field_count; i++)
        {
                portal_field address_to field = page->fields + i;

                if (field->kind == PORTAL_FIELD_CHECKBOX &&
                    (field->flags & (PORTAL_CHECKED | PORTAL_REQUIRED) ||
                     portal_accept_words(page, field->label) ||
                     portal_accept_words(page, field->name)))
                        field->flags |= PORTAL_TICK;
        }
}

/* ---- the form that signs in ---- */

static bool portal_field_typed(p8 kind)
{
        return kind == PORTAL_FIELD_TEXT || kind == PORTAL_FIELD_PASSWORD ||
               kind == PORTAL_FIELD_TEXTAREA;
}

/*
        Of a page's forms, the one that signs in: none whose action is script;
        then the most points, a way to submit it four, words of accepting on
        it (its buttons, its checkboxes, its action) three, each field to type
        one less, and a search box (one typed field, GET, named q, s, search or
        query) or a card's fields five less. PORTAL_NONE when there is no form.
*/
static positive portal_form_choose(const portal_page address_to page)
{
        positive best = PORTAL_NONE;
        b64 best_score = 0;

        for (positive form = 0; form < page->form_count; form++)
        {
                b64 score = 0;
                positive typed = 0;
                bool submit = false;
                bool accepting = portal_span_has(page, page->forms[form].action, "login") ||
                                 portal_span_has(page, page->forms[form].action, "accept") ||
                                 portal_span_has(page, page->forms[form].action, "auth");
                bool searching = false;
                bool paying = false;

                if (page->forms[form].scripted)
                        continue;
                for (positive at = 0; at < page->field_count; at++)
                {
                        const portal_field address_to field = page->fields + at;

                        if (field->form != form)
                                continue;
                        if (field->kind == PORTAL_FIELD_SUBMIT || field->kind == PORTAL_FIELD_IMAGE)
                        {
                                submit = true;
                                accepting |= portal_accept_words(page, field->label) ||
                                             portal_accept_words(page, field->value) ||
                                             portal_span_has(page, field->label, "connect") ||
                                             portal_span_has(page, field->value, "connect") ||
                                             portal_span_has(page, field->label, "continue") ||
                                             portal_span_has(page, field->value, "continue");
                        }
                        if (field->kind == PORTAL_FIELD_CHECKBOX && field->flags & PORTAL_TICK)
                                accepting = true;
                        paying |= (field->flags & PORTAL_PAYMENT) != 0;
                        if (portal_field_typed(field->kind))
                        {
                                typed++;
                                searching |= portal_span_is(page, field->name, "q") ||
                                             portal_span_is(page, field->name, "s") ||
                                             portal_span_is(page, field->name, "search") ||
                                             portal_span_is(page, field->name, "query");
                        }
                }
                score = 10 + (submit ? 4 : 0) + (accepting ? 3 : 0) - (b64)typed -
                        (searching && typed == 1 && !page->forms[form].post ? 5 : 0) -
                        (paying ? 5 : 0);
                if (best == PORTAL_NONE || score > best_score)
                        best = form, best_score = score;
        }
        return best;
}

/* The chosen form's button: the first that says it accepts or connects, or
   the first there is. PORTAL_NONE for a form submitted with none. */
static positive portal_form_button(const portal_page address_to page, positive form)
{
        positive first = PORTAL_NONE;

        for (positive at = 0; at < page->field_count; at++)
        {
                const portal_field address_to field = page->fields + at;

                if (field->form != form ||
                    (field->kind != PORTAL_FIELD_SUBMIT && field->kind != PORTAL_FIELD_IMAGE))
                        continue;
                if (first == PORTAL_NONE)
                        first = at;
                if (portal_accept_words(page, field->label) ||
                    portal_accept_words(page, field->value) ||
                    portal_span_has(page, field->label, "connect") ||
                    portal_span_has(page, field->value, "connect"))
                        return at;
        }
        return first;
}

/* ---- the record of a page ---- */

static const char address_to const portal_kinds[] = {
    "", "hidden", "text", "password", "checkbox", "radio", "submit", "image",
    "select", "textarea"};

static bool portal_put_value(byte_store address_to out, const portal_page address_to page,
                             portal_span span)
{
        return portal_put(out, " ", 1) &&
               portal_put_escaped(out, portal_at(page, span), span.length);
}

/*
        The record a child writes of the page it read at url:

            page URL
            title WORDS
            form ACTION get|post            the chosen form, its action whole
            field KIND FLAGS NAME VALUE LABEL TYPE   each of the chosen form's
            button INDEX                     the field that is its button
            text LINE                        each line of the visible text
            terms URL
            scripted                         the page runs script
            chain HOST                       each host the redirects went through
            cookie HOST h|d[s] NAME=VALUE    each cookie the portal set

        FLAGS are c (checked), r (required), p (payment) and t (Accept ticks
        it), or "-".
*/
static bool portal_record_page(byte_store address_to out, const portal_page address_to page,
                               string_address url)
{
        positive form = portal_form_choose(page);
        positive button = form == PORTAL_NONE ? PORTAL_NONE : portal_form_button(page, form);
        positive line = 0;
        bool ok;

        ok = portal_puts(out, "page ") &&
             portal_put_escaped(out, url, string_length(url)) &&
             portal_puts(out, "\ntitle") && portal_put_value(out, page, page->title) &&
             portal_puts(out, "\n");
        if (ok && page->scripted)
                ok = portal_puts(out, "scripted -\n");
        if (ok && page->terms.length)
        {
                p8 resolved[HTTP_URL_MAX];

                if (!portal_resolve(url, portal_at(page, page->terms), page->terms.length,
                                    resolved))
                        ok = portal_puts(out, "terms ") &&
                             portal_put_escaped(out, resolved, string_length(resolved)) &&
                             portal_puts(out, "\n");
        }
        if (ok && form != PORTAL_NONE)
        {
                p8 action[HTTP_URL_MAX];
                const portal_form address_to chosen = page->forms + form;

                if (portal_resolve(url, portal_at(page, chosen->action),
                                   chosen->action.length, action))
                        action[0] = end;
                ok = portal_puts(out, "form ") &&
                     portal_put_escaped(out, action, string_length(action)) &&
                     portal_puts(out, chosen->post ? " post\n" : " get\n");
                for (positive at = 0, index = 0; ok && at < page->field_count; at++)
                {
                        const portal_field address_to field = page->fields + at;
                        p8 flags[5];
                        positive count = 0;

                        if (field->form != form)
                                continue;
                        if (field->flags & PORTAL_CHECKED)
                                flags[count++] = 'c';
                        if (field->flags & PORTAL_REQUIRED)
                                flags[count++] = 'r';
                        if (field->flags & PORTAL_PAYMENT)
                                flags[count++] = 'p';
                        if (field->flags & PORTAL_TICK)
                                flags[count++] = 't';
                        ok = portal_puts(out, "field ") &&
                             portal_puts(out, portal_kinds[field->kind]) &&
                             portal_puts(out, " ") &&
                             portal_put_escaped(out, flags, count) &&
                             portal_put_value(out, page, field->name) &&
                             portal_put_value(out, page, field->value) &&
                             portal_put_value(out, page, field->label) &&
                             portal_put_value(out, page, field->type) &&
                             portal_puts(out, "\n");
                        if (ok && at == button)
                        {
                                p8 number[24];

                                number[positive_into(number, index)] = end;
                                ok = portal_puts(out, "button ") &&
                                     portal_puts(out, (const char *)number) &&
                                     portal_puts(out, "\n");
                        }
                        index++;
                }
        }
        while (ok && line < page->text.used)
        {
                positive stop = line;

                while (stop < page->text.used && page->text.bytes[stop] != '\n')
                        stop++;
                if (stop > line)
                        ok = portal_puts(out, "text ") &&
                             portal_put_escaped(out, page->text.bytes + line, stop - line) &&
                             portal_puts(out, "\n");
                line = stop + 1;
        }
        return ok;
}

/* The first value of the first line that starts with word, unescaped, or
   false. */
static bool portal_record_get(const byte_store address_to record, const char address_to word,
                              byte_store address_to into)
{
        positive cursor = 0;
        const p8 address_to line;
        positive length;

        while (portal_line_next(record, address_of cursor, address_of line, address_of length))
                if (portal_line_is(line, length, word))
                {
                        positive at = string_length((string_address)word) + 1;

                        return portal_token(line, length, address_of at, into);
                }
        return false;
}

/* ---- the form, as the record says it ---- */

//      One value urlencoded, as a form is: alphanumerics and *-._ kept, space +.
static bool portal_form_put(byte_store address_to into, const p8 address_to data, positive length)
{
        static const p8 hex[] = "0123456789ABCDEF";

        for (positive at = 0; at < length; at++)
        {
                p8 byte = data[at];
                p8 three[3] = {'%', hex[byte >> 4], hex[byte & 15]};
                bool plain = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                             (byte >= '0' && byte <= '9') || byte == '*' || byte == '-' ||
                             byte == '.' || byte == '_';

                if (!(plain ? portal_put(into, address_of byte, 1)
                            : byte == ' ' ? portal_put(into, "+", 1)
                                          : portal_put(into, three, 3)))
                        return false;
        }
        return true;
}

static bool portal_form_pair(byte_store address_to into, const byte_store address_to name,
                             const p8 address_to value, positive length)
{
        if (!name->used)
                return true;
        return (!into->used || portal_put(into, "&", 1)) &&
               portal_form_put(into, name->bytes, name->used) &&
               portal_put(into, "=", 1) && portal_form_put(into, value, length);
}

typedef struct
{
        byte_store kind;
        byte_store flags;
        byte_store name;
        byte_store value;
        byte_store label;
        byte_store type;
} portal_line_field;

static fn portal_line_field_forget(portal_line_field address_to field)
{
        byte_store_release(address_of field->kind);
        byte_store_release(address_of field->flags);
        byte_store_release(address_of field->name);
        byte_store_release(address_of field->value);
        byte_store_release(address_of field->label);
        byte_store_release(address_of field->type);
}

static bool portal_line_field_read(const p8 address_to line, positive length,
                                   portal_line_field address_to field)
{
        positive at = 6;

        return portal_token(line, length, address_of at, address_of field->kind) &&
               portal_token(line, length, address_of at, address_of field->flags) &&
               portal_token(line, length, address_of at, address_of field->name) &&
               portal_token(line, length, address_of at, address_of field->value) &&
               portal_token(line, length, address_of at, address_of field->label) &&
               portal_token(line, length, address_of at, address_of field->type);
}

static bool portal_store_is(const byte_store address_to store, const char address_to word)
{
        return store->used == string_length((string_address)word) &&
               !memory_compare(store->bytes, word, store->used);
}

static bool portal_flag(const portal_line_field address_to field, p8 flag)
{
        return field->flags.used && memory_first_of(field->flags.bytes, flag, field->flags.used);
}

static bool portal_field_typed_word(const portal_line_field address_to field)
{
        return portal_store_is(address_of field->kind, "text") ||
               portal_store_is(address_of field->kind, "password") ||
               portal_store_is(address_of field->kind, "textarea");
}

/* A value the person gave, from lines "NAME VALUE" (escaped): false when
   none was given for name. */
static bool portal_value_of(const byte_store address_to values, const byte_store address_to name,
                            byte_store address_to into)
{
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        byte_store key = {0};
        bool found = false;

        while (!found && values &&
               portal_line_next(values, address_of cursor, address_of line, address_of length))
        {
                positive at = 0;

                found = portal_token(line, length, address_of at, address_of key) &&
                        key.used == name->used && !memory_compare(key.bytes, name->bytes, key.used) &&
                        portal_token(line, length, address_of at, into);
        }
        byte_store_release(address_of key);
        return found;
}

/*
        What the record's form sends, urlencoded: a hidden field's value; a
        typed one's from values, or the page's own; a checkbox that is ticked
        or that Accept ticks; a radio that is checked; a select's option; and
        the button, its name and value (an image button's x and y at 0). A
        form with a password or a card field, or a typed field left empty
        that is required, is said in missing and the caller decides.
*/
typedef struct
{
        bool password;
        bool payment;
        positive missing;
        positive typed;
} portal_form_facts;

static bool portal_form_body(const byte_store address_to record, const byte_store address_to values,
                             byte_store address_to body, portal_form_facts address_to facts)
{
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        positive index = 0;
        positive button = PORTAL_NONE;
        byte_store number = {0};
        byte_store given = {0};
        portal_line_field field = {0};
        bool ok = true;

        memory_fill(facts, 0, sizeof *facts);
        body->used = 0;
        (void)portal_put(body, "", 0);
        if (portal_record_get(record, "button", address_of number))
                button = string_to_positive(number.bytes);
        while (ok && portal_line_next(record, address_of cursor, address_of line, address_of length))
        {
                if (!portal_line_is(line, length, "field"))
                        continue;
                if (!portal_line_field_read(line, length, address_of field))
                {
                        ok = false;
                        break;
                }
                facts->payment |= portal_flag(address_of field, 'p');
                if (portal_store_is(address_of field.kind, "password"))
                        facts->password = true;
                if (portal_field_typed_word(address_of field))
                {
                        facts->typed++;
                        if (portal_value_of(values, address_of field.name, address_of given))
                                ok = portal_form_pair(body, address_of field.name, given.bytes, given.used);
                        else
                        {
                                if (!field.value.used && portal_flag(address_of field, 'r'))
                                        facts->missing++;
                                ok = portal_form_pair(body, address_of field.name,
                                                      field.value.bytes, field.value.used);
                        }
                }
                else if (portal_store_is(address_of field.kind, "hidden") ||
                         portal_store_is(address_of field.kind, "select"))
                        ok = portal_form_pair(body, address_of field.name,
                                              field.value.bytes, field.value.used);
                else if (portal_store_is(address_of field.kind, "checkbox"))
                {
                        if (portal_flag(address_of field, 'c') || portal_flag(address_of field, 't'))
                                ok = portal_form_pair(body, address_of field.name,
                                                      field.value.bytes, field.value.used);
                }
                else if (portal_store_is(address_of field.kind, "radio"))
                {
                        if (portal_flag(address_of field, 'c'))
                                ok = portal_form_pair(body, address_of field.name,
                                                      field.value.bytes, field.value.used);
                }
                else if (index == button && portal_store_is(address_of field.kind, "image"))
                {
                        //      Where the image was pressed: NAME.x and NAME.y.
                        byte_store x = {0};

                        ok = portal_put(address_of x, field.name.bytes, field.name.used) &&
                             portal_puts(address_of x, field.name.used ? ".x" : "x") &&
                             portal_form_pair(body, address_of x, (const p8 address_to) "0", 1);
                        if (ok)
                                x.bytes[x.used - 1] = 'y';
                        ok = ok && portal_form_pair(body, address_of x, (const p8 address_to) "0", 1);
                        byte_store_release(address_of x);
                }
                else if (index == button)
                        ok = portal_form_pair(body, address_of field.name,
                                              field.value.bytes, field.value.used);
                index++;
        }
        portal_line_field_forget(address_of field);
        byte_store_release(address_of number);
        byte_store_release(address_of given);
        return ok;
}

/* The form's print: its method, its action's host, and each field's kind and
   name but a hidden one's, in order; no value is in it. Two forms with the
   same print ask the same things. 64 hex digits into print. */
static bool portal_form_print(const byte_store address_to record, p8 address_to print)
{
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        byte_store all = {0};
        byte_store action = {0};
        portal_line_field field = {0};
        p8 host[256];
        p8 digest[32];
        bool form = false;

        while (portal_line_next(record, address_of cursor, address_of line, address_of length))
        {
                if (portal_line_is(line, length, "form"))
                {
                        positive at = 5;

                        form = portal_token(line, length, address_of at, address_of action) &&
                               portal_url_host(action.bytes, host) &&
                               portal_puts(address_of all, (const char *)host) &&
                               portal_put(address_of all, line + length - 4, 4);
                }
                else if (portal_line_is(line, length, "field") &&
                         portal_line_field_read(line, length, address_of field) &&
                         !portal_store_is(address_of field.kind, "hidden"))
                        (void)(portal_put(address_of all, "\n", 1) &&
                               portal_put(address_of all, field.kind.bytes, field.kind.used) &&
                               portal_put(address_of all, " ", 1) &&
                               portal_put(address_of all, field.name.bytes, field.name.used));
        }
        if (form)
        {
                crypto_sha256_of(all.bytes, all.used, digest);
                memory_into_hex(print, digest, 32);
                print[64] = end;
        }
        portal_line_field_forget(address_of field);
        byte_store_release(address_of all);
        byte_store_release(address_of action);
        return form;
}

/* ---- the children ---- */

typedef struct
{
        string_address url;
        //      A page's: the record of it. A submit's: the record it submits
        //      (its form, fields, cookies and page) and the values chosen.
        const byte_store address_to record;
        const byte_store address_to form;
        string_address referer;
        bool api;
} portal_ask;

/* The page at ask->url, read, and its record written to answer, with the
   terms page's text when it has one on its own site. */
static bool portal_page_task(address_any context, bipolar answer)
{
        portal_ask address_to ask = context;
        portal_session session = {0};
        portal_page page = {0};
        byte_store out = {0};
        bipolar status = portal_go(address_of session, ask->url, null, null,
                                   PORTAL_PAGE_ACCEPT, HTTP_FETCH_MAX);
        bool ok;

        if (status || session.code < 200 || session.code > 299)
        {
                p8 number[24];

                number[positive_into(number, (positive)(status ? -status : 0))] = end;
                ok = portal_puts(address_of out, "failed ") &&
                     portal_puts(address_of out, (const char *)number) &&
                     portal_puts(address_of out, "\n") &&
                     portal_puts(address_of out, "page ") &&
                     portal_put_escaped(address_of out, session.url,
                                        string_length(session.url)) &&
                     portal_puts(address_of out, "\n");
        }
        else
        {
                portal_read(session.body.bytes, session.body.used, address_of page);
                ok = portal_record_page(address_of out, address_of page, session.url);
                /* The terms, when they are on the page's own site: their
                   text after the page's, under its own word. */
                if (ok && page.terms.length)
                {
                        p8 terms[HTTP_URL_MAX];
                        p8 page_host[256];
                        p8 terms_host[256];
                        portal_session more = {0};

                        if (!portal_resolve(session.url, portal_at(address_of page, page.terms),
                                            page.terms.length, terms) &&
                            portal_url_host(session.url, page_host) &&
                            portal_url_host(terms, terms_host) &&
                            portal_same_site(page_host, terms_host))
                        {
                                more.cookies = session.cookies;
                                if (!portal_go(address_of more, terms, null, session.url,
                                               PORTAL_PAGE_ACCEPT, HTTP_FETCH_MAX) &&
                                    more.code >= 200 && more.code <= 299)
                                {
                                        portal_page read = {0};
                                        positive line = 0;

                                        portal_read(more.body.bytes, more.body.used, address_of read);
                                        while (ok && line < read.text.used)
                                        {
                                                positive stop = line;

                                                while (stop < read.text.used && read.text.bytes[stop] != '\n')
                                                        stop++;
                                                if (stop > line)
                                                        ok = portal_puts(address_of out, "terms-text ") &&
                                                             portal_put_escaped(address_of out, read.text.bytes + line,
                                                                                stop - line) &&
                                                             portal_puts(address_of out, "\n");
                                                line = stop + 1;
                                        }
                                        portal_page_forget(address_of read);
                                }
                                session.cookies = more.cookies;
                                more.cookies = (byte_store){0};
                                portal_session_forget(address_of more);
                        }
                }
        }
        ok = ok && portal_put(address_of out, session.chain.bytes, session.chain.used) &&
             portal_put(address_of out, session.cookies.bytes, session.cookies.used);
        ok = ok && system_write_all((positive)answer, out.bytes, out.used) == out.used;
        portal_page_forget(address_of page);
        portal_session_forget(address_of session);
        byte_store_release(address_of out);
        return ok;
}

/* A submit: ask->form (urlencoded) sent to ask->url as the record's form says,
   with the record's cookies; the answer is where it ended, its code and the
   cookies the jar holds now. */
static bool portal_submit_task(address_any context, bipolar answer)
{
        portal_ask address_to ask = context;
        portal_session session = {0};
        byte_store out = {0};
        positive cursor = 0;
        const p8 address_to line;
        positive length;
        bool post = false;
        bipolar status;
        p8 url[HTTP_URL_MAX];
        p8 number[24];
        bool ok;

        while (portal_line_next(ask->record, address_of cursor, address_of line, address_of length))
        {
                if (portal_line_is(line, length, "cookie"))
                {
                        (void)portal_put(address_of session.cookies, line, length);
                        (void)portal_put(address_of session.cookies, "\n", 1);
                }
                else if (portal_line_is(line, length, "form"))
                        post = length >= 5 && !memory_compare(line + length - 5, " post", 5);
        }
        string_copy_bounded(url, ask->url, sizeof url);
        if (!post)
        {
                //      A GET's form is the action's query, in its place.
                string_address query = string_first_of(url, '?');
                positive at;

                if (query)
                        query[0] = end;
                at = string_length(url);
                if (at + 1 + ask->form->used >= sizeof url)
                        return false;
                url[at++] = '?';
                memory_copy(url + at, ask->form->bytes, ask->form->used);
                url[at + ask->form->used] = end;
        }
        status = portal_go(address_of session, url, post ? ask->form : null, ask->referer,
                           PORTAL_PAGE_ACCEPT, HTTP_FETCH_MAX);
        number[positive_into(number, (positive)(status < 0 ? -status : status))] = end;
        ok = portal_puts(address_of out, "status ") &&
             portal_puts(address_of out, (const char *)number) &&
             portal_puts(address_of out, "\n");
        number[positive_into(number, (positive)session.code)] = end;
        ok = ok && portal_puts(address_of out, "code ") &&
             portal_puts(address_of out, (const char *)number) &&
             portal_puts(address_of out, "\npage ") &&
             portal_put_escaped(address_of out, session.url, string_length(session.url)) &&
             portal_puts(address_of out, "\n") &&
             portal_put(address_of out, session.cookies.bytes, session.cookies.used);
        ok = ok && system_write_all((positive)answer, out.bytes, out.used) == out.used;
        portal_session_forget(address_of session);
        byte_store_release(address_of out);
        return ok;
}

/*
        RFC 8908's API, asked: its JSON's "captive" and "user-portal-url",
        read by a scan that knows strings, their escapes and the two keys,
        and nothing else of JSON. The answer is "captive 1" or "captive 0"
        and, when the API names one, "page URL".
*/
static bool portal_json_string(const p8 address_to json, positive size, positive address_to at,
                               byte_store address_to into)
{
        into->used = 0;
        (void)portal_put(into, "", 0);
        if (address_to at >= size || json[address_to at] != '"')
                return false;
        for (positive i = address_to at + 1; i < size; i++)
        {
                p8 byte = json[i];

                if (byte == '"')
                {
                        address_to at = i + 1;
                        return true;
                }
                if (byte < ' ')
                        return false;
                if (byte == '\\')
                {
                        if (++i >= size)
                                return false;
                        byte = json[i] == 'n' ? '\n' : json[i] == 't' ? '\t'
                               : json[i] == 'u' || json[i] == 'b' || json[i] == 'f' ||
                                       json[i] == 'r' ? 0 : json[i];
                        if (json[i] == 'u')
                                i += 4;
                        if (!byte)
                                continue;
                }
                (void)portal_put(into, address_of byte, 1);
        }
        return false;
}

static bool portal_api_task(address_any context, bipolar answer)
{
        portal_ask address_to ask = context;
        portal_session session = {0};
        byte_store out = {0};
        byte_store key = {0};
        byte_store text = {0};
        positive at = 0;
        b32 captive = -1;
        bool ok = true;

        if (!portal_go(address_of session, ask->url, null, null, PORTAL_API_ACCEPT, 1 << 16) &&
            session.code == 200 && session.tls)
        {
                const p8 address_to json = session.body.bytes;
                positive size = session.body.used;

                while (at < size)
                {
                        if (json[at] != '"')
                        {
                                at++;
                                continue;
                        }
                        if (!portal_json_string(json, size, address_of at, address_of key))
                                break;
                        while (at < size && json[at] <= ' ')
                                at++;
                        if (at >= size || json[at] != ':')
                                continue;
                        at++;
                        while (at < size && json[at] <= ' ')
                                at++;
                        if (key.used == 7 && !memory_compare(key.bytes, "captive", 7))
                                captive = at + 4 <= size && !memory_compare(json + at, "true", 4) ? 1
                                          : at + 5 <= size && !memory_compare(json + at, "false", 5) ? 0
                                                                                                    : captive;
                        else if (key.used == 15 && !memory_compare(key.bytes, "user-portal-url", 15) &&
                                 portal_json_string(json, size, address_of at, address_of text) &&
                                 portal_url_web(text.bytes, text.used))
                                ok = portal_puts(address_of out, "page ") &&
                                     portal_put_escaped(address_of out, text.bytes, text.used) &&
                                     portal_puts(address_of out, "\n");
                }
        }
        if (captive >= 0)
                ok = ok && portal_puts(address_of out, captive ? "captive 1\n" : "captive 0\n");
        ok = ok && (!out.used || system_write_all((positive)answer, out.bytes, out.used) == out.used);
        byte_store_release(address_of key);
        byte_store_release(address_of text);
        byte_store_release(address_of out);
        portal_session_forget(address_of session);
        return ok;
}

//      A task run apart, its record believed or not at all: 0, or an HTTP_ status.
static bipolar portal_apart(net_apart_task task, portal_ask address_to ask,
                            byte_store address_to record)
{
        bipolar ran;

        record->used = 0;
        ran = net_apart(task, ask, -1, record, HTTP_FETCH_MAX * 4, false);
        if (ran != NET_APART_OK)
        {
                byte_store_release(record);
                return ran == NET_APART_UNCONFINED ? HTTP_CONFINE : HTTP_APART;
        }
        if (!portal_record_believed(record))
        {
                byte_store_release(record);
                return HTTP_APART;
        }
        return HTTP_OK;
}

/* ---- whether ---- */

static const http_manners portal_manners_probe = {
    (string_address)PORTAL_AGENT, '1', false, false, false, 10, 10, 1 << 16, 0,
    false, 20};

/*
        One probe, apart, over the link this process is held to: PORTAL_ONLINE,
        PORTAL_CAPTIVE with where its redirect points (into, HTTP_URL_MAX, or
        empty when it answered with a page of its own), or PORTAL_OFFLINE.
*/
static positive portal_probe(p8 address_to into)
{
        http_buffer body = {0};
        http_buffer head = {0};
        b32 code = 0;
        bipolar status = http_run_apart((string_address)PORTAL_PROBE_URL,
                                        address_of portal_manners_probe, false, -1,
                                        address_of body, address_of code, null,
                                        address_of head);
        positive verdict = PORTAL_CAPTIVE;

        into[0] = end;
        if (!code)
                verdict = PORTAL_OFFLINE;
        else if (code == 204 && !status && !body.used)
                verdict = PORTAL_ONLINE;
        else if (http_response_is_redirect(code) && head.bytes)
        {
                positive length = 0;
                bool repeated = false;
                string_address location = http_header(head.bytes, head.used,
                                                      (string_address) "location",
                                                      address_of length, address_of repeated);

                if (location && length && !repeated &&
                    portal_resolve((string_address)PORTAL_PROBE_URL,
                                   (const p8 address_to)location, length, into))
                        into[0] = end;
        }
        http_forget(address_of body);
        http_forget(address_of head);
        return verdict;
}

#endif // STANDARD_MODERN_C_NET_PORTAL
