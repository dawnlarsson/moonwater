#ifndef MOONWATER_SH_HOST_WALLPAPER_PICK_H
#define MOONWATER_SH_HOST_WALLPAPER_PICK_H

/*
        A wallpaper's picture as the command takes it (setting.c's canvas wallpaper choose, which the wallpaper editor's folder card runs,
        and canvas wallpaper picture FILE): what the picker answered, and whether a file may be read as a picture at all. Nothing here
        reads a file, so setting.c and test/wallpaper_pick.c (any C compiler, on any machine) judge by the same rules.

        The picker is Files in pick mode, the one every program has (files -pick open): what the person picks it writes to its standard
        output, each path ended by a NUL, and it ends; Cancel, or its window shut, writes nothing. Its answer is the first path, and only
        when it is whole: absolute, and ended by its NUL. Nothing written, or a path Files was ended in the middle of writing, is nothing
        picked, and nothing changes. The answer is all that is taken: no path is typed for it, or read from anywhere else. A file the
        answer names that is refused (below) changes nothing either, and Files is asked again in that file's folder, until a picture is
        taken or nothing is picked.

        A file's kind is judged before a byte of it is read, by its name with a link followed (as the open follows it: a link to a picture
        is that picture, and no rule of links is added here), and again of what opened: a regular file both times. A folder is refused, and
        a device, a pipe or a socket is never opened: opening some devices does something, and a pipe waits for a writer. Then its bytes,
        of which the command reads at most LOCALE_WALLPAPER_MOST, are a PNG or a JPEG the kit decodes (ui.c's ui_image_kind and
        ui_image_decode_at), as the wallpaper's own load decodes them.
*/

enum
{
        WALLPAPER_PICK_FILE = 0, // a regular file: its bytes are read and decoded
        WALLPAPER_PICK_FOLDER,   // a folder
        WALLPAPER_PICK_DEVICE,   // a device, of characters or of blocks
        WALLPAPER_PICK_SPECIAL,  // a pipe, a socket, or anything else that is no file
};

// A file of mode (its st_mode: the same bits on Linux and on macOS) as a wallpaper's picture takes it.
static inline unsigned int wallpaper_pick_kind(unsigned int mode)
{
        unsigned int format = mode & 0170000u;

        if (format == 0100000u)
                return WALLPAPER_PICK_FILE;
        if (format == 0040000u)
                return WALLPAPER_PICK_FOLDER;
        if (format == 0020000u || format == 0060000u)
                return WALLPAPER_PICK_DEVICE;
        return WALLPAPER_PICK_SPECIAL;
}

// The picker's words into words (seven of room, ended by a null): PICKER -pick open, -title TITLE where there is a title, and the folder
// Files opens in where there is one (the folder of a pick that was refused, so the person picks again where they were; absolute). TITLE
// is what Files says it is asked for and only that: a path given as TITLE is shown, and picks nothing. Answers how many words there are.
static inline unsigned int wallpaper_pick_words(const char *words[7], const char *picker, const char *title, const char *folder)
{
        unsigned int count = 0;

        words[count++] = picker, words[count++] = "-pick", words[count++] = "open";
        if (title && title[0])
                words[count++] = "-title", words[count++] = title;
        if (folder && folder[0] == '/')
                words[count++] = folder;
        words[count] = 0;
        return count;
}

// The folder of a path the picker answered, length bytes of it: how many bytes of it the folder is (1 for the root's own files), or 0
// for a path with no folder (one that is not absolute).
static inline unsigned long wallpaper_pick_folder(const char *path, unsigned long length)
{
        unsigned long last = length;

        if (!path || !length || path[0] != '/')
                return 0;
        while (last > 0 && path[last - 1] != '/')
                last--;
        return last > 1 ? last - 1 : 1;
}

// The picker's answer, used bytes of what it wrote: the length of its first path when it is whole (absolute, and said[length] its NUL),
// else 0: nothing written, a path cut short, or one that is not absolute.
static inline unsigned long wallpaper_pick_answer(const char *said, unsigned long used)
{
        unsigned long length = 0;

        if (!said || !used || said[0] != '/')
                return 0;
        while (length < used && said[length])
                length++;
        return length < used ? length : 0;
}

#endif // MOONWATER_SH_HOST_WALLPAPER_PICK_H
