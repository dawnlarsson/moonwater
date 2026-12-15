/*
        Moonwater's sound card, as the kernel's ALSA device files give it: raw ioctls on /dev/snd, no libasound.

        WHAT IT DOES

        Finds the cards and their PCM devices (the control file of each card, /dev/snd/controlC<n>), opens one PCM
        (/dev/snd/pcmC<card>D<device>p or c), and negotiates what it will run in with the driver itself: the kernel's
        hw_params are a set of masks and intervals that a refine call narrows, so the file asks what the device can do
        (formats, channels, rates, period sizes), picks by its own preference (a rate near the one asked, two channels,
        32 bits before 24 before 16, a period of about 5 ms and four of them to a buffer), and sets it, falling back
        one step at a time when the driver says the set is empty. The access is the plain read/write one, so a
        write() is the transfer and nothing is mapped: no coherency to keep on any machine.

        The file keeps the device filled to a target of frames (a few periods) and not to its whole buffer, so the
        latency is the target whatever size of buffer the hardware wants; the poll wakes when a period's worth has
        been played (avail_min), and audio_pcm_avail says how much room there is. A driver that reports an underrun
        (EPIPE) or a resume (ESTRPIPE) is recovered by audio_pcm_recover, which counts it; a card that is gone (ENODEV)
        marks the PCM broken and the caller moves its sink to a clock of its own.

        WHAT IT NEEDS

        Five functions of the file that includes it, which are the kernel and nothing else, so a check can put a card
        of its own behind them: audio_sys_open(path, flags), audio_sys_close(fd), audio_sys_ioctl(fd, request,
        argument), audio_sys_read(fd, buffer, bytes) and audio_sys_write(fd, buffer, bytes), each answering what the
        system call does (a negative errno for a failure). The ioctl numbers and the structures are written here by
        their layout, since no kernel header is in reach of the freestanding build, and CHECK_audio_alsa compares
        every one with the header where the header is.
*/
#ifndef AUDIO_ALSA_INCLUDED
#define AUDIO_ALSA_INCLUDED

#ifndef AUDIO_MIX_INCLUDED
#error "alsa.c follows mix.c, whose formats and names it uses"
#endif

/* ---- the kernel's numbers ---- */

// _IOC as every machine of Moonwater's has it (x86-64, arm64, riscv64): two bits of direction, fourteen of size, then type and number.
#define AUDIO_IOC(direction, type, number, size) (((unsigned long)(direction) << 30) | ((unsigned long)(size) << 16) | ((unsigned long)(type) << 8) | (unsigned long)(number))
#define AUDIO_IOC_NONE 0u
#define AUDIO_IOC_WRITE 1u
#define AUDIO_IOC_READ 2u

struct audio_alsa_mask
{
        unsigned int bits[8];
};

struct audio_alsa_interval
{
        unsigned int min, max, flags; // flags: openmin 1, openmax 2, integer 4, empty 8
};

struct audio_alsa_hw
{
        unsigned int flags;
        struct audio_alsa_mask masks[3];     // access, format, subformat
        struct audio_alsa_mask mres[5];
        struct audio_alsa_interval intervals[12]; // sample bits, frame bits, channels, rate, period time, period size, period bytes, periods, buffer time, buffer size, buffer bytes, tick time
        struct audio_alsa_interval ires[9];
        unsigned int rmask, cmask, info, msbits, rate_num, rate_den;
        unsigned long fifo_size;
        unsigned char reserved[64];
};

struct audio_alsa_sw
{
        int tstamp_mode;
        unsigned int period_step, sleep_min;
        unsigned long avail_min, xfer_align, start_threshold, stop_threshold, silence_threshold, silence_size, boundary;
        unsigned int proto, tstamp_type;
        unsigned char reserved[56];
};

struct audio_alsa_status // the kernel's snd_pcm_mmap_status
{
        int state, pad;
        unsigned long hw_ptr;
        long tstamp[2];
        int suspended_state, pad2;
        long audio_tstamp[2];
};

struct audio_alsa_sync
{
        unsigned int flags, pad;
        union
        {
                struct audio_alsa_status status;
                unsigned char reserved[64];
        } s;
        union
        {
                struct
                {
                        unsigned long appl_ptr, avail_min;
                } control;
                unsigned char reserved[64];
        } c;
};

struct audio_alsa_xfer
{
        long result;
        void *buffer;
        unsigned long frames;
};

struct audio_alsa_pcm_info
{
        unsigned int device, subdevice;
        int stream, card;
        unsigned char id[64], name[80], subname[32];
        int dev_class, dev_subclass;
        unsigned int subdevices_count, subdevices_avail;
        unsigned char sync[16], reserved[64];
};

struct audio_alsa_card_info
{
        int card, pad;
        unsigned char id[16], driver[16], name[32], longname[80], reserved[16], mixername[80], components[128];
};

_Static_assert(sizeof(struct audio_alsa_hw) == 608, "snd_pcm_hw_params");
_Static_assert(sizeof(struct audio_alsa_sw) == 136, "snd_pcm_sw_params");
_Static_assert(sizeof(struct audio_alsa_sync) == 136, "snd_pcm_sync_ptr");
_Static_assert(sizeof(struct audio_alsa_xfer) == 24, "snd_xferi");
_Static_assert(sizeof(struct audio_alsa_pcm_info) == 288, "snd_pcm_info");
_Static_assert(sizeof(struct audio_alsa_card_info) == 376, "snd_ctl_card_info");

#define AUDIO_ALSA_HW_REFINE AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'A', 0x10, sizeof(struct audio_alsa_hw))
#define AUDIO_ALSA_HW_PARAMS AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'A', 0x11, sizeof(struct audio_alsa_hw))
#define AUDIO_ALSA_SW_PARAMS AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'A', 0x13, sizeof(struct audio_alsa_sw))
#define AUDIO_ALSA_DELAY AUDIO_IOC(AUDIO_IOC_READ, 'A', 0x21, sizeof(long))
#define AUDIO_ALSA_SYNC_PTR AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'A', 0x23, sizeof(struct audio_alsa_sync))
#define AUDIO_ALSA_PREPARE AUDIO_IOC(AUDIO_IOC_NONE, 'A', 0x40, 0)
#define AUDIO_ALSA_START AUDIO_IOC(AUDIO_IOC_NONE, 'A', 0x42, 0)
#define AUDIO_ALSA_DROP AUDIO_IOC(AUDIO_IOC_NONE, 'A', 0x43, 0)
#define AUDIO_ALSA_RESUME AUDIO_IOC(AUDIO_IOC_NONE, 'A', 0x47, 0)
#define AUDIO_ALSA_CARD_INFO AUDIO_IOC(AUDIO_IOC_READ, 'U', 0x01, sizeof(struct audio_alsa_card_info))
#define AUDIO_ALSA_PCM_NEXT_DEVICE AUDIO_IOC(AUDIO_IOC_READ, 'U', 0x30, sizeof(int))
#define AUDIO_ALSA_PCM_INFO AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'U', 0x31, sizeof(struct audio_alsa_pcm_info))
#define AUDIO_ALSA_PCM_PREFER_SUBDEVICE AUDIO_IOC(AUDIO_IOC_WRITE, 'U', 0x32, sizeof(int))

// The parameters of a hw_params, in the order of the kernel's: three masks, then the intervals from the sample bits.
#define AUDIO_ALSA_ACCESS 0
#define AUDIO_ALSA_FORMAT 1
#define AUDIO_ALSA_SUBFORMAT 2
#define AUDIO_ALSA_SAMPLE_BITS 8
#define AUDIO_ALSA_FRAME_BITS 9
#define AUDIO_ALSA_CHANNELS 10
#define AUDIO_ALSA_RATE 11
#define AUDIO_ALSA_PERIOD_TIME 12
#define AUDIO_ALSA_PERIOD_SIZE 13
#define AUDIO_ALSA_PERIOD_BYTES 14
#define AUDIO_ALSA_PERIODS 15
#define AUDIO_ALSA_BUFFER_TIME 16
#define AUDIO_ALSA_BUFFER_SIZE 17
#define AUDIO_ALSA_BUFFER_BYTES 18
#define AUDIO_ALSA_FIRST_INTERVAL 8

#define AUDIO_ALSA_ACCESS_RW_INTERLEAVED 3
#define AUDIO_ALSA_FORMAT_S16_LE 2
#define AUDIO_ALSA_FORMAT_S24_LE 6
#define AUDIO_ALSA_FORMAT_S32_LE 10
#define AUDIO_ALSA_FORMAT_FLOAT_LE 14
#define AUDIO_ALSA_FORMAT_S24_3LE 32

#define AUDIO_ALSA_STATE_PREPARED 2
#define AUDIO_ALSA_STATE_RUNNING 3
#define AUDIO_ALSA_STATE_XRUN 4
#define AUDIO_ALSA_STATE_SUSPENDED 7
#define AUDIO_ALSA_STATE_DISCONNECTED 8
#define AUDIO_ALSA_SYNC_HWSYNC 1u
#define AUDIO_ALSA_SYNC_APPL 2u       // read the application pointer from the driver (without it the one given is APPLIED)
#define AUDIO_ALSA_SYNC_AVAIL_MIN 4u  // and likewise avail_min
#define AUDIO_ALSA_VERSION 0x20012u

#define AUDIO_ALSA_PLAYBACK 0
#define AUDIO_ALSA_CAPTURE 1
#define AUDIO_ALSA_CARDS 32
#define AUDIO_ALSA_DEVICES 16

#define AUDIO_EPIPE (-32)
#define AUDIO_ENODEV (-19)
#define AUDIO_ESTRPIPE (-86)
#define AUDIO_EAGAIN (-11)
#define AUDIO_EINVAL (-22)

#define AUDIO_O_RDWR 02
#define AUDIO_O_NONBLOCK 04000
#define AUDIO_O_CLOEXEC 02000000
#if defined(__aarch64__) || defined(__arm__)
#define AUDIO_O_NOFOLLOW 0100000
#else
#define AUDIO_O_NOFOLLOW 0400000
#endif

// What the includer is: the kernel's calls.
static long audio_sys_open(const char *path, int flags);
static long audio_sys_close(int fd);
static long audio_sys_ioctl(int fd, unsigned long request, void *argument);
static long audio_sys_read(int fd, void *buffer, unsigned long bytes);
static long audio_sys_write(int fd, const void *buffer, unsigned long bytes);

/* ---- masks and intervals ---- */

static inline int audio_alsa_has(const struct audio_alsa_mask *mask, unsigned int bit)
{
        return bit < 256 && (mask->bits[bit >> 5] >> (bit & 31)) & 1;
}

// Every parameter open: what hw_params_any is.
AUDIO_API void audio_alsa_any(struct audio_alsa_hw *hw)
{
        memory_zero(hw, sizeof(*hw));
        for (int m = 0; m < 3; m++)
                for (int w = 0; w < 8; w++)
                        hw->masks[m].bits[w] = ~0u;
        for (int i = 0; i < 12; i++)
        {
                hw->intervals[i].min = 0;
                hw->intervals[i].max = ~0u;
        }
        hw->rmask = ~0u;
}

static inline void audio_alsa_only(struct audio_alsa_hw *hw, int param, unsigned int bit)
{
        memory_zero(&hw->masks[param], sizeof(hw->masks[param]));
        hw->masks[param].bits[bit >> 5] = 1u << (bit & 31);
        hw->rmask = ~0u;
}

static inline void audio_alsa_between(struct audio_alsa_hw *hw, int param, unsigned int min, unsigned int max)
{
        struct audio_alsa_interval *interval = &hw->intervals[param - AUDIO_ALSA_FIRST_INTERVAL];

        interval->min = min;
        interval->max = max;
        interval->flags = 4;
        hw->rmask = ~0u;
}

static inline const struct audio_alsa_interval *audio_alsa_interval(const struct audio_alsa_hw *hw, int param)
{
        return &hw->intervals[param - AUDIO_ALSA_FIRST_INTERVAL];
}

// Narrowed by the driver, or an empty set (negative).
AUDIO_API long audio_alsa_refine(int fd, struct audio_alsa_hw *hw)
{
        long result;

        hw->rmask = ~0u;
        result = audio_sys_ioctl(fd, AUDIO_ALSA_HW_REFINE, hw);
        if (result < 0)
                return result;
        for (int i = 0; i < 12; i++)
                if (hw->intervals[i].flags & 8)
                        return AUDIO_EINVAL;
        return 0;
}

/* ---- the formats ---- */

// The device formats this file runs, in order of preference, as the ALSA number, the bytes a sample, and the mixer's own format.
static const struct
{
        int alsa, bytes, format;
} audio_alsa_formats[] = {{AUDIO_ALSA_FORMAT_S32_LE, 4, AUDIO_FORMAT_S32LE},
                          {AUDIO_ALSA_FORMAT_S24_LE, 4, AUDIO_FORMAT_S24_32LE},
                          {AUDIO_ALSA_FORMAT_S24_3LE, 3, AUDIO_FORMAT_S24LE},
                          {AUDIO_ALSA_FORMAT_S16_LE, 2, AUDIO_FORMAT_S16LE},
                          {AUDIO_ALSA_FORMAT_FLOAT_LE, 4, AUDIO_FORMAT_F32LE}};

/* ---- one PCM ---- */

struct audio_pcm
{
        int fd;                 // -1 when closed
        int stream;             // AUDIO_ALSA_PLAYBACK or AUDIO_ALSA_CAPTURE
        int broken;             // the card is gone
        long card, device;
        long format;            // the mixer's AUDIO_FORMAT_* the device is run in
        long channels, rate;
        long frame_bytes;
        long period, buffer, boundary;
        long target;            // playback: the frames the device is kept filled to
        unsigned int rates;     // the rates of audio_alsa_rate_table the device takes in this format and these channels (bit n: entry n)
        unsigned long xruns, resumes;
};

// The rates a card is asked about when it is asked which it takes: the usual ones of audio and the rates a device has (bit n of a mask).
#define AUDIO_ALSA_RATES 14
static const long audio_alsa_rate_table[AUDIO_ALSA_RATES] = {8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000};

// Whether a device with the rates mask takes rate (a rate that is not in the table is taken by none).
AUDIO_API int audio_rate_offered(unsigned int mask, long rate)
{
        for (int n = 0; n < AUDIO_ALSA_RATES; n++)
                if (audio_alsa_rate_table[n] == rate)
                        return (mask >> n) & 1;
        return 0;
}

// "/dev/snd/pcmC<card>D<device>p" into path (at least 32 bytes).
AUDIO_API void audio_alsa_path(char *path, long card, long device, int stream, int control)
{
        const char *prefix = control ? "/dev/snd/controlC" : "/dev/snd/pcmC";
        unsigned long c = card > 0 ? (unsigned long)card : 0;
        unsigned long d = device > 0 ? (unsigned long)device : 0;
        long at = 0;

        while (*prefix)
                path[at++] = *prefix++;
#ifdef STANDARD_MODERN_C
        at += (long)positive_into_string((p8 *)(path + at), c);
        if (!control)
        {
                path[at++] = 'D';
                at += (long)positive_into_string((p8 *)(path + at), d);
                path[at++] = stream == AUDIO_ALSA_CAPTURE ? 'c' : 'p';
        }
#else
        {
                char digits[24];
                int count = 0;

                do
                        digits[count++] = (char)('0' + c % 10);
                while ((c /= 10) > 0);
                while (count)
                        path[at++] = digits[--count];
                if (!control)
                {
                        path[at++] = 'D';
                        count = 0;
                        do
                                digits[count++] = (char)('0' + d % 10);
                        while ((d /= 10) > 0);
                        while (count)
                                path[at++] = digits[--count];
                        path[at++] = stream == AUDIO_ALSA_CAPTURE ? 'c' : 'p';
                }
        }
#endif
        path[at] = 0;
}

static inline long audio_alsa_clamp(long value, long low, long high)
{
        return value < low ? low : value > high ? high : value;
}

// The table's rates the device takes in the set hw is narrowed to (format and channels fixed by the caller): each is asked alone, as the
// driver narrows it. hw itself is not changed.
static unsigned int audio_alsa_rate_mask(int fd, const struct audio_alsa_hw *hw)
{
        unsigned int mask = 0;

        for (int n = 0; n < AUDIO_ALSA_RATES; n++)
        {
                struct audio_alsa_hw attempt = *hw;

                audio_alsa_between(&attempt, AUDIO_ALSA_RATE, (unsigned int)audio_alsa_rate_table[n], (unsigned int)audio_alsa_rate_table[n]);
                if (audio_alsa_refine(fd, &attempt) == 0)
                        mask |= 1u << n;
        }
        return mask;
}

/*
        Opens a PCM and sets it up: card, device, playback or capture, the rate asked for (the nearest the device takes
        is the one run), and the frames of a period asked for at 48000 Hz (scaled to the rate). The result is 0 with *pcm
        filled in, or a negative errno with nothing held. subdevice is the one asked for on a device that has several
        (a loopback card), -1 for the driver's choice.
*/
AUDIO_API long audio_pcm_open_fill(struct audio_pcm *pcm, long card, long device, int stream, long rate, long period_at_48000, long subdevice, long fill)
{
        static const long fallback_rates[] = {48000, 44100, 96000, 192000, 32000, 22050, 16000, 24000, 88200, 176400, 8000, 11025, 384000, 352800};
        char path[40];
        struct audio_alsa_hw hw;
        struct audio_alsa_sw sw;
        long fd, result, format_at = -1, channels, got_rate = 0, period;
        unsigned int low, high, rates;

        memory_zero(pcm, sizeof(*pcm));
        pcm->fd = -1;
        if (card < 0 || card >= AUDIO_ALSA_CARDS || device < 0 || device >= 256 || rate < 1 || period_at_48000 < 1 || period_at_48000 > (1 << 20))
                return AUDIO_EINVAL;
        // Two periods at least: the device is woken when one period has played, so one period of fill would wake it with the buffer empty.
        fill = fill < 2 ? 2 : fill > 8 ? 8 : fill;
        if (subdevice >= 0)
        {
                // The loopback card has eight subdevices and an open takes the first free one; asking for one is a control call.
                char control[40];
                long cfd;
                int wanted = (int)subdevice;

                audio_alsa_path(control, card, 0, 0, 1);
                cfd = audio_sys_open(control, AUDIO_O_RDWR | AUDIO_O_CLOEXEC | AUDIO_O_NOFOLLOW);
                if (cfd >= 0)
                {
                        audio_sys_ioctl((int)cfd, AUDIO_ALSA_PCM_PREFER_SUBDEVICE, &wanted);
                        audio_sys_close((int)cfd);
                }
        }
        audio_alsa_path(path, card, device, stream, 0);
        fd = audio_sys_open(path, AUDIO_O_RDWR | AUDIO_O_NONBLOCK | AUDIO_O_CLOEXEC | AUDIO_O_NOFOLLOW);
        if (fd < 0)
                return fd;

        // What the device can do, with the plain read/write access.
        audio_alsa_any(&hw);
        audio_alsa_only(&hw, AUDIO_ALSA_ACCESS, AUDIO_ALSA_ACCESS_RW_INTERLEAVED);
        audio_alsa_only(&hw, AUDIO_ALSA_SUBFORMAT, 0);
        result = audio_alsa_refine((int)fd, &hw);
        if (result < 0)
                goto fail;

        for (long f = 0; f < (long)(sizeof(audio_alsa_formats) / sizeof(audio_alsa_formats[0])); f++)
                if (audio_alsa_has(&hw.masks[AUDIO_ALSA_FORMAT], (unsigned int)audio_alsa_formats[f].alsa))
                {
                        format_at = f;
                        break;
                }
        if (format_at < 0)
        {
                result = AUDIO_EINVAL;
                goto fail;
        }
        audio_alsa_only(&hw, AUDIO_ALSA_FORMAT, (unsigned int)audio_alsa_formats[format_at].alsa);
        result = audio_alsa_refine((int)fd, &hw);
        if (result < 0)
                goto fail;

        // Two channels if the device has them, else the fewest it has (a pair is mixed to the first two).
        low = audio_alsa_interval(&hw, AUDIO_ALSA_CHANNELS)->min;
        high = audio_alsa_interval(&hw, AUDIO_ALSA_CHANNELS)->max;
        channels = low <= 2 && high >= 2 ? 2 : (long)low;
        if (channels < 1 || channels > 8 || (high < low))
        {
                result = AUDIO_EINVAL;
                goto fail;
        }
        audio_alsa_between(&hw, AUDIO_ALSA_CHANNELS, (unsigned int)channels, (unsigned int)channels);
        result = audio_alsa_refine((int)fd, &hw);
        if (result < 0)
                goto fail;

        rates = audio_alsa_rate_mask((int)fd, &hw);
        // The rate asked for, then the usual ones; the first the device takes.
        for (long r = -1; r < (long)(sizeof(fallback_rates) / sizeof(fallback_rates[0])) && !got_rate; r++)
        {
                struct audio_alsa_hw attempt = hw;
                long want = r < 0 ? rate : fallback_rates[r];

                if (r >= 0 && want == rate)
                        continue;
                audio_alsa_between(&attempt, AUDIO_ALSA_RATE, (unsigned int)want, (unsigned int)want);
                if (audio_alsa_refine((int)fd, &attempt) == 0)
                {
                        hw = attempt;
                        got_rate = want;
                }
        }
        if (!got_rate)
        {
                result = AUDIO_EINVAL;
                goto fail;
        }

        // A period of about 5 ms and a buffer of four: the sizes asked for, then the card's own rounding of the period (the least it has at or
        // above the one asked, found by narrowing a range), then the driver's choice of everything left.
        period = audio_alsa_clamp(period_at_48000 * got_rate / 48000, 16, 1 << 16);
        {
                struct audio_alsa_hw wide = hw;
                long nearest = period;
                long wanted[4][2];

                audio_alsa_between(&wide, AUDIO_ALSA_PERIOD_SIZE, (unsigned int)period, (unsigned int)(period * 8));
                if (audio_alsa_refine((int)fd, &wide) == 0)
                        nearest = (long)audio_alsa_interval(&wide, AUDIO_ALSA_PERIOD_SIZE)->min;
                wanted[0][0] = period, wanted[0][1] = 4 * period;
                wanted[1][0] = nearest, wanted[1][1] = 4 * nearest;
                wanted[2][0] = nearest, wanted[2][1] = 0;
                wanted[3][0] = 0, wanted[3][1] = 0;
                result = AUDIO_EINVAL;
                for (int step = 0; step < 4 && result < 0; step++)
                {
                        struct audio_alsa_hw attempt = hw;

                        if (wanted[step][0])
                                audio_alsa_between(&attempt, AUDIO_ALSA_PERIOD_SIZE, (unsigned int)wanted[step][0], (unsigned int)wanted[step][0]);
                        if (wanted[step][1])
                                audio_alsa_between(&attempt, AUDIO_ALSA_BUFFER_SIZE, (unsigned int)wanted[step][1], (unsigned int)wanted[step][1]);
                        else
                                audio_alsa_between(&attempt, AUDIO_ALSA_PERIODS, 2, 16);
                        // The driver left to choose would take the smallest period it has: not under 2.5 ms.
                        if (!wanted[step][0])
                                audio_alsa_between(&attempt, AUDIO_ALSA_PERIOD_TIME, 2500, 100000);
                        attempt.rmask = ~0u;
                        result = audio_sys_ioctl((int)fd, AUDIO_ALSA_HW_PARAMS, &attempt);
                        if (result >= 0)
                                hw = attempt;
                }
                if (result < 0)
                        goto fail;
        }
        pcm->fd = (int)fd;
        pcm->stream = stream;
        pcm->card = card;
        pcm->device = device;
        pcm->rates = rates;
        pcm->format = audio_alsa_formats[format_at].format;
        pcm->channels = channels;
        pcm->rate = (long)audio_alsa_interval(&hw, AUDIO_ALSA_RATE)->min;
        pcm->frame_bytes = audio_alsa_formats[format_at].bytes * channels;
        pcm->period = (long)audio_alsa_interval(&hw, AUDIO_ALSA_PERIOD_SIZE)->min;
        pcm->buffer = (long)audio_alsa_interval(&hw, AUDIO_ALSA_BUFFER_SIZE)->min;
        if (pcm->rate < 1 || pcm->period < 1 || pcm->buffer < 2 * pcm->period || pcm->buffer > (1 << 24))
        {
                pcm->fd = -1;
                result = AUDIO_EINVAL;
                goto fail;
        }

        // Kept filled to fill periods (the whole buffer when it is smaller); woken when a period has been played.
        pcm->target = pcm->buffer < fill * pcm->period ? pcm->buffer : fill * pcm->period;
        memory_zero(&sw, sizeof(sw));
        sw.tstamp_mode = 0;
        sw.period_step = 1;
        sw.proto = AUDIO_ALSA_VERSION;
        sw.tstamp_type = 1;
        if (stream == AUDIO_ALSA_PLAYBACK)
        {
                // Woken when a period has been played, less a quarter: the card's interrupt comes at the end of a period, and the
                // position the driver reads then can be a few frames short of it, so a wake asked for at exactly a period was missed
                // and came a period later with the card down to one period (HDA, box and hasty-tail: 56 and 70 percent of wakes).
                sw.avail_min = (unsigned long)(pcm->buffer - pcm->target + pcm->period - pcm->period / 4);
                sw.start_threshold = (unsigned long)pcm->target;
        }
        else
        {
                sw.avail_min = (unsigned long)pcm->period;
                sw.start_threshold = 1;
        }
        sw.stop_threshold = (unsigned long)pcm->buffer;
        sw.boundary = 0;
        result = audio_sys_ioctl((int)fd, AUDIO_ALSA_SW_PARAMS, &sw);
        if (result < 0)
        {
                pcm->fd = -1;
                goto fail;
        }
        pcm->boundary = (long)sw.boundary;
        if (pcm->boundary < pcm->buffer)
        {
                pcm->fd = -1;
                result = AUDIO_EINVAL;
                goto fail;
        }
        result = audio_sys_ioctl((int)fd, AUDIO_ALSA_PREPARE, 0);
        if (result < 0)
        {
                pcm->fd = -1;
                goto fail;
        }
        // A capture device runs from the first frame asked of it.
        if (stream == AUDIO_ALSA_CAPTURE)
                audio_sys_ioctl((int)fd, AUDIO_ALSA_START, 0);
        return 0;
fail:
        audio_sys_close((int)fd);
        return result < 0 ? result : AUDIO_EINVAL;
}

// audio_pcm_open_fill with the usual fill of three periods: the device is kept three periods ahead of the mixer.
AUDIO_API long audio_pcm_open(struct audio_pcm *pcm, long card, long device, int stream, long rate, long period_at_48000, long subdevice)
{
        return audio_pcm_open_fill(pcm, card, device, stream, rate, period_at_48000, subdevice, 3);
}

AUDIO_API void audio_pcm_close(struct audio_pcm *pcm)
{
        if (pcm->fd >= 0)
        {
                audio_sys_ioctl(pcm->fd, AUDIO_ALSA_DROP, 0);
                audio_sys_close(pcm->fd);
        }
        pcm->fd = -1;
}

/*
        The frames of room in a playback buffer (so many may be written) or of data in a capture one (so many may be
        read). A negative number is the state the driver is in: EPIPE for an underrun or overrun, ESTRPIPE for a
        suspend, ENODEV for a card that is gone (and the PCM is marked broken).
*/
AUDIO_API long audio_pcm_avail(struct audio_pcm *pcm)
{
        struct audio_alsa_sync sync;
        long result, avail;

        memory_zero(&sync, sizeof(sync));
        sync.flags = AUDIO_ALSA_SYNC_HWSYNC | AUDIO_ALSA_SYNC_APPL | AUDIO_ALSA_SYNC_AVAIL_MIN;
        result = audio_sys_ioctl(pcm->fd, AUDIO_ALSA_SYNC_PTR, &sync);
        if (result < 0)
        {
                if (result == AUDIO_ENODEV)
                        pcm->broken = 1;
                return result;
        }
        if (sync.s.status.state == AUDIO_ALSA_STATE_XRUN)
                return AUDIO_EPIPE;
        if (sync.s.status.state == AUDIO_ALSA_STATE_SUSPENDED)
                return AUDIO_ESTRPIPE;
        if (sync.s.status.state == AUDIO_ALSA_STATE_DISCONNECTED)
        {
                pcm->broken = 1;
                return AUDIO_ENODEV;
        }
        avail = pcm->stream == AUDIO_ALSA_PLAYBACK ? (long)sync.s.status.hw_ptr + pcm->buffer - (long)sync.c.control.appl_ptr
                                                    : (long)sync.s.status.hw_ptr - (long)sync.c.control.appl_ptr;
        if (avail < 0)
                avail += pcm->boundary;
        else if (avail >= pcm->boundary)
                avail -= pcm->boundary;
        return audio_alsa_clamp(avail, 0, pcm->buffer);
}

// The frames in the device, as the driver counts them (the hardware's own delay with them): the latency of what is written now.
AUDIO_API long audio_pcm_delay(struct audio_pcm *pcm)
{
        long delay = 0, result = audio_sys_ioctl(pcm->fd, AUDIO_ALSA_DELAY, &delay);

        return result < 0 ? result : delay;
}

// What a transfer moved, in frames, or the negative errno it failed with; ENODEV marks the PCM broken.
static long audio_pcm_frames(struct audio_pcm *pcm, long result)
{
        if (result == AUDIO_ENODEV)
                pcm->broken = 1;
        return result < 0 ? result : result / pcm->frame_bytes;
}

// frames of the interleaved buffer to the device; the frames it took, or a negative errno (EAGAIN when it is full).
// A negative count is refused before the card is asked: it becomes a huge byte count, and the kernel copies from or to the
// caller's memory up to what the buffer has room for. A count past the buffer takes what fits, as the kernel does.
AUDIO_API long audio_pcm_write(struct audio_pcm *pcm, const void *frames, long count)
{
        if (count < 0 || pcm->fd < 0 || pcm->frame_bytes <= 0 || (unsigned long)count > 0x7fffffffUL / (unsigned long)pcm->frame_bytes)
                return AUDIO_EINVAL;
        return audio_pcm_frames(pcm, audio_sys_write(pcm->fd, frames, (unsigned long)count * (unsigned long)pcm->frame_bytes));
}

AUDIO_API long audio_pcm_read(struct audio_pcm *pcm, void *frames, long count)
{
        if (count < 0 || pcm->fd < 0 || pcm->frame_bytes <= 0 || (unsigned long)count > 0x7fffffffUL / (unsigned long)pcm->frame_bytes)
                return AUDIO_EINVAL;
        return audio_pcm_frames(pcm, audio_sys_read(pcm->fd, frames, (unsigned long)count * (unsigned long)pcm->frame_bytes));
}

/*
        After EPIPE or ESTRPIPE: puts the device back to a state a write starts it from. An underrun is counted. Answers
        0 when it is ready (and a playback one is empty, to be filled to its target), else the errno, ENODEV marking the
        PCM broken.
*/
AUDIO_API long audio_pcm_recover(struct audio_pcm *pcm, long error)
{
        long result;

        if (error == AUDIO_ENODEV)
        {
                pcm->broken = 1;
                return error;
        }
        if (error == AUDIO_ESTRPIPE)
        {
                pcm->resumes++;
                result = audio_sys_ioctl(pcm->fd, AUDIO_ALSA_RESUME, 0);
                if (result == AUDIO_EAGAIN)
                        return result;
        }
        else if (error == AUDIO_EPIPE)
                pcm->xruns++;
        else
                return error;
        result = audio_sys_ioctl(pcm->fd, AUDIO_ALSA_PREPARE, 0);
        if (result == AUDIO_ENODEV)
                pcm->broken = 1;
        if (result == 0 && pcm->stream == AUDIO_ALSA_CAPTURE)
                audio_sys_ioctl(pcm->fd, AUDIO_ALSA_START, 0);
        return result;
}

/* ---- the cards ---- */

struct audio_card
{
        long number;
        char id[17], name[33], longname[81];
        char driver[17];
        long devices;
        struct
        {
                long device;
                int playback, capture;
                char name[81];
        } device[AUDIO_ALSA_DEVICES];
};

// The bytes a driver's name keeps: a printable byte is itself, anything else is a question mark.
static const unsigned char audio_alsa_printable[256] = {
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        32,  33,  34,  35,  36,  37,  38,  39,  40,  41,  42,  43,  44,  45,  46,  47,
        48,  49,  50,  51,  52,  53,  54,  55,  56,  57,  58,  59,  60,  61,  62,  63,
        64,  65,  66,  67,  68,  69,  70,  71,  72,  73,  74,  75,  76,  77,  78,  79,
        80,  81,  82,  83,  84,  85,  86,  87,  88,  89,  90,  91,  92,  93,  94,  95,
        96,  97,  98,  99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111,
       112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
        63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,  63,
};

static void audio_alsa_text(char *to, const unsigned char *from, long room)
{
        // A name is what the driver says; it is shown, so only printable bytes of it are kept. The name ends at its null or at the
        // room left, whichever is first: string_length_max is that count, the copy and the table do the rest.
        long at = (long)string_length_max((string_address)from, (positive)(room - 1));

        memory_copy(to, from, (positive)at);
        memory_translate(to, (positive)at, (address_any)audio_alsa_printable);
        to[at] = 0;
}

/*
        The cards that are there, up to room of them, with their PCM devices: for each card number whose control file
        opens, its names, and for each PCM device whether it plays and whether it records. Answers how many cards.
*/
AUDIO_API long audio_cards_scan(struct audio_card *cards, long room)
{
        long found = 0;

        for (long number = 0; number < AUDIO_ALSA_CARDS && found < room; number++)
        {
                char path[40];
                long fd;
                struct audio_alsa_card_info info;
                struct audio_card *card = cards + found;
                int device = -1;

                audio_alsa_path(path, number, 0, 0, 1);
                fd = audio_sys_open(path, AUDIO_O_RDWR | AUDIO_O_CLOEXEC | AUDIO_O_NOFOLLOW);
                if (fd < 0)
                        continue;
                memory_zero(&info, sizeof(info));
                if (audio_sys_ioctl((int)fd, AUDIO_ALSA_CARD_INFO, &info) < 0)
                {
                        audio_sys_close((int)fd);
                        continue;
                }
                memory_zero(card, sizeof(*card));
                card->number = number;
                audio_alsa_text(card->id, info.id, sizeof(card->id));
                audio_alsa_text(card->name, info.name, sizeof(card->name));
                audio_alsa_text(card->longname, info.longname, sizeof(card->longname));
                audio_alsa_text(card->driver, info.driver, sizeof(card->driver));
                while (card->devices < AUDIO_ALSA_DEVICES && audio_sys_ioctl((int)fd, AUDIO_ALSA_PCM_NEXT_DEVICE, &device) == 0 && device >= 0 && device < 256)
                {
                        struct audio_alsa_pcm_info pcm;
                        int any = 0;

                        card->device[card->devices].device = device;
                        for (int stream = 0; stream < 2; stream++)
                        {
                                memory_zero(&pcm, sizeof(pcm));
                                pcm.device = (unsigned int)device;
                                pcm.subdevice = 0;
                                pcm.stream = stream;
                                if (audio_sys_ioctl((int)fd, AUDIO_ALSA_PCM_INFO, &pcm) == 0)
                                {
                                        if (stream == 0)
                                                card->device[card->devices].playback = 1;
                                        else
                                                card->device[card->devices].capture = 1;
                                        if (!any)
                                                audio_alsa_text(card->device[card->devices].name, pcm.name, sizeof(card->device[card->devices].name));
                                        any = 1;
                                }
                        }
                        if (any)
                                card->devices++;
                }
                audio_sys_close((int)fd);
                found++;
        }
        return found;
}

/* ---- the card's mixer ---- */

/*
        A sound card is more than its PCM. The hardware has switches and gains of its own (Master, Speaker, Headphone, PCM,
        Line Out, the S/PDIF and HDMI outputs), and the kernel starts a card with them as the hardware powers up, which on a
        codec is muted: nothing plays on a fresh machine until something unmutes them, which on other systems is alsactl's
        restore and PulseAudio's path files and here is this. At the card's open the controls of the outputs are put where a
        sound can be heard (switches on, gains at the hardware's 0 dB, or at its top where it has no scale) and auto-mute
        is on where it exists; the controls of what is only listened to (Line, Mic, CD, Aux: the pass-through monitors of
        the inputs) are left as they are. The mixer file is /dev/snd/controlC<n>; the calls are ELEM_LIST, ELEM_INFO,
        ELEM_READ, ELEM_WRITE and TLV_READ on it, no library. The volume of the person is the server's, in software, so
        the hardware is not followed by it and is never left muted by the server.
*/

struct audio_ctl_id
{
        unsigned int numid, iface, device, subdevice;
        unsigned char name[44];
        unsigned int index;
};

struct audio_ctl_list
{
        unsigned int offset, space, used, count;
        struct audio_ctl_id *pids;
        unsigned char reserved[50];
};

struct audio_ctl_info
{
        struct audio_ctl_id id;
        int type;
        unsigned int access, count;
        int owner;
        union
        {
                struct
                {
                        long min, max, step;
                } integer;
                struct
                {
                        long long min, max, step;
                } integer64;
                struct
                {
                        unsigned int items, item;
                        char name[64];
                        unsigned long long names_ptr;
                        unsigned int names_length;
                } enumerated;
                unsigned char reserved[128];
        } value;
        union
        {
                unsigned short d[4];
                unsigned short *d_ptr;
        } dimen;
        unsigned char reserved[56];
};

struct audio_ctl_value
{
        struct audio_ctl_id id;
        unsigned int indirect;
        union
        {
                long integer[128];
                long long integer64[64];
                unsigned int enumerated[128];
                unsigned char bytes[512];
        } value;
        unsigned char reserved[128];
};

struct audio_ctl_tlv
{
        unsigned int numid, length;
        unsigned int tlv[32];
};

_Static_assert(sizeof(struct audio_ctl_id) == 64, "snd_ctl_elem_id");
_Static_assert(sizeof(struct audio_ctl_list) == 80, "snd_ctl_elem_list");
_Static_assert(sizeof(struct audio_ctl_info) == 272, "snd_ctl_elem_info");
_Static_assert(sizeof(struct audio_ctl_value) == 1224, "snd_ctl_elem_value");

#define AUDIO_CTL_ELEM_LIST AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'U', 0x10, sizeof(struct audio_ctl_list))
#define AUDIO_CTL_ELEM_INFO AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'U', 0x11, sizeof(struct audio_ctl_info))
#define AUDIO_CTL_ELEM_READ AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'U', 0x12, sizeof(struct audio_ctl_value))
#define AUDIO_CTL_ELEM_WRITE AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'U', 0x13, sizeof(struct audio_ctl_value))
#define AUDIO_CTL_TLV_READ AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'U', 0x1a, 8)
#define AUDIO_CTL_SUBSCRIBE AUDIO_IOC(AUDIO_IOC_READ | AUDIO_IOC_WRITE, 'U', 0x16, sizeof(int))
#define AUDIO_CTL_EVENT_ELEM 0
#define AUDIO_CTL_MASK_VALUE 1u // an element's value changed (a jack's state, or a switch moved)

// What a control device says when it is subscribed to: one record per change, read from its descriptor.
struct audio_ctl_event
{
        int type;
        union
        {
                struct
                {
                        unsigned int mask;
                        struct audio_ctl_id id;
                } elem;
                unsigned char data8[60];
        } data;
};

_Static_assert(sizeof(struct audio_ctl_event) == 72, "snd_ctl_event");

#define AUDIO_CTL_IFACE_CARD 0
#define AUDIO_CTL_IFACE_MIXER 2
#define AUDIO_CTL_TYPE_BOOLEAN 1
#define AUDIO_CTL_TYPE_INTEGER 2
#define AUDIO_CTL_TYPE_ENUMERATED 3
#define AUDIO_CTL_ACCESS_READ 1u
#define AUDIO_CTL_ACCESS_WRITE 2u
#define AUDIO_CTL_ACCESS_INACTIVE 0x100u
#define AUDIO_CTL_ACCESS_TLV_READ 0x10u
#define AUDIO_CTL_TLVT_DB_SCALE 1
#define AUDIO_CTL_TLVT_DB_MINMAX 4
#define AUDIO_CTL_TLVT_DB_MINMAX_MUTE 5
#define AUDIO_MIXER_MAX 768 // controls looked at on one card
#define AUDIO_MIXER_ROUTED 4 // a which bit: the card's mixer is its routing's (ucm.c writes it), so prepare leaves every control alone

/* What was done to a card's mixer, for the log and for the page. */
struct audio_mixer_report
{
        long controls;       // the card has this many
        long output, capture; // and of them these were ours to set
        long changed;        // of those, written (they were not already as wanted)
        long failed;         // and written without it taking
        long left_off;       // switches still off after (the card did not take them: read-only, or inactive)
        char first_off[48];  // the name of the first
        int routed;          // the card's routing made its mixer (AUDIO_MIXER_ROUTED): nothing was written here
        long routes, routes_off; // the playback routing switches the card has, and how many are off
        char first_route_off[48];
};

static int audio_mixer_text_equal(const unsigned char *name, const char *text)
{
        long i = 0;

        for (; i < 44 && text[i]; i++)
                if (name[i] != (unsigned char)text[i])
                        return 0;
        return !text[i] && (i == 44 || name[i] == 0);
}

// Does the name end with the suffix; if so, how long is what comes before it.
static int audio_mixer_ends(const unsigned char *name, const char *suffix, long *before)
{
        long n = (long)string_length_max((string_address)name, 44);
        long k = (long)string_length((string_address)suffix);

        if (n < k || memory_compare(name + n - k, suffix, (positive)k) != 0)
                return 0;
        *before = n - k;
        return 1;
}

// The outputs: what comes before " Playback Switch" or " Playback Volume" in the name of a control that is a way out, as ALSA's drivers name them.
static int audio_mixer_output_base(const unsigned char *name, long length)
{
#define AUDIO_BASE(s) {s, (unsigned char)(sizeof(s) - 1)}
        static const struct
        {
                const char *name;
                unsigned char len;
        } bases[] = {AUDIO_BASE("Master"),       AUDIO_BASE("Speaker"),        AUDIO_BASE("Headphone"),
                     AUDIO_BASE("Headset"),      AUDIO_BASE("PCM"),            AUDIO_BASE("Front"),
                     AUDIO_BASE("Line Out"),     AUDIO_BASE("Surround"),       AUDIO_BASE("Center"),
                     AUDIO_BASE("LFE"),          AUDIO_BASE("Side"),           AUDIO_BASE("Bass Speaker"),
                     AUDIO_BASE("Mono"),         AUDIO_BASE("Digital"),        AUDIO_BASE("CLFE"),
                     AUDIO_BASE("Headphone+LO"), AUDIO_BASE("Speaker+LO"),     AUDIO_BASE("IEC958"),
                     AUDIO_BASE("IEC958 Default PCM"), AUDIO_BASE("Front Speaker"), AUDIO_BASE("Speaker Front"),
                     AUDIO_BASE("Speaker Surround"), AUDIO_BASE("Line-Out"),   AUDIO_BASE("Master Mono")};
#undef AUDIO_BASE

        for (unsigned i = 0; i < sizeof(bases) / sizeof(bases[0]); i++)
                if ((long)bases[i].len == length && memory_compare(name, bases[i].name, (positive)length) == 0)
                        return 1;
        return 0;
}

static int audio_mixer_has(const unsigned char *name, const char *text);

// What a control is for the mixer's purposes: 1 a switch of an output, 2 a gain of one, 3 a switch of the capture, 4 its gain, 5 auto-mute,
// 6 a routing switch of the playback path ("PRI_MI2S_RX Audio Mixer MultiMedia1": a card's codec path is only heard once it is set, which
// a UCM file does and a card without one does not, so it is counted and reported and never written here), 0 not ours.
static int audio_mixer_kind(const unsigned char *name)
{
        long before;

        if (audio_mixer_has(name, " Audio Mixer MultiMedia"))
                return 6;
        if (audio_mixer_ends(name, " Playback Switch", &before))
                return audio_mixer_output_base(name, before) ? 1 : 0;
        if (audio_mixer_ends(name, " Playback Volume", &before))
                return audio_mixer_output_base(name, before) ? 2 : 0;
        if (audio_mixer_text_equal(name, "Capture Switch") || audio_mixer_ends(name, " Capture Switch", &before))
                return 3;
        if (audio_mixer_text_equal(name, "Capture Volume") || audio_mixer_ends(name, " Capture Volume", &before))
                return 4;
        if (audio_mixer_text_equal(name, "Auto-Mute Mode"))
                return 5;
        return 0;
}

/*
        The step of an integer control that the hardware means as 0 dB, when the control says (a scale in hundredths of a
        dB in its TLV: the first word 1 is a scale, 4 and 5 a line between two ends): the highest step at or under 0 dB. A
        control with no scale, or one that is not a scale or a line, has none (-1) and the caller takes its top. The
        top is kept when the whole range is under 0 dB.
*/
static long audio_mixer_zero_db(int fd, const struct audio_ctl_info *info)
{
        struct audio_ctl_tlv tlv;
        long min = info->value.integer.min, max = info->value.integer.max, low, high, step;

        if (!(info->access & AUDIO_CTL_ACCESS_TLV_READ))
                return -1;
        memory_zero(&tlv, sizeof(tlv));
        tlv.numid = info->id.numid;
        tlv.length = sizeof(tlv.tlv);
        if (audio_sys_ioctl(fd, AUDIO_CTL_TLV_READ, &tlv) < 0 || tlv.tlv[1] < 8)
                return -1;
        {
                unsigned long span = max > min ? (unsigned long)max - (unsigned long)min : 0;

                if (span == 0 || span > (1ul << 30))
                        return -1;
                if (tlv.tlv[0] == AUDIO_CTL_TLVT_DB_SCALE)
                {
                        low = (int)tlv.tlv[2];
                        step = (long)(tlv.tlv[3] & 0xffff);
                        high = low + step * (long)span;
                }
                else if (tlv.tlv[0] == AUDIO_CTL_TLVT_DB_MINMAX || tlv.tlv[0] == AUDIO_CTL_TLVT_DB_MINMAX_MUTE)
                {
                        low = (int)tlv.tlv[2];
                        high = (int)tlv.tlv[3];
                        step = (high - low) / (long)span;
                }
                else
                        return -1;
        }
        if (high <= 0 || step <= 0)
                return -1;
        if (low >= 0)
                return min;
        {
                long zero = min + (0 - low) / step;
                return zero > max ? max : zero;
        }
}

// One control as it is wanted: written when it is not already so. Answers 1 when it is written, 0 when it was as wanted, -1 when it would not be written.
static int audio_mixer_set(int fd, const struct audio_ctl_info *info, long want, int enumerated)
{
        struct audio_ctl_value now, put;
        int changed = 0;
        unsigned int count = info->count < 128 ? info->count : 128;

        memory_zero(&now, sizeof(now));
        now.id = info->id;
        if (audio_sys_ioctl(fd, AUDIO_CTL_ELEM_READ, &now) < 0)
                return -1;
        put = now;
        for (unsigned int i = 0; i < count; i++)
        {
                if (enumerated)
                {
                        if (now.value.enumerated[i] != (unsigned int)want)
                                changed = 1;
                        put.value.enumerated[i] = (unsigned int)want;
                }
                else
                {
                        if (now.value.integer[i] != want)
                                changed = 1;
                        put.value.integer[i] = want;
                }
        }
        if (!changed)
                return 0;
        if (audio_sys_ioctl(fd, AUDIO_CTL_ELEM_WRITE, &put) < 0)
                return -1;
        return 1;
}

// The step of the enumerated control named, or -1.
static long audio_mixer_item(int fd, struct audio_ctl_info *info, const char *name)
{
        for (unsigned int item = 0; item < info->value.enumerated.items && item < 64; item++)
        {
                struct audio_ctl_info ask = *info;
                long i = 0;

                ask.value.enumerated.item = item;
                if (audio_sys_ioctl(fd, AUDIO_CTL_ELEM_INFO, &ask) < 0)
                        return -1;
                for (; i < 63 && name[i] && (unsigned char)ask.value.enumerated.name[i] == (unsigned char)name[i]; i++)
                        ;
                if (!name[i] && (i == 63 || !ask.value.enumerated.name[i]))
                        return item;
        }
        return -1;
}

/*
        The mixer of a card made fit to be heard (which has bit 1: the outputs) or to hear with (bit 2: the capture): see
        above. The report says what there was and what was done. Answers 0, or a negative errno when the mixer cannot be
        opened or listed (a card with none is a card that needs nothing here).
*/
static long audio_ctl_list(long card, struct audio_ctl_id *ids, unsigned int *used, unsigned int *count)
{
        struct audio_ctl_list list;
        char path[40];
        long fd, result;

        audio_alsa_path(path, card, 0, 0, 1);
        fd = audio_sys_open(path, AUDIO_O_RDWR | AUDIO_O_CLOEXEC | AUDIO_O_NOFOLLOW);
        if (fd < 0)
                return fd;
        memory_zero(&list, sizeof(list));
        list.space = AUDIO_MIXER_MAX;
        list.pids = ids;
        result = audio_sys_ioctl((int)fd, AUDIO_CTL_ELEM_LIST, &list);
        if (result < 0)
        {
                audio_sys_close((int)fd);
                return result;
        }
        *used = list.used;
        if (count)
                *count = list.count;
        return fd;
}

/*
        A routing switch of the playback path (kind 6 above): read, and counted with the first one that is off. It is what a card's
        route needs set, so a card with no routing file that is silent has its reason here.
*/
static void audio_mixer_route_look(int fd, const struct audio_ctl_id *id, struct audio_mixer_report *report)
{
        struct audio_ctl_info info;
        struct audio_ctl_value now;

        memory_zero(&info, sizeof(info));
        info.id = *id;
        if (audio_sys_ioctl(fd, AUDIO_CTL_ELEM_INFO, &info) < 0 || info.type != AUDIO_CTL_TYPE_BOOLEAN)
                return;
        memory_zero(&now, sizeof(now));
        now.id = *id;
        if (audio_sys_ioctl(fd, AUDIO_CTL_ELEM_READ, &now) < 0)
                return;
        report->routes++;
        if (now.value.integer[0] == 0)
        {
                if (!report->routes_off)
                        audio_alsa_text(report->first_route_off, id->name, 45);
                report->routes_off++;
        }
}

AUDIO_API long audio_mixer_prepare(long card, int which, struct audio_mixer_report *report)
{
        struct audio_ctl_id ids[AUDIO_MIXER_MAX];
        unsigned int used = 0, count = 0;
        long fd;

        memory_zero(report, sizeof(*report));
        fd = audio_ctl_list(card, ids, &used, &count);
        if (fd < 0)
                return fd;
        report->controls = count;
        // A card whose routing (ucm.c) made its mixer is left as that routing set it: its controls are the route's, not this step's.
        if (which & AUDIO_MIXER_ROUTED)
        {
                report->routed = 1;
                audio_sys_close((int)fd);
                return 0;
        }
        for (unsigned int k = 0; k < used && k < AUDIO_MIXER_MAX; k++)
        {
                struct audio_ctl_info info;
                int kind, changed;
                long want;

                if (ids[k].iface != AUDIO_CTL_IFACE_MIXER)
                        continue;
                kind = audio_mixer_kind(ids[k].name);
                if (kind == 6)
                {
                        if (which & 1)
                                audio_mixer_route_look((int)fd, &ids[k], report);
                        continue;
                }
                if (!kind || !(which & (kind == 3 || kind == 4 ? 2 : 1)))
                        continue;
                memory_zero(&info, sizeof(info));
                info.id = ids[k];
                if (audio_sys_ioctl((int)fd, AUDIO_CTL_ELEM_INFO, &info) < 0 || !(info.access & AUDIO_CTL_ACCESS_WRITE) || (info.access & AUDIO_CTL_ACCESS_INACTIVE))
                        continue;
                if (kind == 1 || kind == 3)
                {
                        if (info.type != AUDIO_CTL_TYPE_BOOLEAN)
                                continue;
                        want = 1;
                }
                else if (kind == 2 || kind == 4)
                {
                        if (info.type != AUDIO_CTL_TYPE_INTEGER)
                                continue;
                        want = audio_mixer_zero_db((int)fd, &info);
                        if (want < 0)
                                want = info.value.integer.max;
                }
                else
                {
                        if (info.type != AUDIO_CTL_TYPE_ENUMERATED)
                                continue;
                        want = audio_mixer_item((int)fd, &info, "Enabled");
                        if (want < 0)
                                continue;
                }
                if (kind == 3 || kind == 4)
                        report->capture++;
                else
                        report->output++;
                changed = audio_mixer_set((int)fd, &info, want, kind == 5);
                if (changed > 0)
                        report->changed++;
                else if (changed < 0)
                        report->failed++;
                // A switch that is still off is said: the sound will not be heard however it is played.
                if ((kind == 1 || kind == 3) && changed != 0)
                {
                        struct audio_ctl_value now;

                        memory_zero(&now, sizeof(now));
                        now.id = info.id;
                        if (audio_sys_ioctl((int)fd, AUDIO_CTL_ELEM_READ, &now) == 0 && now.value.integer[0] == 0)
                        {
                                if (!report->left_off)
                                        audio_alsa_text(report->first_off, ids[k].name, 45);
                                report->left_off++;
                        }
                }
        }
        audio_sys_close((int)fd);
        return 0;
}

/* ---- what is plugged in ---- */

/*
        A card says what is in its jacks: controls of the card itself (interface 0) named "<pin> Jack", booleans that are 1
        while something is plugged in. An HDMI or DisplayPort pin is "HDMI/DP,pcm=<device> Jack" (1 while a display is
        there), an analog output's has Headphone, Line Out or Speaker in its name ("Headphone Jack", "Front Headphone Jack",
        "Line Out Jack"), the inputs have Mic or Line In ("Mic Jack", "Line Jack") and are not the question. A pin that cannot
        tell is "... Phantom Jack", which is there as an internal speaker is (a Speaker output on the mixer): an output that
        is always there. The kernel keeps the answer from the last event of the pin, so asking costs no wake of the codec and
        may be asked again every few seconds.
*/
struct audio_jacks
{
        unsigned long long hdmi_known, hdmi_plugged; // by PCM device number under 64: the pin has a jack control, and a display is in it
        int output_jacks, output_plugged;            // the analog outputs' jacks the card has, and how many have something in them
        int always;                                  // an output that is always there: an internal speaker, or a pin that cannot tell
};

// The number after "HDMI/DP,pcm=" in a control's name, or -1 when the name is not of that form.
static long audio_jack_pcm(const unsigned char *name)
{
        static const char prefix[] = "HDMI/DP,pcm=";
        long at = 0, number = 0;

        for (; prefix[at]; at++)
                if (name[at] != (unsigned char)prefix[at])
                        return -1;
        if (name[at] < '0' || name[at] > '9')
                return -1;
        for (; name[at] >= '0' && name[at] <= '9' && number < 1000; at++)
                number = number * 10 + (name[at] - '0');
        return name[at] == ' ' ? number : -1;
}

// Is the text somewhere in the name (a name is 44 bytes at most).
static int audio_mixer_has(const unsigned char *name, const char *text)
{
        return memory_search((const address_any)name, string_length_max((string_address)name, 44),
                             (const address_any)text, string_length((string_address)text)) != null;
}

/*
        What the card says is in its jacks, into jacks. Answers 0, or a negative errno when the card's control file will
        not open or be listed (the jacks are then as they were zeroed: nothing known, which ranks as can't tell).
*/
AUDIO_API long audio_jacks_read(long card, struct audio_jacks *jacks)
{
        struct audio_ctl_id ids[AUDIO_MIXER_MAX];
        unsigned int used = 0;
        long fd;

        memory_zero(jacks, sizeof(*jacks));
        fd = audio_ctl_list(card, ids, &used, 0);
        if (fd < 0)
                return fd;
        for (unsigned int k = 0; k < used && k < AUDIO_MIXER_MAX; k++)
        {
                struct audio_ctl_value now;
                long before, pcm;

                if (ids[k].iface == AUDIO_CTL_IFACE_MIXER)
                {
                        // An internal speaker is an output of the mixer with no jack to tell: there as long as the machine is.
                        if ((audio_mixer_ends(ids[k].name, " Playback Switch", &before) || audio_mixer_ends(ids[k].name, " Playback Volume", &before)) && audio_mixer_has(ids[k].name, "Speaker"))
                                jacks->always = 1;
                        continue;
                }
                if (ids[k].iface != AUDIO_CTL_IFACE_CARD || !audio_mixer_ends(ids[k].name, " Jack", &before) || audio_mixer_has(ids[k].name, "Mic"))
                        continue;
                pcm = audio_jack_pcm(ids[k].name);
                if (pcm < 0)
                {
                        if (!audio_mixer_has(ids[k].name, "Headphone") && !audio_mixer_has(ids[k].name, "Line Out") && !audio_mixer_has(ids[k].name, "Speaker"))
                                continue;
                        if (audio_mixer_has(ids[k].name, "Phantom"))
                        {
                                jacks->always = 1;
                                continue;
                        }
                }
                memory_zero(&now, sizeof(now));
                now.id = ids[k];
                if (audio_sys_ioctl((int)fd, AUDIO_CTL_ELEM_READ, &now) < 0)
                        continue;
                if (pcm >= 0)
                {
                        if (pcm < 64)
                        {
                                jacks->hdmi_known |= 1ull << pcm;
                                if (now.value.integer[0])
                                        jacks->hdmi_plugged |= 1ull << pcm;
                        }
                        continue;
                }
                jacks->output_jacks++;
                if (now.value.integer[0])
                        jacks->output_plugged++;
        }
        audio_sys_close((int)fd);
        return 0;
}

/*
        How well a playback device is placed to be heard when nobody chose one, by what its card says is plugged in:
        6 an analog or USB output that can be heard (an internal speaker, something in a jack, or no jack that could tell),
        5 an HDMI or DisplayPort output with a display in it,
        4 one whose pin cannot tell,
        3 an analog output with nothing in any jack,
        2 an HDMI or DisplayPort output with no display.
        The better rank is the one played on; ties go to the first. Plugged-in analog outranks a display as sound servers
        have it (the speakers or headphones that were put in are what was meant), and a display outranks a jack with nothing
        in it (a desktop with its sound from the monitor). A USB card is judged by its jacks as an analog one is: a board's
        own sound is often a USB codec (Realtek's ALC4080 on AM5 boards, "Speaker - Output Jack" and "Headphone - Output
        Jack" as UAC2's connectors say them), there with nothing plugged into it; a USB headset or DAC has no jack controls
        and is heard.
*/
AUDIO_API int audio_output_rank(const struct audio_jacks *jacks, int hdmi, long device)
{
        if (hdmi)
        {
                if (device < 0 || device >= 64 || !((jacks->hdmi_known >> device) & 1))
                        return 4;
                return (jacks->hdmi_plugged >> device) & 1 ? 5 : 2;
        }
        if (jacks->always || !jacks->output_jacks || jacks->output_plugged)
                return 6;
        return 3;
}

#endif // AUDIO_ALSA_INCLUDED
