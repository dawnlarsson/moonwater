/*
        The window rules (comp-manage): one authority for what a window is doing, and for what each of its clients is told of it.

        The compositor's own state is the truth: compositor.fullscreen, the row's WINDOW_MINIMIZED, compositor.focus, its Space
        (row_space and the Space shown on its screen), and the person's choice that a window stays out of fullscreen
        (compositor_fullscreen_left, manage.c). Every client-visible state is derived from it, never kept beside it as a second truth:
        an X window's _NET_WM_STATE and WM_STATE (compositor_xwm_sync), a Wayland window's xdg_toplevel configure (compositor_row_facts
        through the shim's facts), and the pointer held by a zwp_pointer_constraints lock or confinement (wr_may_hold).

        A change asked of a window, by the person or by its own client, is an event (WR_EV_*) from an asker (WR_BY_*). The table below
        (wr_rules) says, by the facts the compositor has of the window now (WR_*), whether it is taken, refused or already so, and what
        it sets and clears; the first row that matches is the rule. compositor_window_event (manage.c) is the one routine that reads it:
        it applies the verdict through the compositor's own steps (compositor_fullscreen_on/off, compositor_minimize_row,
        compositor_reveal), records the cause, and wakes the row, so its clients are told the result through their outboxes (the xdg
        configure of wayland_row_wake, and the X window manager's pass, which tells the X window what the compositor has). An ask never
        touches the window's picture: what is shown is the steps' to settle (an ask that settled it cost a fullscreen game a copy of its
        frame at each of Wine's asks around a Scene step).

        The pattern this replaces, the told copy kept as a truth: the X window manager kept each window's fullscreen in its own state word
        and, when it found the compositor's different, inferred the cause. Any fullscreen lost on the compositor's side was taken for the
        person's F11 (left_fullscreen), and the window's own asks to be fullscreen again were refused for good. A minimise (a late
        WM_CHANGE_STATE from Wine) took fullscreen away on the compositor's side and was read as the person's choice: the Skyrim drop. The
        cause is now recorded where the change is made, and the X side reads it.

        This file is freestanding (no library, no compositor state): the compositor includes it (manage.c), and so does the fuzzer
        (test/window_rules.c), which runs random events against these rules and checks the invariants after each.
*/
#ifndef MOONWATER_CANVAS_COMPOSITOR_WINDOW_RULES_H
#define MOONWATER_CANVAS_COMPOSITOR_WINDOW_RULES_H

// Who asks.
enum
{
        WR_BY_PERSON = 0,  // a key, a press on a tab or a Scene card, a chord: the person's own hand
        WR_BY_X11 = 1,     // the window's own X client: _NET_WM_STATE, WM_CHANGE_STATE, _NET_ACTIVE_WINDOW source 1, a ConfigureRequest
        WR_BY_WAYLAND = 2, // the window's own Wayland client: xdg_toplevel set_fullscreen, unset_fullscreen, set_minimized, activation
        WR_BY_MAP = 3,     // the state a window maps with: an X window's _NET_WM_STATE as it is adopted, an override that covers a screen
        WR_BY_PAGER = 4,   // an X pager's ask (_NET_ACTIVE_WINDOW source 2: a taskbar, Steam's overlay; SDL2 and the Source engine send it too)
        WR_BYS = 5
};
// A rule's askers, as a mask of them.
#define WR_ASK(by) (1u << (by))
#define WR_ANY (WR_ASK(WR_BY_PERSON) | WR_ASK(WR_BY_X11) | WR_ASK(WR_BY_WAYLAND) | WR_ASK(WR_BY_MAP) | WR_ASK(WR_BY_PAGER))
#define WR_CLIENTS (WR_ASK(WR_BY_X11) | WR_ASK(WR_BY_WAYLAND))
#define WR_XS (WR_ASK(WR_BY_X11) | WR_ASK(WR_BY_PAGER))

// What is asked.
enum
{
        WR_EV_FULLSCREEN_ON = 0,
        WR_EV_FULLSCREEN_OFF = 1,
        WR_EV_MINIMIZE = 2,
        WR_EV_REVEAL = 3, // shown, raised and given the keys (compositor_reveal), its Space brought to its screen
        WR_EV_HIDE = 4,   // a client's ask that the pointer over the window be hidden (wl_pointer.set_cursor with no surface)
        WR_EVENTS = 5
};

// The facts a rule reads: what the compositor has of the window now (compositor_window_facts, manage.c).
enum
{
        WR_SHOWN = 1u << 0,      // compositor.showing: it has shown a picture
        WR_ACTIVE = 1u << 1,     // its Space is the one shown on its screen (compositor_space_row_active)
        WR_FULLSCREEN = 1u << 2, // compositor.fullscreen
        WR_MINIMIZED = 1u << 3,  // WINDOW_MINIMIZED
        WR_FOCUSED = 1u << 4,    // compositor.focus is this row
        WR_LEFT = 1u << 5,       // the person took it out of fullscreen: an X window's own asks to go back are refused till the person does
        WR_TABLESS = 1u << 6,    // a part of another window (WINDOW_NO_TAB): no tab, no minimise
        WR_KIN_KEYS = 1u << 7,   // another window of its own program has the keys (an X window's owner or resource base: xwm.c says)
        WR_OTHER_KEYS = 1u << 8, // a window of another program has the keys and is shown (xwm.c says)
        // The facts of a hide (compositor_wl_hide_taken, wayland_host.c), where WR_FOCUSED is the window's popup root having the keys:
        WR_FREED = 1u << 9,      // the person's Super has the pointer (wr_freed)
        WR_FOREIGN = 1u << 10    // another window of its client holds a pointer constraint: for Xwayland, an X client's pointer grab
};

enum
{
        WR_TAKE = 0,    // done, and its clients told the result
        WR_REFUSE = 1,  // not done: the asker is told the state as it is
        WR_ALREADY = 2  // so already: the asker is told the state as it is
};

struct wr_rule
{
        unsigned char event, by;    // by: a mask of the askers the row is for (WR_ASK, WR_ANY, WR_CLIENTS, WR_XS)
        unsigned short need, never; // the facts that must all be set, and those that must all be clear
        unsigned char verdict;
        unsigned short set, clear;  // what a TAKE makes so (WR_FULLSCREEN, WR_MINIMIZED, WR_LEFT, WR_FOCUSED, WR_ACTIVE)
        const char *why;
};

/*
        THE TABLE. Read top to bottom within an event; the first row whose asker, need and never match is the rule. Each event ends with
        a row that matches every asker, so every ask has a verdict. Where a row stands for code that was there before, its commit or
        function is named. The person's F11 outweighs an X window's own ask to go back to fullscreen and not a Wayland window's, as the
        code before had it (only the X window manager kept left_fullscreen): written down here so it is one decision, not two places' habits.
*/
static const struct wr_rule wr_rules[] = {
        // ---- fullscreen on
        {WR_EV_FULLSCREEN_ON, WR_ANY, 0, WR_SHOWN, WR_REFUSE, 0, 0, "no picture yet: there is no window to make fullscreen (compositor_row_mode)"},
        {WR_EV_FULLSCREEN_ON, WR_ANY, WR_FULLSCREEN, 0, WR_ALREADY, 0, 0, "fullscreen already"},
        {WR_EV_FULLSCREEN_ON, WR_CLIENTS, 0, WR_ACTIVE, WR_REFUSE, 0, 0,
         "its Space is not shown: a window on a Scene the person left does not take the screen back (d0f02987a, compositor_wl_row_do)"},
        {WR_EV_FULLSCREEN_ON, WR_ASK(WR_BY_X11) | WR_ASK(WR_BY_MAP), WR_LEFT, 0, WR_REFUSE, 0, 0,
         "the person took it out of fullscreen: the window's own ask is refused till the person puts it back (c942ed3af)"},
        {WR_EV_FULLSCREEN_ON, WR_ANY, 0, 0, WR_TAKE, WR_FULLSCREEN, WR_LEFT, "made fullscreen in a Fullscreen Space of its own"},
        // ---- fullscreen off
        {WR_EV_FULLSCREEN_OFF, WR_ANY, 0, WR_SHOWN, WR_REFUSE, 0, 0, "no picture yet"},
        {WR_EV_FULLSCREEN_OFF, WR_ANY, 0, WR_FULLSCREEN, WR_ALREADY, 0, 0, "not fullscreen"},
        {WR_EV_FULLSCREEN_OFF, WR_CLIENTS, 0, WR_ACTIVE, WR_REFUSE, 0, 0,
         "its Space is not shown: a game that leaves fullscreen as it loses the keys stays in its Space (d0f02987a)"},
        {WR_EV_FULLSCREEN_OFF, WR_ASK(WR_BY_PERSON), 0, 0, WR_TAKE, WR_LEFT, WR_FULLSCREEN, "the person's F11: kept against the window's own asks"},
        {WR_EV_FULLSCREEN_OFF, WR_ANY, 0, 0, WR_TAKE, 0, WR_FULLSCREEN, "the window's own leave: not the person's choice, nothing kept against it"},
        // ---- minimise: a fullscreen window keeps fullscreen and its Space, and its Scene is shown (a13134d70)
        {WR_EV_MINIMIZE, WR_ANY, 0, WR_SHOWN, WR_REFUSE, 0, 0, "no picture yet"},
        {WR_EV_MINIMIZE, WR_ANY, WR_MINIMIZED, 0, WR_ALREADY, 0, 0, "put away already"},
        {WR_EV_MINIMIZE, WR_ANY, 0, WR_ACTIVE, WR_REFUSE, 0, 0, "not on the screen: its Space is not shown (compositor_minimize_row)"},
        {WR_EV_MINIMIZE, WR_ANY, WR_TABLESS, 0, WR_REFUSE, 0, 0, "a part of another window has no tab to come back by"},
        {WR_EV_MINIMIZE, WR_ANY, 0, 0, WR_TAKE, WR_MINIMIZED, WR_FOCUSED, "put away; fullscreen and its Space kept"},
        // ---- reveal (compositor_reveal; an X window's own asks as compositor_xwm_may_show judged them, 137f4dabc)
        {WR_EV_REVEAL, WR_ANY, 0, WR_SHOWN, WR_REFUSE, 0, 0, "no picture yet"},
        {WR_EV_REVEAL, WR_ASK(WR_BY_PERSON), 0, 0, WR_TAKE, WR_FOCUSED | WR_ACTIVE, WR_MINIMIZED, "the person's: its Space brought to its screen"},
        {WR_EV_REVEAL, WR_ASK(WR_BY_MAP), 0, WR_ACTIVE, WR_REFUSE, 0, 0, "mapped on a Space not shown: it waits there"},
        {WR_EV_REVEAL, WR_ASK(WR_BY_MAP), 0, 0, WR_TAKE, WR_FOCUSED | WR_ACTIVE, WR_MINIMIZED, "a window that maps fullscreen is shown with the keys"},
        {WR_EV_REVEAL, WR_ASK(WR_BY_WAYLAND), 0, WR_ACTIVE, WR_REFUSE, 0, 0, "its Space is not shown (compositor_wl_row_do)"},
        {WR_EV_REVEAL, WR_ASK(WR_BY_WAYLAND), 0, 0, WR_TAKE, WR_FOCUSED | WR_ACTIVE, WR_MINIMIZED, "an activation on the Space shown"},
        {WR_EV_REVEAL, WR_XS, WR_FOCUSED, 0, WR_TAKE, WR_FOCUSED | WR_ACTIVE, WR_MINIMIZED, "it has the keys: its own ask is taken"},
        {WR_EV_REVEAL, WR_XS, WR_KIN_KEYS, 0, WR_TAKE, WR_FOCUSED | WR_ACTIVE, WR_MINIMIZED, "another window of its own program has the keys"},
        {WR_EV_REVEAL, WR_XS, 0, WR_ACTIVE, WR_REFUSE, 0, 0,
         "its Space is not shown: a game on a Scene the person left does not yank the Scene back, a pager's ask or not"},
        {WR_EV_REVEAL, WR_ASK(WR_BY_PAGER), 0, 0, WR_TAKE, WR_FOCUSED | WR_ACTIVE, WR_MINIMIZED, "a pager's ask on the Space shown"},
        {WR_EV_REVEAL, WR_ASK(WR_BY_X11), WR_OTHER_KEYS, 0, WR_REFUSE, 0, 0, "another program has the keys: the person chose it"},
        {WR_EV_REVEAL, WR_ANY, 0, 0, WR_TAKE, WR_FOCUSED | WR_ACTIVE, WR_MINIMIZED, "nothing else has the keys"},
        /*
                ---- a hidden pointer, the forcing rule: the pointer over a window is the arrow, and a client's ask to hide it is refused,
                whichever client made it, unless the window (or the window it is a popup over) has the keys, the person's Super has not
                freed the pointer, and, over an X window, the hide is the window's own. Xwayland is one client for every X window: while an
                X client holds a pointer grab, the X server shows the grab window's cursor over every X window the pointer is in, and Wine
                grabs the pointer to clip it (ClipCursor, its fullscreen clip), Xwayland asking the shim to confine it to the grab window.
                So while another X window holds a pointer constraint, taken or waiting, a hidden cursor asked for this one is that grab's
                (Skyrim's, over Steam's window once Steam has the keys, till Wine lets go at its FocusOut), and the arrow is drawn.
        */
        {WR_EV_HIDE, WR_ANY, 0, WR_FOCUSED, WR_REFUSE, 0, 0, "not the window with the keys: the arrow, whoever asked (7c28dff8b)"},
        {WR_EV_HIDE, WR_ANY, WR_FREED, 0, WR_REFUSE, 0, 0, "the person's Super has the pointer: the arrow (06a7650ab)"},
        {WR_EV_HIDE, WR_ASK(WR_BY_X11), WR_FOREIGN, 0, WR_REFUSE, 0, 0,
         "another X window holds the pointer: the X server shows its grab's cursor here, not this window's own: the arrow"},
        {WR_EV_HIDE, WR_ANY, 0, 0, WR_TAKE, 0, 0, "the window with the keys hides its own pointer"},
};

#define WR_RULES (sizeof wr_rules / sizeof wr_rules[0])

// The rule for an ask: the first row of the table that matches. Never null for an event and an asker in range (each event ends with a row for anything).
static inline const struct wr_rule *wr_decide(unsigned int event, unsigned int by, unsigned int facts)
{
        for (unsigned long at = 0; at < WR_RULES; at++)
        {
                const struct wr_rule *r = &wr_rules[at];

                if (r->event == event && by < WR_BYS && (r->by & WR_ASK(by)) && (facts & r->need) == r->need && !(facts & r->never))
                        return r;
        }
        return 0;
}

// The facts after a verdict: what the rule makes so.
static inline unsigned int wr_after(const struct wr_rule *r, unsigned int facts)
{
        return r && r->verdict == WR_TAKE ? (facts | r->set) & ~(unsigned int)r->clear : facts;
}

/*
        What a window's clients are told of it, derived from the facts and nothing else: the X window's _NET_WM_STATE_FULLSCREEN, its
        _NET_WM_STATE_HIDDEN and WM_STATE Iconic, its _NET_WM_STATE_FOCUSED; the xdg_toplevel's fullscreen, suspended and activated
        states (compositor_wl_row_facts). Hidden is put away, or of a Space that is not shown.
*/
struct wr_told
{
        unsigned char fullscreen, hidden, focused;
};

static inline struct wr_told wr_tell(unsigned int facts)
{
        struct wr_told t;

        t.fullscreen = (facts & WR_FULLSCREEN) != 0;
        t.hidden = (facts & WR_MINIMIZED) != 0 || !(facts & WR_ACTIVE);
        t.focused = (facts & WR_FOCUSED) != 0;
        return t;
}

/*
        The pointer held: which window may hold it (a zwp_pointer_constraints lock or confinement, the shim's choice among its clients'
        constraints). Only the window the pointer is over for the clients (compositor_wl_pointer_row), when it is on the screen, nothing of
        the compositor's own is over it (the Scenes, the wallpaper's editor, the band's menu, the globe held: compositor_pointer_taken), no
        overlay of the game's has the pointer (Steam's: compositor_input_override_query 2), and it has the keys: it is the window that has
        them, or a popup over it (its popup root is the root of the window the keys go to). The shim's own rule (wayland_constraints_update)
        took a popup's client having the keys for the popup having them; Xwayland is one client for every X window, so an X window that is a
        popup to the shim (an unmanaged Wine window, or an override promoted to a fullscreen toplevel by the X window manager, whose shim
        surface keeps the popup mark it was adopted with) kept the pointer locked after the person gave the keys to another X window
        (Steam, another game): the pointer stayed hidden and still, its counts going to the game. The compositor lets go of any window this
        says no to (wayland_unhold_row, compositor_wl_hold_judge in wayland_host.c, once a turn from compositor_wl_wake).
*/
struct wr_hold
{
        int row;          // the window the pointer is over for the clients, -1 none
        int row_root;     // its popup root: the row itself for a toplevel
        int keys_root;    // the popup root of the window the keys go to (compositor_wl_key_row), -1 none
        unsigned char visible, ui_over, override;
        unsigned char freed;  // the person's Super has the pointer (wr_freed)
        unsigned char inside; // the pointer is in the window's picture, on its screen
};

/*
        A hold is the window's and its screen's: only while the pointer is in its picture. The window that held the pointer was the
        pointer's window for the clients wherever the pointer went (compositor_wl_pointer_row's shortcut for a locked row), so a pen, a
        finger, a cursor hint or a button held across to the other screen left the lock on, and the pointer hidden over Steam there.
*/
static inline int wr_may_hold(const struct wr_hold *h)
{
        return h->row >= 0 && h->visible && h->inside && !h->ui_over && !h->override && !h->freed && h->keys_root >= 0 &&
               h->row_root == h->keys_root;
}

/*
        A client's hidden cursor is drawn only over the window with the keys (or a popup over it), not while the person's Super has freed
        the pointer, and over an X window only while no other X window holds the pointer (the WR_EV_HIDE rows of the table, by the facts
        WR_FOCUSED, WR_FREED and WR_FOREIGN). Over any other window, and so on any other screen, the arrow is drawn: a child's pointer
        state never reaches a parent's window or another screen's. Xwayland is one client for every X window, and while Wine holds an X
        pointer grab the X server shows the grab window's cursor over every X window the pointer is in: Skyrim's hidden cursor was asked
        for Steam's window on the other screen, and the pointer disappeared there, with the keys on Skyrim (7c28dff8b drew the arrow
        then) or on Steam (now the arrow too: Skyrim's grab is a constraint the shim keeps for Skyrim's window). by is WR_BY_X11 for an X
        window's ask, WR_BY_WAYLAND for a Wayland window's.
*/
static inline int wr_may_hide(unsigned int by, unsigned int facts)
{
        const struct wr_rule *r = wr_decide(WR_EV_HIDE, by, facts);

        return r && r->verdict == WR_TAKE;
}

/*
        THE PERSON'S SUPER, a fixed event of the pointer's rules: the logo key alone, pressed and let go of, always frees the pointer. No
        window holds it (wr_may_hold) and no client's hidden cursor is shown (compositor_asked_shape): the person sees the pointer and can
        move it, whatever the game asked and whatever it inhibits (the tap is read before a shortcuts inhibitor is asked, compositor_key).
        It is the game's again, and the game's own lock or confinement is taken back by the shim, when the person:

            presses a window (compositor_button_deliver)                       WR_FREE_PRESS
            presses Super again                                                WR_FREE_SUPER
            gives the keys to another client's window (Alt-Tab, a tab)         WR_FREE_KEYS, keys to a client window not the one they were on
            gives the keys back to the window that had them (the launcher      WR_FREE_KEYS, keys home again after they were away
            Super opened is put away, Escape, a click on the desktop)

        The keys on one of Canvas's own windows (the launcher, the band's menus) or on none keep it freed: that is where the person went.
        Before, Super only opened the launcher: a game's lock was let go of only when the launcher took the keys, its hidden cursor stayed
        hidden over the game, and with the launcher off Super did nothing for the pointer at all.
*/
enum { WR_FREE_SUPER = 0, WR_FREE_PRESS = 1, WR_FREE_KEYS = 2 };

struct wr_free
{
        unsigned char on, away; // freed; the keys have been elsewhere since the Super
        int keys;               // the client's window the keys were on at the Super, -1 none
};

static inline int wr_freed(const struct wr_free *f)
{
        return f->on != 0;
}

// An event of the pointer's rules: the person's Super (keys: where they are now), a press on a window, or the keys of this turn.
static inline void wr_free_event(struct wr_free *f, unsigned int event, int keys)
{
        if (event == WR_FREE_SUPER)
                f->on = !f->on, f->away = 0, f->keys = keys;
        else if (event == WR_FREE_PRESS)
                f->on = 0;
        else if (f->on && keys != f->keys)
                keys >= 0 ? (void)(f->on = 0) : (void)(f->away = 1);
        else if (f->on && f->away)
                f->on = 0;
}

#endif
