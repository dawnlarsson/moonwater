/*
        waterlink-bluetooth: the Mac's RFCOMM channel for the link (bluetooth.c).

        The link on a Mac is a C program entered at lib.c's _start, with no
        Objective-C runtime in it, and IOBluetooth is an Objective-C
        framework: so the channel is this helper's. The link starts it with
        one end of a socket pair as descriptor 3, and it moves bytes between
        that and an IOBluetoothRFCOMMChannel to the device until either ends.
        It knows nothing of the link: what it carries is the link's framed,
        sealed datagrams, and the link's own keys decide who is who, so a
        device here is trusted with nothing.

                waterlink-bluetooth connect AA:BB:CC:DD:EE:FF CHANNEL
                        the channel (1 to 30), or with 0 the one the device's
                        Serial Port service names (SDP); descriptor 3 is the
                        link's end
                waterlink-bluetooth address
                        this Mac's own Bluetooth address
                waterlink-bluetooth devices
                        the devices this Mac is paired with, and their addresses

        The device is paged and the channel opened before anything else, both
        waited on (a page nothing answers is kIOReturnTimeout in about fifteen
        seconds), and nothing is read from descriptor 3 until the channel is
        open, so what the link sends first waits in the pair. A channel that
        does not open in LINK_HELPER_OPEN seconds, or closes, or a descriptor
        that ends, ends the helper. The exit status says which (3 no channel,
        4 a write to the channel failed, 5 the address or channel was wrong,
        6 the open took too long). Its words go to standard error, which the
        link points at /dev/null: WATERLINK_BLUETOOTH_LOG names a file to
        append them to.

        Bluetooth is a privacy-protected resource since macOS 11: the first
        use asks the person, and a program with no NSBluetoothAlwaysUsageDescription
        is stopped before it can ask. A command-line tool has no bundle, so
        its Info.plist is the __TEXT,__info_plist section below, which the
        system reads as a bundle's once a signature binds it. The permission
        is the responsible process's: the terminal a client runs in, or this
        binary when the listener started it detached.

        Built with Apple's clang against the SDK the link is built against,
        and signed ad hoc again so the signature binds the Info.plist (the
        linker's own does not):

            xcrun clang -fobjc-arc -O2 -framework Foundation -framework IOBluetooth \
                -o waterlink-bluetooth src/waterlink/bluetooth_darwin.m
            codesign -s - -f waterlink-bluetooth

        and put beside waterlink (or named in WATERLINK_BLUETOOTH_HELPER).

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#import <Foundation/Foundation.h>
#import <IOBluetooth/IOBluetooth.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LINK_HELPER_STREAM 3
#define LINK_HELPER_OPEN 30 // seconds, for the device to be paged and the channel to open
#define LINK_HELPER_READ 65536

__attribute__((used, section("__TEXT,__info_plist"))) static const char link_helper_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>\n"
    "<key>CFBundleIdentifier</key><string>com.github.dawnlarsson.moonwater.waterlink-bluetooth</string>\n"
    "<key>CFBundleName</key><string>waterlink-bluetooth</string>\n"
    "<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>\n"
    "<key>NSBluetoothAlwaysUsageDescription</key>"
    "<string>Waterlink carries its link to a linked machine over Bluetooth (RFCOMM) when the network does not reach it.</string>\n"
    "</dict></plist>\n";

static void link_helper_say(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void link_helper_say(const char *format, ...)
{
        va_list arguments;

        va_start(arguments, format);
        fputs("waterlink-bluetooth: ", stderr);
        vfprintf(stderr, format, arguments);
        fputc('\n', stderr);
        fflush(stderr);
        va_end(arguments);
}

static void link_helper_late(int number)
{
        static const char said[] = "waterlink-bluetooth: the channel did not open in time\n";

        (void)number;
        (void)write(2, said, sizeof said - 1);
        _exit(6);
}

static BOOL link_helper_write_all(int descriptor, const uint8_t *bytes, size_t length)
{
        while (length)
        {
                ssize_t wrote = write(descriptor, bytes, length);

                if (wrote < 0 && errno == EINTR)
                        continue;
                if (wrote <= 0)
                        return NO;
                bytes += wrote;
                length -= (size_t)wrote;
        }
        return YES;
}

//      AA:BB:CC:DD:EE:FF or with dashes, as IOBluetooth writes one: the dashed form, or nil.
static NSString *link_helper_address(const char *text)
{
        char dashed[18];

        if (strlen(text) != 17)
                return nil;
        for (int at = 0; at < 17; at++)
        {
                char c = text[at];

                if (at % 3 == 2)
                {
                        if (c != ':' && c != '-')
                                return nil;
                        dashed[at] = '-';
                }
                else if (isxdigit((unsigned char)c))
                        dashed[at] = (char)tolower((unsigned char)c);
                else
                        return nil;
        }
        dashed[17] = 0;
        return [NSString stringWithUTF8String:dashed];
}

//      IOBluetooth's aa-bb-cc-dd-ee-ff as the link writes one, AA:BB:CC:DD:EE:FF.
static const char *link_helper_said(NSString *address)
{
        static char text[18];
        const char *from = address.UTF8String;

        if (!from || strlen(from) != 17)
                return "?";
        for (int at = 0; at < 17; at++)
                text[at] = at % 3 == 2 ? ':' : (char)toupper((unsigned char)from[at]);
        text[17] = 0;
        return text;
}

@interface LinkHelperRelay : NSObject <IOBluetoothRFCOMMChannelDelegate>
@property(nonatomic, strong) IOBluetoothRFCOMMChannel *channel;
@property(nonatomic, strong) dispatch_source_t reader;
@property(nonatomic) BOOL open;
@property(nonatomic) BOOL asked; // an SDP query has answered
@property(nonatomic) IOReturn askedStatus;
@end

@implementation LinkHelperRelay

- (void)startReading
{
        dispatch_source_t reader =
                dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, LINK_HELPER_STREAM, 0, dispatch_get_main_queue());

        dispatch_source_set_event_handler(reader, ^{
                static uint8_t bytes[LINK_HELPER_READ];
                ssize_t got = read(LINK_HELPER_STREAM, bytes, sizeof bytes);
                BluetoothRFCOMMMTU mtu = [self.channel getMTU];

                if (got < 0 && (errno == EAGAIN || errno == EINTR))
                        return;
                if (got <= 0)
                {
                        //      The link let go of its end: the channel goes with it.
                        [self.channel closeChannel];
                        exit(0);
                }
                if (!mtu)
                        mtu = 127; // RFCOMM's least frame
                for (ssize_t at = 0; at < got;)
                {
                        UInt16 piece = (UInt16)((size_t)(got - at) < mtu ? (size_t)(got - at) : mtu);
                        IOReturn wrote = [self.channel writeSync:bytes + at length:piece];

                        if (wrote != kIOReturnSuccess)
                        {
                                link_helper_say("a write to the channel failed: 0x%x", wrote);
                                exit(4);
                        }
                        at += piece;
                }
        });
        self.reader = reader;
        dispatch_resume(reader);
}

//      The synchronous open says the same, and starts the reading itself when this has not.
- (void)rfcommChannelOpenComplete:(IOBluetoothRFCOMMChannel *)rfcommChannel status:(IOReturn)error
{
        if (error != kIOReturnSuccess)
        {
                link_helper_say("the channel did not open: 0x%x", error);
                exit(3);
        }
        if (self.open)
                return;
        self.channel = rfcommChannel;
        self.open = YES;
        [self startReading];
}

- (void)rfcommChannelData:(IOBluetoothRFCOMMChannel *)rfcommChannel data:(void *)dataPointer length:(size_t)dataLength
{
        (void)rfcommChannel;
        //      A blocking write: a link that reads slowly holds the channel's
        //      credits, and RFCOMM's flow control holds the far side.
        if (!link_helper_write_all(LINK_HELPER_STREAM, dataPointer, dataLength))
        {
                [self.channel closeChannel];
                exit(0);
        }
}

- (void)rfcommChannelClosed:(IOBluetoothRFCOMMChannel *)rfcommChannel
{
        (void)rfcommChannel;
        exit(self.open ? 0 : 3);
}

- (void)sdpQueryComplete:(IOBluetoothDevice *)device status:(IOReturn)status
{
        (void)device;
        self.asked = YES;
        self.askedStatus = status;
        CFRunLoopStop(CFRunLoopGetMain());
}

@end

static int link_helper_connect(const char *address_text, const char *channel_text)
{
        LinkHelperRelay *relay = [LinkHelperRelay new];
        NSString *address = link_helper_address(address_text);
        char *after = NULL;
        long channel = strtol(channel_text, &after, 10);
        IOBluetoothDevice *device;
        IOBluetoothRFCOMMChannel *channel_made = nil;
        IOReturn paged;
        IOReturn opened;

        if (!address || !after || *after || after == channel_text || channel < 0 || channel > 30)
        {
                link_helper_say("connect wants AA:BB:CC:DD:EE:FF and a channel, 0 to 30");
                return 5;
        }
        if (fcntl(LINK_HELPER_STREAM, F_GETFD) < 0)
        {
                link_helper_say("descriptor %d is not open: the link starts this with its end there",
                                LINK_HELPER_STREAM);
                return 5;
        }
        device = [IOBluetoothDevice deviceWithAddressString:address];
        if (!device)
        {
                link_helper_say("%s is no device IOBluetooth takes", address_text);
                return 5;
        }
        //      Every step to the open channel is waited on here, the process
        //      has nothing else to do, and the alarm bounds the lot: an
        //      asynchronous open to a device that does not answer its page
        //      calls nobody back (macOS 27, BCM_4388: no word in 70 seconds),
        //      where the page waited on answers kIOReturnTimeout in about 15.
        signal(SIGALRM, link_helper_late);
        alarm(LINK_HELPER_OPEN);
        paged = [device openConnection];
        if (paged != kIOReturnSuccess)
        {
                link_helper_say("%s did not answer its page: 0x%x", address_text, paged);
                return 3;
        }
        if (!channel)
        {
                //      The channel the device's Serial Port service names: its
                //      records as IOBluetooth has them, asked for once when it
                //      has none.
                IOBluetoothSDPUUID *serial = [IOBluetoothSDPUUID uuid16:kBluetoothSDPUUID16ServiceClassSerialPort];
                IOBluetoothSDPServiceRecord *record = [device getServiceRecordForUUID:serial];
                BluetoothRFCOMMChannelID found = 0;

                if (!record)
                {
                        IOReturn asked = [device performSDPQuery:relay];

                        if (asked != kIOReturnSuccess)
                        {
                                link_helper_say("its records (SDP) could not be asked for: 0x%x", asked);
                                return 3;
                        }
                        while (!relay.asked)
                                CFRunLoopRun();
                        record = [device getServiceRecordForUUID:serial];
                }
                if (!record || [record getRFCOMMChannelID:&found] != kIOReturnSuccess || !found)
                {
                        link_helper_say("%s names no Serial Port service (SDP 0x%x)", address_text,
                                        relay.askedStatus);
                        return 3;
                }
                channel = found;
        }
        opened = [device openRFCOMMChannelSync:&channel_made withChannelID:(BluetoothRFCOMMChannelID)channel
                                      delegate:relay];
        if (opened != kIOReturnSuccess || !channel_made)
        {
                link_helper_say("the channel to %s on %ld could not be opened: 0x%x", address_text, channel,
                                opened);
                return 3;
        }
        alarm(0);
        relay.channel = channel_made;
        if (!relay.open)
        {
                relay.open = YES;
                [relay startReading];
        }
        for (;;)
                CFRunLoopRun();
}

int main(int count, const char *words[])
{
        @autoreleasepool
        {
                const char *log = getenv("WATERLINK_BLUETOOTH_LOG");

                signal(SIGPIPE, SIG_IGN);
                if (log && *log)
                        (void)freopen(log, "a", stderr);
                if (count == 4 && !strcmp(words[1], "connect"))
                        return link_helper_connect(words[2], words[3]);
                if (count == 2 && !strcmp(words[1], "address"))
                {
                        IOBluetoothHostController *host = [IOBluetoothHostController defaultController];
                        NSString *address = host ? [host addressAsString] : nil;

                        if (!address)
                        {
                                link_helper_say("no Bluetooth controller answered (off, or no permission)");
                                return 3;
                        }
                        printf("%s\n", link_helper_said(address));
                        return 0;
                }
                if (count == 2 && !strcmp(words[1], "devices"))
                {
                        for (IOBluetoothDevice *device in [IOBluetoothDevice pairedDevices])
                                printf("%s  %s\n", link_helper_said(device.addressString),
                                       device.name ? device.name.UTF8String : "");
                        return 0;
                }
                fprintf(stderr, "usage: waterlink-bluetooth connect AA:BB:CC:DD:EE:FF CHANNEL\n"
                                "       waterlink-bluetooth address\n"
                                "       waterlink-bluetooth devices\n");
                return 2;
        }
}
