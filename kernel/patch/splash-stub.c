// SPDX-License-Identifier: GPL-2.0
/*
 * Moonwater's boot splash, drawn by the EFI stub before the kernel starts,
 * and the count of starts that did not finish, kept on the same volume.
 *
 * kernel/patch/apply copies this file into drivers/firmware/efi/libstub as
 * moonwater-splash.c, adds its object to the stub's list and calls
 * efi_moonwater_boot() and efi_moonwater_splash() from the stub's entry,
 * before the kernel is decompressed on x86 and before and once the display is
 * known on arm64 and riscv64. The splash format, its parser and the placing
 * are src/moonwater/splash.c, which the shell and the checks build as well;
 * this file is only the firmware calls round them.
 *
 * The picture is \EFI\moonwater\splash.ppm on the volume the image was loaded
 * from, or the built-in Moonwater wordmark (src/sh/splash_mark.c) in black on
 * pure white when no valid splash.ppm is present (such as a live USB stick).
 * It is read through the firmware's own file protocol, the one the stub
 * reads initrd= files with, checked whole, and drawn with the Graphics Output
 * Protocol's block transfer on the display the kernel is handed: the screen is
 * filled with the picture's corner colour (pure white for the default splash)
 * and the picture put in the middle of it. Nothing is cleared after that by
 * this stub, so it stays until the kernel's Canvas client or the desktop draws.
 *
 * Every failure of the splash is silence. No display, no memory, or
 * mixed-mode firmware (32-bit firmware under a 64-bit kernel, where the block
 * transfer has no thunk): the screen is left as the firmware had it and the
 * stub goes on. The splash writes nothing, and nothing here can return an
 * error to the entry that called it.
 *
 * The count (efi_moonwater_boot, at the foot of this file) is the one write:
 * see there.
 */

#include <linux/efi.h>
#include <asm/efi.h>
#include <asm/setup.h>

#include "efistub.h"

#include "../../../../kernel/moonwater/splash.c"
#include "moonwater-splash-mark.c"

#define MOONWATER_SPLASH_FILL	0	/* EfiBltVideoFill */
#define MOONWATER_SPLASH_DRAW	2	/* EfiBltBufferToVideo */
#define MOONWATER_SPLASH_CHUNK	0x10000	/* a read, as file.c reads in pieces */

typedef efi_status_t (__efiapi *moonwater_splash_blt_t)(
				efi_graphics_output_protocol_t *, void *pixels,
				int operation,
				unsigned long source_x, unsigned long source_y,
				unsigned long x, unsigned long y,
				unsigned long width, unsigned long height,
				unsigned long delta);

/*
 * The display the kernel is handed, as gop.c picks it: the first with a
 * console on it, else the first there is, and never one that only transfers
 * blocks, which the kernel is not handed at all.
 */
static efi_graphics_output_protocol_t *moonwater_splash_display(void)
{
	efi_guid_t gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
	efi_guid_t console_guid = EFI_CONSOLE_OUT_DEVICE_GUID;
	efi_graphics_output_protocol_t *first = NULL;
	efi_handle_t *handles = NULL;
	unsigned long count = 0;
	unsigned long at;

	if (efi_bs_call(locate_handle_buffer, EFI_LOCATE_BY_PROTOCOL, &gop_guid,
			NULL, &count, &handles) != EFI_SUCCESS || !handles)
		return NULL;

	for (at = 0; at < count; at++) {
		efi_graphics_output_protocol_t *gop = NULL;
		efi_graphics_output_protocol_mode_t *mode;
		efi_graphics_output_mode_info_t *info;
		void *console = NULL;

		if (efi_bs_call(handle_protocol, handles[at], &gop_guid,
				(void **)&gop) != EFI_SUCCESS || !gop)
			continue;

		mode = efi_table_attr(gop, mode);
		info = mode ? efi_table_attr(mode, info) : NULL;
		if (!info || info->pixel_format == PIXEL_BLT_ONLY ||
		    info->pixel_format >= PIXEL_FORMAT_MAX)
			continue;

		if (efi_bs_call(handle_protocol, handles[at], &console_guid,
				&console) == EFI_SUCCESS) {
			first = gop;
			break;
		}
		if (!first)
			first = gop;
	}

	efi_bs_call(free_pool, handles);
	return first;
}

/*
 * The volume the image was loaded from, opened, and the image's own loaded
 * image protocol in *loaded; NULL when the firmware gives no file system for
 * it (an image loaded from memory or the network).
 */
static efi_file_protocol_t *moonwater_volume(efi_handle_t handle,
					     efi_loaded_image_t **loaded)
{
	efi_guid_t image_guid = LOADED_IMAGE_PROTOCOL_GUID;
	efi_guid_t fs_guid = EFI_FILE_SYSTEM_GUID;
	efi_simple_file_system_protocol_t *fs = NULL;
	efi_loaded_image_t *image = NULL;
	efi_file_protocol_t *volume = NULL;
	efi_handle_t device;

	if (efi_bs_call(handle_protocol, handle, &image_guid,
			(void **)&image) != EFI_SUCCESS || !image)
		return NULL;
	if (loaded)
		*loaded = image;

	device = efi_table_attr(image, device_handle);
	if (!device ||
	    efi_bs_call(handle_protocol, device, &fs_guid,
			(void **)&fs) != EFI_SUCCESS || !fs)
		return NULL;

	if (efi_call_proto(fs, open_volume, &volume) != EFI_SUCCESS)
		return NULL;
	return volume;
}

/*
 * A file's bytes into room bytes: how many there were, and room when there
 * were that many or more. 0 when the file is empty or could not be read.
 */
static unsigned long moonwater_file_read(efi_file_protocol_t *file, u8 *into,
					 unsigned long room)
{
	unsigned long length = 0;

	while (length < room) {
		unsigned long got = room - length;

		if (got > MOONWATER_SPLASH_CHUNK)
			got = MOONWATER_SPLASH_CHUNK;
		if (efi_call_proto(file, read, &got,
				   into + length) != EFI_SUCCESS ||
		    got > room - length)
			return 0;
		if (!got)
			break;
		length += got;
	}
	return length;
}

/*
 * The named file's bytes on the volume into room bytes, as
 * moonwater_file_read counts them; 0 when there is no such file.
 */
static unsigned long moonwater_named_read(efi_file_protocol_t *volume,
					  const efi_char16_t *name, u8 *into,
					  unsigned long room)
{
	efi_file_protocol_t *file = NULL;
	unsigned long length = 0;

	if (efi_call_proto(volume, open, &file, (efi_char16_t *)name,
			   EFI_FILE_MODE_READ, 0) == EFI_SUCCESS && file) {
		length = moonwater_file_read(file, into, room);
		efi_call_proto(file, close);
	}
	return length;
}

/*
 * The picture's bytes into room bytes: how many there were, and room when
 * there were that many or more, which is a file too long to be a picture. 0
 * when there is no file, or it could not be read.
 */
static unsigned long moonwater_splash_read(efi_handle_t handle, u8 *into,
					   unsigned long room)
{
	static const efi_char16_t name[] = L"\\EFI\\moonwater\\splash.ppm";
	efi_file_protocol_t *volume = moonwater_volume(handle, NULL);
	unsigned long length;

	if (!volume)
		return 0;
	length = moonwater_named_read(volume, name, into, room);
	efi_call_proto(volume, close);
	return length;
}

void efi_moonwater_splash(efi_handle_t handle)
{
	efi_graphics_output_protocol_mode_t *mode;
	efi_graphics_output_mode_info_t *info;
	efi_graphics_output_protocol_t *gop;
	moonwater_splash_blt_t blt;
	struct splash_image image;
	struct splash_place place;
	unsigned long length;
	unsigned long at;
	u8 bg[4] = { 255, 255, 255, 0 };
	u8 *pixels = NULL;
	u8 *bytes = NULL;
	int have_file = 0;

	if (!efi_is_native())
		return;

	gop = moonwater_splash_display();
	if (!gop || !gop->blt)
		return;

	mode = efi_table_attr(gop, mode);
	info = efi_table_attr(mode, info);
	blt = (moonwater_splash_blt_t)gop->blt;

	if (efi_bs_call(allocate_pool, EFI_LOADER_DATA, SPLASH_FILE_MOST + 1,
			(void **)&bytes) == EFI_SUCCESS && bytes) {
		length = moonwater_splash_read(handle, bytes,
					       SPLASH_FILE_MOST + 1);
		if (length && !splash_parse(bytes, length, &image)) {
			have_file = 1;
			bg[0] = image.rgb[2];
			bg[1] = image.rgb[1];
			bg[2] = image.rgb[0];
			bg[3] = 0;
		}
	}

	if (!have_file) {
		image.width = SPLASH_MARK_W;
		image.height = SPLASH_MARK_H;
		image.rgb = NULL;
	}

	splash_place(&image, info->horizontal_resolution,
		     info->vertical_resolution, &place);
	if (!place.width || !place.height)
		goto done;

	blt(gop, bg, MOONWATER_SPLASH_FILL, 0, 0, 0, 0,
	    info->horizontal_resolution, info->vertical_resolution, 0);

	if (efi_bs_call(allocate_pool, EFI_LOADER_DATA,
			(unsigned long)image.width * image.height * 4,
			(void **)&pixels) != EFI_SUCCESS || !pixels)
		goto done;

	if (have_file) {
		splash_pixels(&image, pixels);
	} else {
		for (at = 0; at < (unsigned long)SPLASH_MARK_W * SPLASH_MARK_H;
		     at++) {
			u8 grey = (u8)(255u -
				(((unsigned int)splash_mark[at >> 2] >>
				  (6 - 2 * (at & 3))) & 3u) * 85u);

			pixels[at * 4] = grey;
			pixels[at * 4 + 1] = grey;
			pixels[at * 4 + 2] = grey;
			pixels[at * 4 + 3] = 0;
		}
	}

	blt(gop, pixels, MOONWATER_SPLASH_DRAW, place.source_x, place.source_y,
	    place.x, place.y, place.width, place.height,
	    (unsigned long)image.width * 4);

	efi_bs_call(free_pool, pixels);
done:
	if (bytes)
		efi_bs_call(free_pool, bytes);
}

/*
 * The starts that did not finish.
 *
 * \EFI\moonwater\tries on the volume the image was loaded from holds a number:
 * the starts since the last one that finished. Each start adds one before the
 * kernel runs, and the running system writes 0 once a start has gone far
 * enough to call it good (moonwater boot, src/sh/host/disk.c). With no such
 * file nothing is counted and nothing changes: a live stick, a machine that
 * has never finished a start, an image booted from memory. A volume the
 * firmware will not write (no FAT write, a read-only stick) is counted as
 * it reads and never climbs, which is the same.
 *
 * What a count chooses, so that a machine whose new kernel or device tree
 * hangs, panics or loses its screen is never stuck in that loop:
 *
 *   0, 1      the image as it is.
 *   2, 3      \EFI\moonwater\previous.efi, the build the last update replaced,
 *             started from here with moonwater.previous=COUNT as its options
 *             (and the same device and volume, so its own stub finds its
 *             device tree). A stub that finds that word in its options counts
 *             nothing and chains nothing: the start is counted already.
 *   4 and up  (and 2, 3 when there is no previous.efi, or it would not
 *             start) this image with a safe command line: nomodeset (the firmware's
 *             framebuffer stays the screen; no display driver takes it
 *             over), and the words in \EFI\moonwater\safe, which anybody can
 *             edit from another machine (an initcall_blacklist= naming a
 *             driver that hangs the machine, a module's option).
 *   6 and up  the same, and every initcall said on the console as it starts
 *             and ends, at every log level, so the last line on the screen
 *             (and in pstore) names what stopped the machine.
 *
 * The words go to the kernel through a configuration table
 * (LINUX_EFI_MOONWATER_BOOT_GUID), which drivers/firmware/efi/efi.c reads
 * and adds to the command line: a profile whose command line is forced
 * (CONFIG_CMDLINE_FORCE, the phones') drops whatever the stub hands it, and
 * this table is read whichever way the line was made. The words always
 * carry moonwater.tries=COUNT (and moonwater.safe=COUNT when safe), so the
 * system can say why it started the way it did.
 *
 * Every failure here is the image starting as it is. Nothing is written but
 * the count.
 */
#define MOONWATER_BOOT_PREVIOUS	2
#define MOONWATER_BOOT_SAFE	4
#define MOONWATER_BOOT_LOUD	6
/* Six digits: a count that has climbed that far stays there. */
#define MOONWATER_BOOT_MOST	999999u

/*
 * The firmware's Write takes the count by address and answers what it wrote
 * there; the stub's own table, which never writes, has it by value.
 */
typedef efi_status_t (__efiapi *moonwater_file_write_t)(efi_file_protocol_t *,
							unsigned long *, void *);

static const efi_char16_t moonwater_boot_tries[] = L"\\EFI\\moonwater\\tries";
static const efi_char16_t moonwater_boot_previous_path[] = L"\\EFI\\moonwater\\previous.efi";
static const efi_char16_t moonwater_boot_safe[] = L"\\EFI\\moonwater\\safe";
static const char moonwater_boot_marker[] = "moonwater.previous=";

/* The decimal number text begins with, at most MOONWATER_BOOT_MOST. */
static unsigned long moonwater_boot_number(const u8 *text, unsigned long length)
{
	unsigned long number = 0;
	unsigned long at;

	for (at = 0; at < length && text[at] >= '0' && text[at] <= '9'; at++) {
		number = number * 10 + (text[at] - '0');
		if (number > MOONWATER_BOOT_MOST)
			return MOONWATER_BOOT_MOST;
	}
	return number;
}

/* number in decimal at into, which has room for seven bytes; the length. */
static unsigned long moonwater_boot_digits(unsigned long number, char *into)
{
	char backwards[8];
	unsigned long count = 0;
	unsigned long at;

	do {
		backwards[count++] = '0' + number % 10;
		number /= 10;
	} while (number && count < 6);
	for (at = 0; at < count; at++)
		into[at] = backwards[count - 1 - at];
	return count;
}

/*
 * The count after moonwater.previous= in the image's options: the start a
 * parent counted and chained here for. -1 when the options carry no such word.
 */
static long moonwater_boot_chained(efi_loaded_image_t *image)
{
	const efi_char16_t *options = efi_table_attr(image, load_options);
	unsigned long chars = efi_table_attr(image, load_options_size) / 2;
	unsigned long length = sizeof(moonwater_boot_marker) - 1;
	unsigned long at, k;

	if (!options)
		return -1;
	for (at = 0; at + length <= chars; at++) {
		unsigned long number = 0;

		for (k = 0; k < length; k++)
			if (options[at + k] != (efi_char16_t)moonwater_boot_marker[k])
				break;
		if (k != length)
			continue;
		for (at += length; at < chars && options[at] >= '0' &&
		     options[at] <= '9' && number < MOONWATER_BOOT_MOST; at++)
			number = number * 10 + (options[at] - '0');
		return (long)number;
	}
	return -1;
}

/*
 * Reads the count and writes it one higher: the count before this start, or
 * -1 when there is no count to keep. The file is written in place: a count
 * only grows here, so its old digits are always covered.
 */
static long moonwater_boot_count(efi_file_protocol_t *volume)
{
	efi_file_protocol_t *file = NULL;
	unsigned long length, written;
	unsigned long tries;
	char text[8];
	u8 read[16];

	if (efi_call_proto(volume, open, &file,
			   (efi_char16_t *)moonwater_boot_tries,
			   EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0) != EFI_SUCCESS ||
	    !file) {
		/* A volume that cannot be written is still read. */
		length = moonwater_named_read(volume, moonwater_boot_tries,
					      read, sizeof(read));
		return length ? (long)moonwater_boot_number(read, length) : -1;
	}

	length = moonwater_file_read(file, read, sizeof(read));
	tries = moonwater_boot_number(read, length);
	written = moonwater_boot_digits(tries < MOONWATER_BOOT_MOST ? tries + 1 : tries, text);
	text[written++] = '\n';
	if (efi_call_proto(file, set_position, 0) == EFI_SUCCESS)
		((moonwater_file_write_t)(void *)file->write)(file, &written, text);
	efi_call_proto(file, flush);
	efi_call_proto(file, close);
	return (long)tries;
}

/*
 * previous.efi, started as a child of this image with the device, the volume
 * and moonwater.previous=COUNT as its options. Returns only when it could not
 * be started or gave up, and the start goes on as a safe one.
 */
static void moonwater_boot_previous(efi_handle_t handle, efi_loaded_image_t *image,
				    efi_file_protocol_t *volume, unsigned long tries)
{
	efi_guid_t info_guid = EFI_FILE_INFO_ID;
	efi_guid_t image_guid = LOADED_IMAGE_PROTOCOL_GUID;
	struct {
		efi_file_info_t info;
		efi_char16_t name[64];
	} info;
	efi_file_protocol_t *file = NULL;
	efi_loaded_image_t *child = NULL;
	efi_handle_t started = NULL;
	efi_char16_t *options = NULL;
	unsigned long room = sizeof(info);
	unsigned long size, length, at;
	char digits[8];
	u8 *bytes = NULL;

	if (efi_call_proto(volume, open, &file,
			   (efi_char16_t *)moonwater_boot_previous_path,
			   EFI_FILE_MODE_READ, 0) != EFI_SUCCESS || !file)
		return;
	if (efi_call_proto(file, get_info, &info_guid, &room, &info) != EFI_SUCCESS ||
	    !info.info.file_size ||
	    efi_bs_call(allocate_pool, EFI_LOADER_DATA, info.info.file_size,
			(void **)&bytes) != EFI_SUCCESS) {
		efi_call_proto(file, close);
		return;
	}
	size = moonwater_file_read(file, bytes, info.info.file_size);
	efi_call_proto(file, close);

	length = moonwater_boot_digits(tries, digits);
	if (size != info.info.file_size ||
	    efi_bs_call(allocate_pool, EFI_LOADER_DATA,
			(sizeof(moonwater_boot_marker) + length) * 2,
			(void **)&options) != EFI_SUCCESS)
		goto done;
	for (at = 0; at < sizeof(moonwater_boot_marker) - 1; at++)
		options[at] = moonwater_boot_marker[at];
	for (unsigned long k = 0; k < length; k++)
		options[at++] = digits[k];
	options[at++] = 0;

	if (efi_bs_call(load_image, false, handle, NULL, bytes, size,
			&started) != EFI_SUCCESS || !started)
		goto done;
	if (efi_bs_call(handle_protocol, started, &image_guid,
			(void **)&child) != EFI_SUCCESS || !child) {
		efi_bs_call(unload_image, started);
		goto done;
	}
	child->device_handle = efi_table_attr(image, device_handle);
	child->load_options = options;
	child->load_options_size = at * 2;

	efi_info("Moonwater: %lu starts did not finish; starting the previous build\n", tries);
	efi_bs_call(start_image, started, NULL, NULL);
	efi_bs_call(unload_image, started);
done:
	if (options)
		efi_bs_call(free_pool, options);
	efi_bs_call(free_pool, bytes);
}

/* The words this start adds to the kernel's command line, as a table. */
static void moonwater_boot_words(efi_file_protocol_t *volume, long tries,
				 int chained)
{
	efi_guid_t guid = LINUX_EFI_MOONWATER_BOOT_GUID;
	struct linux_efi_moonwater_boot *table = NULL;
	unsigned long room = COMMAND_LINE_SIZE;
	unsigned long at = 0, length, k;
	char digits[8];

	if (efi_bs_call(allocate_pool, EFI_ACPI_RECLAIM_MEMORY,
			sizeof(*table) + room, (void **)&table) != EFI_SUCCESS)
		return;

#define MOONWATER_BOOT_PUT(text)					\
	for (k = 0; (text)[k] && at + 1 < room; k++)			\
		table->words[at++] = (text)[k]

	length = moonwater_boot_digits((unsigned long)tries, digits);
	digits[length] = 0;
	MOONWATER_BOOT_PUT(chained ? "moonwater.previous=" : "moonwater.tries=");
	MOONWATER_BOOT_PUT(digits);
	if (!chained && tries >= MOONWATER_BOOT_PREVIOUS) {
		MOONWATER_BOOT_PUT(" moonwater.safe=");
		MOONWATER_BOOT_PUT(digits);
		MOONWATER_BOOT_PUT(" nomodeset");
		if (tries >= MOONWATER_BOOT_LOUD)
			MOONWATER_BOOT_PUT(" initcall_debug ignore_loglevel");
		if (at + 1 < room) {
			unsigned long given;

			table->words[at++] = ' ';
			given = moonwater_named_read(volume, moonwater_boot_safe,
						     (u8 *)table->words + at,
						     room - at - 1);
			/* A file too long for the line is left out whole. */
			if (given >= room - at - 1)
				given = 0;
			for (k = 0; k < given; k++)
				if (table->words[at + k] < ' ' || table->words[at + k] > '~')
					table->words[at + k] = ' ';
			at += given;
		}
	}
#undef MOONWATER_BOOT_PUT
	table->words[at++] = 0;
	table->tries = (u32)tries;
	table->size = (u32)at;

	if (efi_bs_call(install_configuration_table, &guid, table) != EFI_SUCCESS)
		efi_bs_call(free_pool, table);
}

void efi_moonwater_boot(efi_handle_t handle)
{
	efi_loaded_image_t *image = NULL;
	efi_file_protocol_t *volume;
	long tries, chained;

	if (!efi_is_native())
		return;

	volume = moonwater_volume(handle, &image);
	if (!volume)
		return;

	/* A parent counted this start, and chose this image for it. */
	chained = moonwater_boot_chained(image);
	if (chained >= 0) {
		moonwater_boot_words(volume, chained, 1);
		efi_call_proto(volume, close);
		return;
	}

	tries = moonwater_boot_count(volume);
	if (tries < 0) {
		efi_call_proto(volume, close);
		return;
	}

	if (tries >= MOONWATER_BOOT_PREVIOUS && tries < MOONWATER_BOOT_SAFE)
		moonwater_boot_previous(handle, image, volume, (unsigned long)tries);
	if (tries >= MOONWATER_BOOT_PREVIOUS)
		efi_info("Moonwater: %ld starts did not finish; starting safe\n", tries);
	moonwater_boot_words(volume, tries, 0);
	efi_call_proto(volume, close);
}
