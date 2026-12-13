#ifndef MOONWATER_DBUS_CLIENT_C
#define MOONWATER_DBUS_CLIENT_C

// Minimal D-Bus session bus client wire helpers shared by host tools and UI.
struct dbus_client_msg
{
        p8 address_to bytes;
        positive used, room;
};

static fn dbus_client_pad(struct dbus_client_msg address_to m, positive align)
{
        while (m->used % align && m->used < m->room)
                m->bytes[m->used++] = 0;
}

static fn dbus_client_u32(struct dbus_client_msg address_to m, p32 value)
{
        dbus_client_pad(m, 4);
        if (m->used + 4 <= m->room)
                memory_copy(m->bytes + m->used, &value, 4), m->used += 4;
}

static fn dbus_client_str(struct dbus_client_msg address_to m, string_address text)
{
        positive length = string_length(text);
        dbus_client_u32(m, (p32)length);
        if (m->used + length + 1 <= m->room)
                memory_copy(m->bytes + m->used, text, length + 1), m->used += length + 1;
}

static fn dbus_client_sig(struct dbus_client_msg address_to m, string_address text)
{
        positive length = string_length(text);
        if (m->used + length + 2 <= m->room)
                m->bytes[m->used++] = (p8)length, memory_copy(m->bytes + m->used, text, length + 1), m->used += length + 1;
}

static fn dbus_client_field(struct dbus_client_msg address_to m, p8 code, string_address type, string_address value)
{
        dbus_client_pad(m, 8);
        if (m->used + 1 <= m->room)
                m->bytes[m->used++] = code;
        dbus_client_sig(m, type);
        type[0] == 'g' ? dbus_client_sig(m, value) : dbus_client_str(m, value);
}

static p32 dbus_client_reply_serial(const p8 address_to b, positive fields)
{
        positive at = 16, stop = 16 + fields;
        while (at < stop)
        {
                p8 code, length;
                char type;
                at = (at + 7) & ~(positive)7;
                if (at + 3 > stop)
                        break;
                code = b[at], length = b[at + 1], type = (char)b[at + 2];
                at += 2 + (positive)length + 1;
                if (type == 'u' || type == 's' || type == 'o')
                {
                        p32 value;
                        at = (at + 3) & ~(positive)3;
                        if (at + 4 > stop)
                                break;
                        memory_copy(&value, b + at, 4);
                        if (code == 5 && type == 'u')
                                return value;
                        at += 4 + (type == 'u' ? 0 : (positive)value + 1);
                }
                else if (type == 'g')
                        at += 1 + (positive)b[at] + 1;
                else
                        break;
        }
        return 0;
}

// Connect to the session bus and complete EXTERNAL auth + BEGIN. Returns fd >= 0 or -1.
static bipolar dbus_client_connect(positive timeout_sec)
{
        struct { unsigned short family; char path[108]; } place;
        string_address address = getenv("DBUS_SESSION_BUS_ADDRESS");
        char line[160], digits[24], hex[48];
        p8 in[256];
        positive held = 0, uid, n = 0, h = 0;
        bipolar handle;
        static const char hex_tab[16] = "0123456789abcdef";

        memory_zero(&place, sizeof(place));
        place.family = AF_UNIX;
        if (address && string_has_prefix(address, "unix:path="))
        {
                string_address from = address + 10;
                positive at = 0;
                while (from[at] && from[at] != ',' && at + 1 < sizeof(place.path))
                        place.path[at] = from[at], at++;
        }
        else
                string_copy_bounded((p8 address_to)place.path, (string_address) "/run/moonwater/bus", sizeof(place.path));
        if ((handle = system_call_3(syscall(socket), AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0)
                return -1;
        {
                positive limit[2] = {timeout_sec, 0};
                system_call_5(syscall(setsockopt), (positive)handle, 1, 20, (positive)limit, sizeof(limit));
                system_call_5(syscall(setsockopt), (positive)handle, 1, 21, (positive)limit, sizeof(limit));
        }
        if (system_call_3(syscall(connect), (positive)handle, (positive)&place, sizeof(place)) < 0)
                return system_close(handle), -1;
        uid = (positive)system_call(syscall(getuid));
        do
                digits[n++] = (char)('0' + uid % 10), uid /= 10;
        while (uid && n < sizeof(digits));
        while (n)
        {
                unsigned char c = (unsigned char)digits[--n];
                hex[h++] = hex_tab[c >> 4], hex[h++] = hex_tab[c & 15];
        }
        hex[h] = 0;
        line[0] = 0;
        string_copy_bounded((p8 address_to)line + 1, (string_address) "AUTH EXTERNAL ", sizeof(line) - 1);
        string_append_bounded((p8 address_to)line + 1, (string_address)hex, sizeof(line) - 1);
        string_append_bounded((p8 address_to)line + 1, (string_address) "\r\n", sizeof(line) - 1);
        if (system_write_all((positive)handle, line, 1 + string_length((string_address)line + 1)) != 1 + string_length((string_address)line + 1))
                return system_close(handle), -1;
        while (held < 2 || in[held - 2] != '\r' || in[held - 1] != '\n')
        {
                bipolar got = system_read_once((positive)handle, in + held, 255 - held);
                if (got <= 0 || held + (positive)got >= 255)
                        return system_close(handle), -1;
                held += (positive)got;
        }
        if (held < 3 || memory_compare(in, "OK ", 3) || system_write_all((positive)handle, "BEGIN\r\n", 7) != 7)
                return system_close(handle), -1;
        return handle;
}

#endif
