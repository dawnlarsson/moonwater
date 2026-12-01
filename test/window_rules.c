/*
        The window rules' invariant fuzzer: random sequences of the person's and the clients' events run against a model of the
        compositor's windows, its Spaces and Scenes, its focus, the Wayland shim's seat and pointer constraints, and the X window
        manager's told state; after every event (and the turn's end that tells the clients) the invariants are checked.

        The model is the compositor's steps as manage.c has them (each names its function), driven either by the authority,
        src/canvas/compositor/window_rules.h (its table, wr_decide, wr_tell, wr_may_hold, used as compositor_window_event uses them), or,
        built with -DWINDOW_RULES_BEFORE, by the rules the tree had before it, transcribed:

            -DWINDOW_RULES_BEFORE=1   the tree at a13134d70: the X window manager infers the cause of a fullscreen lost on the
                                      compositor's side (compositor_xwm_sync, xwm.c:1702-1708), the X window's state is set before the
                                      compositor decides (compositor_xwm_fullscreen, xwm.c:1644-1657), and the shim keeps a popup's lock
                                      while the popup's client has the keys (wayland_constraints_update, wayland.c:5733-5736)
            -DWINDOW_RULES_BEFORE=2   and the minimise of dbf6de3bc, which took a fullscreen window out of fullscreen (the Skyrim drop)

        or, built with -DWINDOW_RULES_LANDED=1, by the authority as it landed (f40ad1afe, f494815c0), with what was wrong in it:
            the routine settled the window's picture at every ask, taken or not (compositor_window_event, manage.c), a copy of a
            fullscreen game's whole frame at each of Wine's asks around a Scene step; the person's Super only opened the launcher
            (compositor_logo_act, input.c), so a game's lock stayed with the launcher off and its hidden cursor stayed hidden;
            the hold and the hidden cursor were not the window's and its screen's: a locked row stayed the pointer's window wherever
            the pointer went (compositor_wl_pointer_row), and a client's hidden cursor was drawn over any window it was asked for

        or, built with -DWINDOW_RULES_BEFORE_FORCING=1, by the tree at 7c28dff8b, before the forcing rule: a hidden cursor asked for the
            window with the keys was drawn, so with Steam given the keys while Wine still held Skyrim's pointer grab, the X server's
            grab cursor (Skyrim's, hidden) was drawn over Steam

        The screens are the windows' places: Steam "on the other screen" is a window the game does not cover, the pointer over it.

        The windows: row 0 a Proton game (an X window; opened either managed, or unmanaged: an override the shim marks a popup, a popup
        of Steam's or alone, which the X window manager promotes to a fullscreen toplevel when it covers the screen), row 1 Steam (an X
        window), row 2 a Wayland game, row 3 a menu of Steam's (an X popup). One screen, two Scenes, a Fullscreen Space per window.

        The invariants (a failure prints the shortest sequence found for it):
            I1 fullscreen owns its Space   a fullscreen window is in a Fullscreen Space of its own, and the screen shows it when it is shown
            I2 put away is not shown        the Space shown is never a Fullscreen Space whose window is put away; no put-away window has the keys
            I3 X told the truth             an X window's _NET_WM_STATE_FULLSCREEN is the compositor's fullscreen, once it has a picture
            I4 Wayland told the truth       an xdg_toplevel's configure says fullscreen exactly when the compositor has it fullscreen
            I5 the pointer's holder         a held pointer (lock or confinement) is the one window the pointer is in, on the screen, with
                                            the keys (itself or a popup over the window that has them), nothing of the compositor's over it
            I6 one constraint active        at most one constraint is active, and it is the holder's
            I7 refused only by the person   an X window refused fullscreen on its own ask (left_fullscreen) was taken out by the person
            I8 never refused for good       a game the person brings back and that asks to be fullscreen is fullscreen, unless the person
                                            took it out (the probe: its tab, then its ask)
            I9 the table is what happens    (the authority only) what the routine did is what the rule says it makes so
            I10 no hold flaps               a window is never told locked (or confined) and let go of in one turn
            I11 an ask keeps the picture    an ask that changes nothing never settles the window's picture (a copy of its frame, and the
                                            window no longer shown straight from its buffer); the steps settle what they change
            I12 Super shows the pointer     after the person's Super, till they press a window, press Super again or give the keys to a
                                            client's window or back (wr_free_event, the spec's own oracle), the pointer is drawn and held by none
            I13 a hide is the window's      a client's hidden cursor is drawn only over the window with the keys (or a popup over it), and
                                            only when it is that window's own: never over another window, another screen's Steam, and never
                                            an X grab's over the window with the keys (Steam given the keys, Skyrim's grab still on)

        Build and run (any C compiler with a C library; on the Mac, Homebrew's clang):
            cc -O1 -Wall -Wextra -fsanitize=address,undefined test/window_rules.c -o window_rules && ./window_rules [seconds] [seed]
            cc -O1 -Wall -Wextra -DWINDOW_RULES_BEFORE=1 test/window_rules.c -o window_rules_before && ./window_rules_before 2
        Exit status 0 when every regression row and every invariant held, 1 otherwise.
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/canvas/compositor/window_rules.h"

#ifndef WINDOW_RULES_BEFORE
#define WINDOW_RULES_BEFORE 0
#endif
#ifndef WINDOW_RULES_LANDED
#define WINDOW_RULES_LANDED 0
#endif
#ifndef WINDOW_RULES_BEFORE_FORCING
#define WINDOW_RULES_BEFORE_FORCING 0
#endif

enum { ROWS = 4, GAME = 0, STEAM = 1, WLGAME = 2, MENU = 3 };
enum { SCENE1 = 1, SCENE2 = 2, FS0 = 3, SPACES = FS0 + ROWS }; // a row's Fullscreen Space is FS0 + row
enum { KIND_X = 0, KIND_WL = 1 };
enum { CAUSE_NONE = -1 };

struct world
{
        // the compositor (manage.c)
        unsigned char open[ROWS], shown[ROWS], minimized[ROWS], fullscreen[ROWS], left[ROWS], tabless[ROWS];
        int space[ROWS], ret[ROWS], popup_parent[ROWS], stack[ROWS], stacked, focus, active, last_focus[SPACES];
        unsigned char fs_space[ROWS];
        unsigned char menu, scenes, overlay;
        int pointer_at; // the window the person's hand put the pointer over, -1 the desktop
        // the shim (wayland.c) and the host's copy of its hold (wayland_host.c compositor_wl)
        unsigned char kind[ROWS], shim_popup[ROWS], con_live[ROWS], con_kind[ROWS], con_active[ROWS];
        int pointer_row, keyboard_row, unheld_row, hold_row, hold_mode, host_hold, host_hold_row;
        // the X window manager's word of each X window (xwm.c): what it told, and its left_fullscreen
        unsigned char x_fs[ROWS], x_left[ROWS], x_hidden[ROWS], x_override[ROWS], x_told[ROWS];
        // the Wayland window's last configure
        unsigned char wl_fs[ROWS], wl_hidden[ROWS];
        // the oracle: the person took the window out of fullscreen, and nothing has put it back since
        unsigned char person_left[ROWS];
        int cause; // the asker of the event in progress (compositor_window_event), CAUSE_NONE outside one
        unsigned int table_broken;
        unsigned int taken_now, flapped; // the rows told locked in this wake; a row told locked and let go of in one wake
        unsigned int ask_settles;        // pictures settled (a frame copied, the buffer let go of) by asks that changed nothing
        // The person's Super (input.c compositor_pointer_super) and the launcher it opens (a window of Canvas's: the keys on no client's)
        unsigned char launcher_on, launcher_up, hides[ROWS]; // the launcher's setting, the launcher up, a client's hidden cursor
        unsigned char x_grab[ROWS]; // an X client's pointer grab (Wine's ClipCursor, SetCapture): the X server shows its window's cursor
        struct wr_free freed, want_free; // the compositor's (the authority's own), and the spec's (the oracle, in every build)
};

static unsigned long long rng_state = 88172645463325252ull;
static unsigned int rnd(unsigned int n)
{
        rng_state ^= rng_state << 13, rng_state ^= rng_state >> 7, rng_state ^= rng_state << 17;
        return n ? (unsigned int)(rng_state % n) : 0;
}

/* ---- the compositor's steps (manage.c) ---- */

static int root_of(const struct world *w, int r)
{
        for (int hops = 0; r >= 0 && w->popup_parent[r] >= 0 && hops < ROWS; hops++)
                r = w->popup_parent[r];
        return r;
}

// compositor_space_row_active: a popup answers for its root.
static int row_active(const struct world *w, int r)
{
        r = root_of(w, r);
        return r >= 0 && w->space[r] == w->active;
}

// compositor_visible
static int visible(const struct world *w, int r)
{
        return r >= 0 && w->open[r] && w->shown[r] && !w->minimized[r] && row_active(w, r);
}

static void raise_row(struct world *w, int r)
{
        int at = 0;

        for (int k = 0; k < w->stacked; k++)
                if (w->stack[k] != r)
                        w->stack[at++] = w->stack[k];
        w->stack[at++] = r, w->stacked = at;
}

static void unstack(struct world *w, int r)
{
        int at = 0;

        for (int k = 0; k < w->stacked; k++)
                if (w->stack[k] != r)
                        w->stack[at++] = w->stack[k];
        w->stacked = at;
}

// compositor_focus: a popup never takes the keys.
static void focus_row(struct world *w, int r)
{
        if (r >= 0 && w->popup_parent[r] >= 0)
                return;
        w->focus = r;
}

// compositor_refocus: the topmost window on the screen with a tab.
static void refocus(struct world *w)
{
        int next = -1;

        for (int k = w->stacked; k-- && next < 0;)
                if (visible(w, w->stack[k]) && w->popup_parent[w->stack[k]] < 0 && !w->tabless[w->stack[k]])
                        next = w->stack[k];
        focus_row(w, next);
}

static int scene_of(const struct world *w, int sid) { return sid >= FS0 ? w->ret[sid - FS0] : sid; }

// compositor_space_activate (one screen: the focus is always on it).
static void activate(struct world *w, int sid)
{
        int next = -1;

        if (sid == w->active || sid <= 0 || (sid >= FS0 && !w->fs_space[sid - FS0]))
                return;
        if (w->focus >= 0 && w->space[root_of(w, w->focus)] == w->active)
                w->last_focus[w->active] = w->focus;
        w->active = sid;
        // a13134d70: a fullscreen window put away keeps its Space; the Space shown is the window shown.
        if (WINDOW_RULES_BEFORE != 2 && sid >= FS0 && w->minimized[sid - FS0])
                w->minimized[sid - FS0] = 0;
        if (sid >= FS0 && visible(w, sid - FS0))
                next = sid - FS0;
        else if (w->last_focus[sid] >= 0 && visible(w, w->last_focus[sid]) && w->space[w->last_focus[sid]] == sid)
                next = w->last_focus[sid];
        else
                for (int k = w->stacked; k-- && next < 0;)
                        if (visible(w, w->stack[k]) && w->popup_parent[w->stack[k]] < 0 && !w->tabless[w->stack[k]] && w->space[w->stack[k]] == sid)
                                next = w->stack[k];
        if (next >= 0)
                raise_row(w, next);
        focus_row(w, next);
}

/*
        compositor_space_enter_fullscreen. Before, a window put away that was made fullscreen had its Space shown, which showed it again
        (a13134d70's step in compositor_space_activate): a client's own ask undid the person's minimise. With the authority it is made
        fullscreen in its Space, which is not shown, as a fullscreen window put away is kept; its tab brings it back.
*/
static void enter_fullscreen(struct world *w, int r)
{
        int was_active = row_active(w, r) && (WINDOW_RULES_BEFORE || !w->minimized[r]);

        if (!w->fs_space[r])
        {
                w->ret[r] = w->space[r] >= FS0 ? scene_of(w, w->active) : w->space[r];
                w->fs_space[r] = 1, w->space[r] = FS0 + r, w->last_focus[FS0 + r] = -1;
        }
        if (was_active)
                activate(w, FS0 + r);
}

/*
        The cause recorded where fullscreen is lost (compositor_space_exit_fullscreen with the authority): an event's asker, or outside
        any event (the person's hand: a drag, a resize, a tile) the person's, as every such loss was taken before.
*/
static void fullscreen_lost(struct world *w, int r)
{
        if (!WINDOW_RULES_BEFORE)
                w->left[r] = w->cause == CAUSE_NONE || w->cause == WR_BY_PERSON;
}

// compositor_space_exit_fullscreen
static void exit_fullscreen(struct world *w, int r, int closing)
{
        int was_active;

        if (!closing)
                fullscreen_lost(w, r);
        if (!w->fs_space[r])
                return;
        was_active = w->active == FS0 + r;
        w->space[r] = closing ? 0 : w->ret[r], w->fs_space[r] = 0;
        if (was_active)
                activate(w, w->ret[r]);
        if (!closing && was_active && w->shown[r] && !w->minimized[r])
                raise_row(w, r), focus_row(w, r);
}

// compositor_row_mode, fullscreen
static void fullscreen_on(struct world *w, int r)
{
        if (!w->open[r] || !w->shown[r] || w->popup_parent[r] >= 0)
                return;
        w->fullscreen[r] = 1;
        if (!WINDOW_RULES_BEFORE)
                w->left[r] = 0;
        enter_fullscreen(w, r);
        if (WINDOW_RULES_BEFORE ? row_active(w, r) : visible(w, r))
                raise_row(w, r), focus_row(w, r);
}

// compositor_fullscreen_off
static void fullscreen_off(struct world *w, int r)
{
        if (!w->shown[r] || !w->fullscreen[r])
                return;
        w->fullscreen[r] = 0;
        exit_fullscreen(w, r, 0);
}

// compositor_minimize_row
static void minimize(struct world *w, int r)
{
        if (!visible(w, r) || w->tabless[r])
                return;
        w->minimized[r] = 1;
        if (WINDOW_RULES_BEFORE == 2 && w->fullscreen[r])
                fullscreen_off(w, r); // dbf6de3bc
        else if (w->fullscreen[r] && w->space[r] == FS0 + r && w->active == FS0 + r)
                activate(w, w->ret[r]);
        if (r == w->focus)
                refocus(w);
}

// compositor_reveal
static void reveal(struct world *w, int r)
{
        if (!w->open[r] || !w->shown[r])
                return;
        if (!row_active(w, r) && w->space[root_of(w, r)])
                activate(w, w->space[root_of(w, r)]);
        w->minimized[r] = 0;
        raise_row(w, r), focus_row(w, r);
}

// compositor_take_first and compositor_space_assign_new: a window's first picture, on the Scene shown, with the keys (a person's launch).
static void first_picture(struct world *w, int r)
{
        if (!w->open[r] || w->shown[r])
                return;
        w->shown[r] = 1;
        if (w->popup_parent[r] >= 0)
                w->space[r] = 0;
        else if (w->active >= FS0)
        {
                w->space[r] = w->ret[w->active - FS0];
                activate(w, w->space[r]);
        }
        else
                w->space[r] = w->active;
        if (visible(w, r))
                raise_row(w, r), focus_row(w, r);
}

// compositor_leave, and the shim's row released with the surface.
static void close_row(struct world *w, int r)
{
        if (!w->open[r])
                return;
        w->open[r] = w->shown[r] = w->minimized[r] = w->fullscreen[r] = w->left[r] = w->x_grab[r] = w->hides[r] = 0;
        exit_fullscreen(w, r, 1);
        w->space[r] = 0, w->con_live[r] = w->con_active[r] = 0, w->person_left[r] = 0;
        w->x_fs[r] = w->x_left[r] = w->x_hidden[r] = w->x_told[r] = 0, w->wl_fs[r] = w->wl_hidden[r] = 0;
        unstack(w, r);
        if (w->pointer_row == r)
                w->pointer_row = -1;
        if (w->keyboard_row == r)
                w->keyboard_row = -1;
        if (w->focus == r)
                refocus(w);
        if (w->pointer_at == r)
                w->pointer_at = -1;
        for (int c = 0; c < ROWS; c++)
                if (c != r && w->open[c] && w->popup_parent[c] == r)
                        close_row(w, c); // a popup goes with the window it is of
}

// The window the keys go to for the clients (compositor_wl_key_row): none while one of Canvas's own windows (the launcher) has them.
static int keys_of(const struct world *w) { return w->launcher_up ? -1 : w->focus; }

/* ---- the authority: compositor_window_event (manage.c) ---- */

static unsigned int facts_of(const struct world *w, int r, unsigned int extra)
{
        return (w->open[r] && w->shown[r] ? WR_SHOWN : 0) | (row_active(w, r) ? WR_ACTIVE : 0) | (w->fullscreen[r] ? WR_FULLSCREEN : 0) |
               (w->minimized[r] ? WR_MINIMIZED : 0) | (w->focus == r ? WR_FOCUSED : 0) | (w->left[r] ? WR_LEFT : 0) |
               (w->tabless[r] ? WR_TABLESS : 0) | extra;
}

static int window_event(struct world *w, int r, unsigned int event, unsigned int by, unsigned int extra)
{
        unsigned int before = facts_of(w, r, extra), after, want;
        const struct wr_rule *rule = wr_decide(event, by, before);
        int was = w->cause;

        if (!rule)
                return w->table_broken++, WR_REFUSE;
        if (rule->verdict == WR_TAKE)
        {
                w->cause = (int)by;
                if (event == WR_EV_FULLSCREEN_ON)
                        fullscreen_on(w, r);
                else if (event == WR_EV_FULLSCREEN_OFF)
                        fullscreen_off(w, r);
                else if (event == WR_EV_MINIMIZE)
                        minimize(w, r);
                else
                        reveal(w, r);
                w->cause = was;
                if (rule->set & WR_LEFT)
                        w->left[r] = 1;
                if (rule->clear & WR_LEFT)
                        w->left[r] = 0;
        }
        /*
                The settle (compositor_window_event): the landed routine settled the row at every ask; now only a Wayland window refused
                fullscreen on a Space not shown, as compositor_wl_row_do did. A settle by an ask that took nothing breaks I11, but that one.
        */
        if (rule->verdict != WR_TAKE && WINDOW_RULES_LANDED &&
            !(by == WR_BY_WAYLAND && (event == WR_EV_FULLSCREEN_ON || event == WR_EV_FULLSCREEN_OFF) && !row_active(w, r)))
                w->ask_settles++;
        // I9: what was done is what the rule says it makes so (fullscreen, put away and the keys).
        after = facts_of(w, r, extra), want = wr_after(rule, before);
        if ((after ^ want) & (WR_FULLSCREEN | WR_MINIMIZED) || ((want & WR_FOCUSED) && !(after & WR_FOCUSED)) ||
            ((rule->clear & WR_FOCUSED) && (after & WR_FOCUSED)))
                w->table_broken++;
        return rule->verdict;
}

/* ---- the X window manager (xwm.c) ---- */

// Whether the X window manager syncs the window: a window with a row that is not an X popup (compositor_xwm_is_popup).
static int x_synced(const struct world *w, int r)
{
        return w->kind[r] == KIND_X && w->open[r] && w->shown[r] && !(w->x_override[r] && !w->x_fs[r] && w->popup_parent[r] >= 0);
}

// compositor_xwm_sync, each pass
static void xwm_sync(struct world *w, int r)
{
        if (!x_synced(w, r))
                return;
        if (WINDOW_RULES_BEFORE)
        {
                // xwm.c:1702-1708: any fullscreen lost on the compositor's side is the person's F11.
                if (w->x_fs[r] != w->fullscreen[r])
                        w->x_left[r] = !w->fullscreen[r], w->x_fs[r] = w->fullscreen[r];
        }
        else
        {
                // The window's own state as it maps is its ask (WR_BY_MAP), once; then it is told what the compositor has.
                if (!w->x_told[r] && w->x_fs[r] && !w->fullscreen[r])
                        window_event(w, r, WR_EV_FULLSCREEN_ON, WR_BY_MAP, 0);
                w->x_told[r] = 1;
                w->x_fs[r] = w->fullscreen[r], w->x_left[r] = w->left[r];
        }
        w->x_hidden[r] = wr_tell(facts_of(w, r, 0)).hidden;
}

// compositor_xwm_fullscreen: the window's own _NET_WM_STATE ask (a toplevel's: a popup asks none here, the unmanaged game is promoted).
static void x_ask_fullscreen(struct world *w, int r, int on)
{
        if (!w->open[r] || w->kind[r] != KIND_X || w->popup_parent[r] >= 0 || (w->x_override[r] && !w->x_fs[r]))
                return;
        if (WINDOW_RULES_BEFORE)
        {
                if (on == w->x_fs[r])
                        return;
                if (w->shown[r] && !row_active(w, r))
                        return;
                if (on && w->x_left[r])
                        return;
                w->x_fs[r] = (unsigned char)on;
                if (on)
                        fullscreen_on(w, r);
                else if (w->fullscreen[r])
                        fullscreen_off(w, r);
                return;
        }
        if (on == w->x_fs[r])
                return;
        if (!w->shown[r] || w->popup_parent[r] >= 0)
        {
                w->x_fs[r] = (unsigned char)on; // its own, till it has a window to be: asked as it maps (xwm_sync)
                return;
        }
        window_event(w, r, on ? WR_EV_FULLSCREEN_ON : WR_EV_FULLSCREEN_OFF, WR_BY_X11, 0);
        w->x_fs[r] = w->fullscreen[r];
}

/*
        An X window's row bound (compositor_xwm_resolve) and its first picture taken (compositor_take_first), in either order: the row is
        the shim's from the first commit, the compositor takes the picture at its door, or at once where the X window manager names the
        window's class first (compositor_xwm_app). Before, the state it maps with was the compositor's step at the bind, a step that does
        nothing to a row with no picture yet. With the authority it is asked of the rules (WR_BY_MAP), refused for a row with no picture,
        and asked again at the first pass that has one (xwm_sync).
*/
static void x_resolve(struct world *w, int r)
{
        if (w->kind[r] != KIND_X || !w->x_fs[r] || w->popup_parent[r] >= 0)
                return;
        if (!WINDOW_RULES_BEFORE)
        {
                window_event(w, r, WR_EV_FULLSCREEN_ON, WR_BY_MAP, 0);
                window_event(w, r, WR_EV_REVEAL, WR_BY_MAP, 0);
                return;
        }
        fullscreen_on(w, r);
        if (w->shown[r] && row_active(w, r))
                reveal(w, r);
}

static void x_picture(struct world *w, int r, int taken_first)
{
        if (!w->open[r] || w->shown[r])
                return;
        if (taken_first)
                first_picture(w, r), x_resolve(w, r);
        else
                x_resolve(w, r), first_picture(w, r);
}

// The facts only the X window manager has: another window of the same program has the keys, or another program's does.
static unsigned int x_kin(const struct world *w, int r)
{
        int f = w->focus;

        if (f < 0 || f == r || !w->shown[f])
                return 0;
        return (w->kind[f] == KIND_X && ((r == STEAM || r == MENU) == (f == STEAM || f == MENU))) ? WR_KIN_KEYS : WR_OTHER_KEYS;
}

// compositor_xwm_may_show (xwm.c:1588), before.
static int x_may_show(const struct world *w, int r, int source)
{
        unsigned int kin = x_kin(w, r);

        if (w->focus == r)
                return 1;
        if (!row_active(w, r))
                return (kin & WR_KIN_KEYS) != 0;
        if (source == 2)
                return 1;
        return !(kin & WR_OTHER_KEYS);
}

// WM_CHANGE_STATE Normal, _NET_WM_STATE_HIDDEN removed, _NET_ACTIVE_WINDOW: its own ask to be shown.
static void x_ask_shown(struct world *w, int r, int source)
{
        if (!w->open[r] || !w->shown[r] || w->kind[r] != KIND_X || w->popup_parent[r] >= 0)
                return;
        if (WINDOW_RULES_BEFORE)
        {
                if (x_may_show(w, r, source))
                        reveal(w, r);
                return;
        }
        window_event(w, r, WR_EV_REVEAL, source == 2 ? WR_BY_PAGER : WR_BY_X11, x_kin(w, r));
}

// WM_CHANGE_STATE Iconic (XIconifyWindow), late or not.
static void x_iconify(struct world *w, int r)
{
        if (!w->open[r] || !w->shown[r] || w->kind[r] != KIND_X || w->popup_parent[r] >= 0)
                return;
        if (WINDOW_RULES_BEFORE)
                minimize(w, r);
        else
                window_event(w, r, WR_EV_MINIMIZE, WR_BY_X11, 0);
}

// The unmanaged game grows to cover the screen: the X window manager promotes it to a fullscreen toplevel (xwm.c:3468-3471).
static void x_promote(struct world *w, int r)
{
        if (!w->open[r] || !w->x_override[r] || w->x_fs[r])
                return;
        // compositor_row_promote_toplevel: a popup's Space is its root's, kept as its own.
        if (WINDOW_RULES_BEFORE)
        {
                if (w->x_left[r])
                        return;
                w->x_fs[r] = 1; // xwm_promote_fullscreen, before the compositor's step
                if (!w->space[r])
                        w->space[r] = w->space[root_of(w, r)];
                w->popup_parent[r] = -1, w->tabless[r] = 0;
                fullscreen_on(w, r);
                if (row_active(w, r))
                        raise_row(w, r), focus_row(w, r);
                return;
        }
        if (w->left[r])
                return;
        if (!w->space[r])
                w->space[r] = w->space[root_of(w, r)];
        w->popup_parent[r] = -1, w->tabless[r] = 0;
        if (visible(w, r)) // compositor_row_promote_toplevel: a window put away is not given the keys
                raise_row(w, r), focus_row(w, r);
        if (!w->shown[r])
                w->x_fs[r] = 1; // asked as it maps
        else
                window_event(w, r, WR_EV_FULLSCREEN_ON, WR_BY_MAP, 0), w->x_fs[r] = w->fullscreen[r];
}

/* ---- the Wayland side (wayland_host.c compositor_wl_row_do; the shim's constraints) ---- */

static void wl_ask_fullscreen(struct world *w, int r, int on)
{
        if (!w->open[r] || !w->shown[r] || w->kind[r] != KIND_WL)
                return;
        if (WINDOW_RULES_BEFORE)
        {
                if (row_active(w, r))
                        on ? fullscreen_on(w, r) : fullscreen_off(w, r);
                return;
        }
        window_event(w, r, on ? WR_EV_FULLSCREEN_ON : WR_EV_FULLSCREEN_OFF, WR_BY_WAYLAND, 0);
}

// The client that has the keys is this row's: Xwayland is one client for every X window, a Wayland game its own.
static int client_has_keys(const struct world *w, int r)
{
        int k = w->keyboard_row;

        return k >= 0 && (w->kind[r] == KIND_X ? w->kind[k] == KIND_X : k == r);
}

// wayland_constraints_update (wayland.c:5718) and the host's pointer_hold (compositor_wl_pointer_hold).
static void constraints_update(struct world *w)
{
        int chosen = -1;

        for (int r = 0; r < ROWS && chosen < 0; r++)
                if (w->con_live[r] && w->open[r] && w->shown[r] && r == w->pointer_row && r != w->unheld_row &&
                    (r == w->keyboard_row || (w->shim_popup[r] && client_has_keys(w, r))))
                        chosen = r;
        for (int r = 0; r < ROWS; r++)
        {
                if (r == chosen && !w->con_active[r])
                        w->taken_now |= 1u << r; // told locked (or confined) in this turn's wake
                w->con_active[r] = (unsigned char)(r == chosen);
        }
        if (chosen != w->hold_row || (chosen >= 0 ? w->con_kind[chosen] : 0) != w->hold_mode)
        {
                w->hold_row = chosen, w->hold_mode = chosen >= 0 ? w->con_kind[chosen] : 0;
                w->host_hold = w->hold_mode, w->host_hold_row = w->hold_row;
        }
}

static int ui_over(const struct world *w) { return w->menu || w->scenes; } // compositor_pointer_taken

// compositor_wl_pointer_row
static int pointer_row_of(const struct world *w)
{
        if (ui_over(w))
                return -1;
        if (w->host_hold == 1 && w->host_hold_row >= 0 && visible(w, w->host_hold_row) &&
            (WINDOW_RULES_BEFORE || WINDOW_RULES_LANDED || w->pointer_at == w->host_hold_row))
                return w->host_hold_row;
        return visible(w, w->pointer_at) ? w->pointer_at : -1;
}

/*
        compositor_wl_wake: who the keys and the pointer are on for the clients, the hold let go of where it may not be. Before: the band's
        menu, the Scenes and Steam's overlay let go of the keys' window (wayland_unhold_row) first, then the keys, then the pointer. The
        authority: the keys first (a lock on the window that lost them is let go of there), then the pointer's window, then the one row
        let go of, said once a turn so a lock never flaps: the keys' window under the compositor's own, else the pointer's window when
        wr_may_hold says no.
*/
static void wl_wake(struct world *w)
{
        int keys = keys_of(w), unhold_row, unhold, want;

        unhold_row = keys >= 0 ? keys : w->host_hold_row;
        unhold = unhold_row >= 0 && (ui_over(w) || (keys >= 0 && w->overlay));
        if (WINDOW_RULES_BEFORE && (unhold ? unhold_row : -1) != w->unheld_row)
                w->unheld_row = unhold ? unhold_row : -1, constraints_update(w);
        if (keys != w->keyboard_row)
                w->keyboard_row = keys, constraints_update(w);
        want = pointer_row_of(w);
        // The keys of the turn end a freed pointer (WR_FREE_KEYS): the oracle in every build, the compositor's own with the authority.
        wr_free_event(&w->want_free, WR_FREE_KEYS, keys);
        if (!WINDOW_RULES_BEFORE && !WINDOW_RULES_LANDED)
                wr_free_event(&w->freed, WR_FREE_KEYS, keys);
        if (!WINDOW_RULES_BEFORE)
        {
                struct wr_hold h = {want, root_of(w, want), keys >= 0 ? root_of(w, keys) : -1, (unsigned char)visible(w, want),
                                    (unsigned char)ui_over(w), (unsigned char)(keys >= 0 && w->overlay), (unsigned char)wr_freed(&w->freed),
                                    (unsigned char)(WINDOW_RULES_LANDED || (want >= 0 && w->pointer_at == want))};
                int no = want >= 0 && !wr_may_hold(&h) ? want : unhold ? unhold_row : -1;

                // compositor_wl_hold_judge: off the window let go of first, when the pointer leaves it, so its hold is not taken again.
                if (want != w->pointer_row && w->pointer_row >= 0 && w->unheld_row == w->pointer_row && no != w->pointer_row)
                        w->pointer_row = -1, constraints_update(w);
                if (no != w->unheld_row)
                        w->unheld_row = no, constraints_update(w);
        }
        if (want != w->pointer_row)
                w->pointer_row = want, constraints_update(w);
        for (int r = 0; r < ROWS; r++)
                if ((w->taken_now >> r & 1) && !w->con_active[r])
                        w->flapped |= 1u << r;
}

/*
        The cursor drawn (compositor_cursor_move: hidden by the hold, compositor.cursor.hold_hidden, or by the hidden cursor the client of
        the window under the pointer asked for, compositor_asked_shape and compositor.cursor.client_hidden). A client's hidden cursor is
        not shown while the person's Super has freed the pointer (the authority; before, always).
*/
// Whether another X window holds a pointer constraint, taken or waiting (compositor_wl_pointer_grabbed_elsewhere): an X client's grab.
static int grabbed_elsewhere(const struct world *w, int r)
{
        for (int g = 0; w->kind[r] == KIND_X && g < ROWS; g++)
                if (w->open[g] && w->kind[g] == KIND_X && w->con_live[g] && root_of(w, g) != root_of(w, r))
                        return 1;
        return 0;
}

// The hide judged where the cursor is chosen (wl_ext_asked_shape, compositor_wl_hide_taken: the table's WR_EV_HIDE rows).
static int hide_honoured(const struct world *w, int r)
{
        int keys = keys_of(w);
        unsigned int facts = (keys >= 0 && root_of(w, r) == root_of(w, keys) ? (unsigned int)WR_FOCUSED : 0u) |
                             (wr_freed(&w->freed) ? (unsigned int)WR_FREED : 0u) |
                             (!WINDOW_RULES_BEFORE_FORCING && grabbed_elsewhere(w, r) ? (unsigned int)WR_FOREIGN : 0u);

        if (WINDOW_RULES_BEFORE || WINDOW_RULES_LANDED)
                return 1;
        return wr_may_hide(w->kind[r] == KIND_X ? WR_BY_X11 : WR_BY_WAYLAND, facts);
}

// What the client asked the cursor over a row to be: hidden by its own window, or, over an X window, by an X window holding a pointer grab
// with its cursor hidden (the X server shows the grab window's cursor wherever the pointer is: Skyrim's, over Steam's window).
static int asked_hidden(const struct world *w, int r)
{
        if (w->hides[r])
                return 1;
        for (int g = 0; w->kind[r] == KIND_X && g < ROWS; g++)
                if (w->open[g] && w->kind[g] == KIND_X && w->x_grab[g] && w->hides[g])
                        return 1;
        return 0;
}

// The oracle's own hide (I13): the window asked it, or the X grab it comes from is of the window's popup family (Steam's over its menu).
static int own_hide(const struct world *w, int r)
{
        if (w->hides[r])
                return 1;
        for (int g = 0; w->kind[r] == KIND_X && g < ROWS; g++)
                if (w->open[g] && w->kind[g] == KIND_X && w->x_grab[g] && w->hides[g] && root_of(w, g) == root_of(w, r))
                        return 1;
        return 0;
}

static int hide_drawn(const struct world *w)
{
        int over = w->pointer_row;

        return over >= 0 && asked_hidden(w, over) && hide_honoured(w, over);
}

static int cursor_hidden(const struct world *w)
{
        return w->host_hold == 1 || hide_drawn(w);
}

// The turn's end: the X window manager's pass, the seat, the Wayland configures (compositor_wl_wake's flush).
static void turn_end(struct world *w)
{
        for (int r = 0; r < ROWS; r++)
                xwm_sync(w, r);
        wl_wake(w);
        for (int r = 0; r < ROWS; r++)
                if (w->kind[r] == KIND_WL && w->open[r] && w->shown[r])
                {
                        struct wr_told t = wr_tell(facts_of(w, r, 0));

                        w->wl_fs[r] = t.fullscreen, w->wl_hidden[r] = t.hidden;
                }
}

/* ---- the person and the clients: the events ---- */

enum
{
        EV_F11, EV_MINIMIZE, EV_TAB, EV_SCENE, EV_ALT_TAB, EV_MENU, EV_SCENES, EV_POINTER, EV_OVERLAY, EV_DRAG,
        EV_X_FULLSCREEN, EV_X_UNFULLSCREEN, EV_X_ICONIFY, EV_X_NORMAL, EV_X_ACTIVE, EV_X_PAGER, EV_X_PROMOTE,
        EV_WL_FULLSCREEN, EV_WL_UNFULLSCREEN, EV_LOCK, EV_CONFINE, EV_UNLOCK, EV_OPEN, EV_PICTURE, EV_CLOSE,
        EV_SUPER, EV_PRESS, EV_ESCAPE, EV_HIDE, EV_LAUNCHER_SETTING, EV_PEN, EV_X_GRAB, EV_X_CAPTURE, EV_KINDS
};
static const char *const ev_name[EV_KINDS] = {
        "F11", "minimise", "tab", "Scene step", "Alt-Tab", "band menu", "Scenes overview", "pointer to", "Steam overlay", "drag",
        "X fullscreen", "X unfullscreen", "X iconify", "X normal", "X active", "X pager", "X promote",
        "WL fullscreen", "WL unfullscreen", "lock", "confine", "unlock", "open", "first picture", "close",
        "Super", "press", "Escape", "cursor hidden", "launcher setting", "pen to", "X pointer grab", "X capture"};

struct step { unsigned char ev, row, arg; };

static void person_fullscreen_toggle(struct world *w, int r)
{
        int was;

        if (r < 0)
                return;
        was = w->fullscreen[r];
        if (WINDOW_RULES_BEFORE)
                was ? fullscreen_off(w, r) : fullscreen_on(w, r);
        else
                window_event(w, r, was ? WR_EV_FULLSCREEN_OFF : WR_EV_FULLSCREEN_ON, WR_BY_PERSON, 0);
        if (was && !w->fullscreen[r])
                w->person_left[r] = 1;
}

static void person_reveal(struct world *w, int r)
{
        if (WINDOW_RULES_BEFORE)
                reveal(w, r);
        else if (w->open[r])
                window_event(w, r, WR_EV_REVEAL, WR_BY_PERSON, 0);
}

static void open_row(struct world *w, int r, int how)
{
        if (w->open[r])
                return;
        w->open[r] = 1, w->shown[r] = 0, w->popup_parent[r] = -1, w->x_override[r] = w->shim_popup[r] = 0, w->tabless[r] = 0;
        w->x_fs[r] = w->x_left[r] = w->x_told[r] = 0, w->fullscreen[r] = w->left[r] = w->minimized[r] = 0, w->person_left[r] = 0;
        if (r == MENU)
        {
                if (!w->open[STEAM] || !w->shown[STEAM])
                        return (void)(w->open[r] = 0);
                w->x_override[r] = w->shim_popup[r] = 1, w->popup_parent[r] = STEAM, w->tabless[r] = 1;
        }
        else if (r == GAME && how)
        {
                // Unmanaged: an override the shim marks a popup (wayland_row_open), a popup of Steam's when Steam is up, else alone.
                w->x_override[r] = w->shim_popup[r] = 1;
                w->popup_parent[r] = how == 2 && w->open[STEAM] && w->shown[STEAM] ? STEAM : -1;
                w->tabless[r] = w->popup_parent[r] >= 0;
        }
        else if (r == GAME)
                w->x_fs[r] = 1; // a managed game maps with _NET_WM_STATE_FULLSCREEN
        if (r == WLGAME || r == MENU)
                first_picture(w, r);
}

static void apply(struct world *w, const struct step *s)
{
        int r = s->row;

        w->taken_now = 0; // a turn: the event (a client's request is read in the loop's pass) and then the turn's end
        switch (s->ev)
        {
        case EV_F11: person_fullscreen_toggle(w, w->focus); break;
        case EV_MINIMIZE:
                if (w->focus >= 0)
                        WINDOW_RULES_BEFORE ? minimize(w, w->focus) : (void)window_event(w, w->focus, WR_EV_MINIMIZE, WR_BY_PERSON, 0);
                break;
        case EV_TAB:
                if (w->host_hold != 1 && w->open[r] && !w->tabless[r] && w->popup_parent[r] < 0)
                        w->launcher_up = 0, person_reveal(w, r);
                break;
        case EV_SCENE:
        {
                int sid = 1 + (int)(s->arg % (SPACES - 1));

                activate(w, sid);
                break;
        }
        case EV_ALT_TAB:
        {
                int next = -1;

                for (int k = 0; k < w->stacked && next < 0; k++)
                        if (w->stack[k] != w->focus && visible(w, w->stack[k]) && w->popup_parent[w->stack[k]] < 0 && !w->tabless[w->stack[k]])
                                next = w->stack[k];
                if (next >= 0)
                        w->launcher_up = 0, person_reveal(w, next);
                break;
        }
        case EV_MENU: w->menu ^= 1; break;
        case EV_SCENES:
                if (w->scenes && s->arg & 1)
                        activate(w, 1 + (int)(s->arg % (SPACES - 1)));
                w->scenes ^= 1;
                break;
        case EV_POINTER:
                if (w->host_hold != 1)
                        w->pointer_at = s->arg & 1 ? r : -1;
                break;
        case EV_OVERLAY: w->overlay ^= 1; break;
        case EV_DRAG:
                // The person's hand takes a fullscreen window out (compositor_float_for_drag): no event, the person's cause.
                if (w->focus >= 0 && w->fullscreen[w->focus] && w->host_hold != 1)
                        w->person_left[w->focus] = 1, fullscreen_off(w, w->focus);
                break;
        case EV_X_FULLSCREEN: x_ask_fullscreen(w, r, 1); break;
        case EV_X_UNFULLSCREEN: x_ask_fullscreen(w, r, 0); break;
        case EV_X_ICONIFY: x_iconify(w, r); break;
        case EV_X_NORMAL: x_ask_shown(w, r, 1); break;
        case EV_X_ACTIVE: x_ask_shown(w, r, 1); break;
        case EV_X_PAGER: x_ask_shown(w, r, 2); break;
        case EV_X_PROMOTE: x_promote(w, GAME); break;
        case EV_WL_FULLSCREEN: wl_ask_fullscreen(w, WLGAME, 1); break;
        case EV_WL_UNFULLSCREEN: wl_ask_fullscreen(w, WLGAME, 0); break;
        case EV_LOCK:
        case EV_CONFINE:
                if (w->open[r])
                        w->con_live[r] = 1, w->con_kind[r] = s->ev == EV_LOCK ? 1 : 2, constraints_update(w);
                break;
        case EV_UNLOCK:
                // A confining X grab's constraint is Xwayland's till the ungrab (EV_X_GRAB): no unlock of the client's takes it away.
                if (w->con_live[r] && !w->x_grab[r])
                        w->con_live[r] = 0, constraints_update(w);
                break;
        case EV_OPEN: open_row(w, r, s->arg % 3); break;
        case EV_PICTURE: x_picture(w, r, s->arg & 1); break;
        case EV_CLOSE: close_row(w, r), constraints_update(w); break;
        case EV_SUPER:
        {
                // compositor_key: the logo tap, compositor_logo_act (the launcher, when it is on) and compositor_pointer_super.
                int keys = keys_of(w);

                if (w->launcher_on)
                        w->launcher_up ^= 1;
                wr_free_event(&w->want_free, WR_FREE_SUPER, keys);
                if (!WINDOW_RULES_BEFORE && !WINDOW_RULES_LANDED)
                        wr_free_event(&w->freed, WR_FREE_SUPER, keys);
                break;
        }
        case EV_PRESS:
                // A press on the window under the pointer (compositor_button_deliver): a held pointer's press is the game's own.
                if (w->host_hold == 1 || !visible(w, w->pointer_at))
                        break;
                w->launcher_up = 0;
                wr_free_event(&w->want_free, WR_FREE_PRESS, -1);
                if (!WINDOW_RULES_BEFORE && !WINDOW_RULES_LANDED)
                        wr_free_event(&w->freed, WR_FREE_PRESS, -1);
                if (w->popup_parent[w->pointer_at] < 0 && !w->tabless[w->pointer_at])
                        person_reveal(w, w->pointer_at);
                break;
        case EV_ESCAPE: w->launcher_up = 0; break;
        case EV_HIDE:
                if (w->open[r])
                        w->hides[r] ^= 1;
                break;
        case EV_LAUNCHER_SETTING: w->launcher_on ^= 1, w->launcher_up = 0; break;
        case EV_PEN: w->pointer_at = s->arg & 1 ? r : -1; break; // an absolute device: the pointer goes where it points, held or not
        case EV_X_GRAB:
                // Wine's ClipCursor (its fullscreen clip): an X pointer grab confined to the grab window, which Xwayland asks the shim to
                // confine to that window's surface; the ungrab destroys the confinement.
                if (w->open[r] && w->kind[r] == KIND_X)
                {
                        w->x_grab[r] ^= 1;
                        if (w->x_grab[r])
                                w->con_live[r] = 1, w->con_kind[r] = 2;
                        else
                                w->con_live[r] = 0;
                        constraints_update(w);
                }
                break;
        case EV_X_CAPTURE:
                // A grab with no confinement (SetCapture): the X server shows its cursor everywhere, and the shim is asked nothing. Not
                // among the random events: the forcing rule cannot see it (its open case, a row of its own).
                if (w->open[r] && w->kind[r] == KIND_X)
                        w->x_grab[r] ^= 1;
                break;
        default: break;
        }
        turn_end(w);
        for (int k = 0; k < ROWS; k++)
                if (w->fullscreen[k])
                        w->person_left[k] = 0;
}

static void start(struct world *w)
{
        memset(w, 0, sizeof *w);
        for (int r = 0; r < ROWS; r++)
                w->popup_parent[r] = -1;
        for (int s = 0; s < SPACES; s++)
                w->last_focus[s] = -1;
        w->kind[GAME] = w->kind[STEAM] = w->kind[MENU] = KIND_X, w->kind[WLGAME] = KIND_WL;
        w->focus = w->pointer_at = w->pointer_row = w->keyboard_row = w->unheld_row = w->hold_row = w->host_hold_row = -1;
        w->active = SCENE1, w->cause = CAUSE_NONE;
        w->launcher_on = 1, w->freed.keys = w->want_free.keys = -1;
        // Steam is up; the game is opened by the sequence.
        open_row(w, STEAM, 0), first_picture(w, STEAM);
        turn_end(w);
}

/* ---- the invariants ---- */

enum { I1, I2, I3, I4, I5, I6, I7, I8, I9, I10, I11, I12, I13, INVARIANTS };
static const char *const inv_name[INVARIANTS] = {
        "I1 fullscreen owns its Space", "I2 put away is not shown", "I3 X told the truth", "I4 Wayland told the truth",
        "I5 the pointer's holder has the keys", "I6 one constraint active", "I7 refused only by the person",
        "I8 never refused for good", "I9 the table is what happens", "I10 no hold flaps", "I11 an ask keeps the picture", "I12 Super shows the pointer", "I13 a hide is the window's"};

// The probe (I8): the person presses the game's tab, and the game asks to be fullscreen, as a restored Proton game does.
static int stuck_for_good(const struct world *at)
{
        struct world w = *at;

        if (!w.open[GAME] || !w.shown[GAME] || w.popup_parent[GAME] >= 0 || w.x_override[GAME] || w.person_left[GAME])
                return 0;
        // Its tab (or Alt-Tab to it: the probe is the person's reveal whatever holds the pointer), then the game's own ask.
        person_reveal(&w, GAME), turn_end(&w);
        x_ask_fullscreen(&w, GAME, 1), turn_end(&w);
        return !w.fullscreen[GAME];
}

static unsigned int broken(const struct world *w)
{
        unsigned int bad = 0;
        int actives = 0;

        for (int r = 0; r < ROWS; r++)
        {
                if (!w->open[r])
                        continue;
                if (w->fullscreen[r] && w->shown[r] && (!w->fs_space[r] || w->space[r] != FS0 + r || (visible(w, r) && w->active != FS0 + r)))
                        bad |= 1u << I1;
                if (w->minimized[r] && (w->focus == r || w->active == FS0 + r))
                        bad |= 1u << I2;
                if (x_synced(w, r) && w->x_fs[r] != w->fullscreen[r])
                        bad |= 1u << I3;
                if (w->kind[r] == KIND_WL && w->shown[r] && w->wl_fs[r] != w->fullscreen[r])
                        bad |= 1u << I4;
                if (w->kind[r] == KIND_X && w->x_left[r] && !w->person_left[r])
                        bad |= 1u << I7;
                actives += w->con_active[r];
                if (w->con_active[r] && w->hold_row != r)
                        bad |= 1u << I6;
        }
        if (actives > 1)
                bad |= 1u << I6;
        if (w->host_hold && w->host_hold_row >= 0)
        {
                int h = w->host_hold_row;

                if (!visible(w, h) || w->focus < 0 || root_of(w, h) != root_of(w, w->focus) || ui_over(w) || w->overlay || w->pointer_row != h ||
                    w->pointer_at != h)
                        bad |= 1u << I5;
        }
        if (stuck_for_good(w))
                bad |= 1u << I8;
        if (w->table_broken)
                bad |= 1u << I9;
        if (w->flapped)
                bad |= 1u << I10;
        if (w->ask_settles)
                bad |= 1u << I11;
        if (wr_freed(&w->want_free) && (cursor_hidden(w) || w->host_hold))
                bad |= 1u << I12;
        if (hide_drawn(w) && (keys_of(w) < 0 || root_of(w, w->pointer_row) != root_of(w, keys_of(w)) || !own_hide(w, w->pointer_row)))
                bad |= 1u << I13;
        return bad;
}

/* ---- the runs ---- */

#define SEQ_MAX 40
static unsigned long violations[INVARIANTS];
static struct step shortest[INVARIANTS][SEQ_MAX];
static int shortest_len[INVARIANTS];

static void random_step(struct step *s)
{
        static const unsigned char weight[EV_KINDS] = {
                3, 2, 3, 3, 3, 2, 2, 4, 1, 1, 3, 2, 3, 2, 2, 1, 2, 2, 1, 4, 2, 2, 3, 3, 1, 3, 3, 1, 3, 1, 2, 2, 0};
        unsigned int total = 0, pick;

        for (int k = 0; k < EV_KINDS; k++)
                total += weight[k];
        pick = rnd(total);
        for (int k = 0; k < EV_KINDS; k++)
        {
                if (pick < weight[k])
                {
                        s->ev = (unsigned char)k;
                        break;
                }
                pick -= weight[k];
        }
        s->row = (unsigned char)rnd(ROWS), s->arg = (unsigned char)rnd(256);
}

static void print_steps(const struct step *s, int n)
{
        for (int k = 0; k < n; k++)
                printf("%s%s(row %u, %u)", k ? ", " : "      ", ev_name[s[k].ev], s[k].row, s[k].arg);
        printf("\n");
}

static int failures;
static void row(const char *what, int ok)
{
        printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        failures += !ok;
}

static struct world run(const struct step *s, int n)
{
        struct world w;

        start(&w);
        for (int k = 0; k < n; k++)
                apply(&w, &s[k]);
        return w;
}

#define STEPS(...) ((const struct step[]){__VA_ARGS__}), (int)(sizeof((const struct step[]){__VA_ARGS__}) / sizeof(struct step))

int main(int argc, char **argv)
{
        double seconds = argc > 1 ? atof(argv[1]) : 3.0;
        unsigned long long seed = argc > 2 ? strtoull(argv[2], 0, 0) : 0x5eedull;
        unsigned long sequences = 0, events = 0, checks = 0;
        clock_t until;
        struct world w;

        printf("window rules fuzzer: %s\n", WINDOW_RULES_BEFORE == 2 ? "the tree's rules at dbf6de3bc (before a13134d70)"
                                            : WINDOW_RULES_BEFORE ? "the tree's rules at a13134d70 (before the authority)"
                                            : WINDOW_RULES_LANDED ? "the authority as it landed (f494815c0)"
                                            : WINDOW_RULES_BEFORE_FORCING ? "the authority at 7c28dff8b (before the forcing rule)"
                                                                  : "the authority (window_rules.h)");
        // The regression rows: the sequences each bug was found by.
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_SCENE, 0, 0}, {EV_TAB, GAME, 0}, {EV_X_ICONIFY, GAME, 0},
                      {EV_TAB, GAME, 0}, {EV_X_FULLSCREEN, GAME, 0}));
        row("the Skyrim drop: a late iconify while the game is shown again; its tab and its ask bring it back fullscreen",
            w.fullscreen[GAME] && visible(&w, GAME) && w.x_fs[GAME] && !w.x_left[GAME]);
        // Skyrim's Scene step, there and back, with the asks Wine makes around it: the late iconify (refused, its Space not shown), its
        // ask to be shown (refused, another program's Scene), the person's tab, its ask to be shown and to be fullscreen (so already).
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_SCENE, 0, 0}, {EV_X_ICONIFY, GAME, 0}, {EV_X_ACTIVE, GAME, 0},
                      {EV_X_NORMAL, GAME, 0}, {EV_TAB, GAME, 0}, {EV_X_ACTIVE, GAME, 0}, {EV_X_FULLSCREEN, GAME, 0}));
        row("a Scene step there and back: no ask of Wine's copies Skyrim's frame (fix 1: the routine settled at every ask)",
            w.ask_settles == 0 && w.fullscreen[GAME] && visible(&w, GAME));
        // The person's Super over a locked game that hides its cursor, with the launcher off and on (fix 2).
        w = run(STEPS({EV_LAUNCHER_SETTING, 0, 0}, {EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_HIDE, GAME, 0},
                      {EV_LOCK, GAME, 0}, {EV_SUPER, 0, 0}));
        row("Super over a locked game, the launcher off: the pointer is let go of and drawn (fix 2: Super did nothing for it)",
            w.host_hold == 0 && !cursor_hidden(&w));
        w = run(STEPS({EV_LAUNCHER_SETTING, 0, 0}, {EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_HIDE, GAME, 0},
                      {EV_LOCK, GAME, 0}, {EV_SUPER, 0, 0}, {EV_PRESS, 0, 0}));
        row("  and the game's press takes the lock back", w.host_hold == 1 && w.host_hold_row == GAME && cursor_hidden(&w));
        w = run(STEPS({EV_LAUNCHER_SETTING, 0, 0}, {EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_HIDE, GAME, 0},
                      {EV_LOCK, GAME, 0}, {EV_SUPER, 0, 0}, {EV_SUPER, 0, 0}));
        row("  and so does Super again", w.host_hold == 1 && w.host_hold_row == GAME);
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_HIDE, GAME, 0}, {EV_LOCK, GAME, 0},
                      {EV_SUPER, 0, 0}));
        row("Super over a locked game opens the launcher: the pointer is drawn over the game (its hidden cursor stayed hidden)",
            w.launcher_up && w.host_hold == 0 && !cursor_hidden(&w));
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_HIDE, GAME, 0}, {EV_LOCK, GAME, 0},
                      {EV_SUPER, 0, 0}, {EV_ESCAPE, 0, 0}));
        row("  and the launcher put away gives the keys home: the lock is back", !w.launcher_up && w.host_hold == 1 && cursor_hidden(&w));
        // Steam on the other screen, Skyrim (out of fullscreen, so both are shown) with the keys (fix 3).
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_F11, 0, 0}, {EV_HIDE, GAME, 0}, {EV_X_GRAB, GAME, 0},
                      {EV_POINTER, STEAM, 1}));
        row("Skyrim hides its cursor and holds an X grab: the pointer over Steam on the other screen is drawn (fix 3: it disappeared)",
            w.focus == GAME && w.pointer_row == STEAM && !cursor_hidden(&w));
        // The forcing rule: Steam given the keys (Alt-Tab), the pointer over Steam, Wine's grab of Skyrim's pointer still on.
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_F11, 0, 0}, {EV_HIDE, GAME, 0}, {EV_X_GRAB, GAME, 0},
                      {EV_ALT_TAB, 0, 0}, {EV_POINTER, STEAM, 1}));
        row("Steam has the keys and Skyrim's X grab still holds: the pointer over Steam is the arrow (the forcing rule: it was hidden)",
            w.focus == STEAM && w.pointer_row == STEAM && !cursor_hidden(&w));
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_F11, 0, 0}, {EV_HIDE, GAME, 0}, {EV_X_GRAB, GAME, 0},
                      {EV_POINTER, GAME, 1}));
        row("  and Skyrim with the keys and its grab hides its own pointer over itself", w.focus == GAME && cursor_hidden(&w));
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_F11, 0, 0}, {EV_HIDE, GAME, 0}, {EV_X_CAPTURE, GAME, 0},
                      {EV_ALT_TAB, 0, 0}, {EV_POINTER, STEAM, 1}));
        printf("open %s: %s\n", "a grab Xwayland is not asked to confine (SetCapture), Steam with the keys: the pointer over Steam",
               cursor_hidden(&w) ? "hidden (the X server's grab cursor; the shim is told nothing of the grab)" : "drawn");
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_F11, 0, 0}, {EV_POINTER, GAME, 1}, {EV_LOCK, GAME, 0},
                      {EV_PEN, STEAM, 1}));
        row("a pen takes the pointer off the locked game to Steam's screen: the lock is let go of, the pointer drawn there",
            w.host_hold == 0 && w.pointer_row == STEAM && !cursor_hidden(&w));
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_F11, 0, 0}, {EV_POINTER, GAME, 1}, {EV_LOCK, GAME, 0},
                      {EV_PEN, STEAM, 1}, {EV_PEN, GAME, 1}));
        row("  and back in the game, which has the keys, the lock is taken again", w.host_hold == 1 && w.host_hold_row == GAME);
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_F11, 0, 0}, {EV_X_FULLSCREEN, GAME, 0}));
        row("the person's F11 outweighs the game's own ask (c942ed3af)", !w.fullscreen[GAME] && w.x_left[GAME]);
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 0}, {EV_X_FULLSCREEN, GAME, 0}));
        row("a game that maps fullscreen before its picture is taken is fullscreen, never refused as the person's choice",
            w.fullscreen[GAME] && w.x_fs[GAME] && !w.x_left[GAME]);
        w = run(STEPS({EV_OPEN, GAME, 1}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_LOCK, GAME, 0}, {EV_ALT_TAB, 0, 0}));
        row("the lock bug: an unmanaged game (an X popup to the shim) lets go of the lock when Alt-Tab gives Steam the keys",
            w.focus == STEAM && w.host_hold == 0 && !w.con_active[GAME]);
        w = run(STEPS({EV_OPEN, GAME, 1}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_LOCK, GAME, 0}, {EV_ALT_TAB, 0, 0},
                      {EV_TAB, GAME, 0}));
        row("  and the lock comes back with the keys (its tab)", w.focus == GAME && w.host_hold == 1 && w.host_hold_row == GAME);
        w = run(STEPS({EV_OPEN, MENU, 0}, {EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_F11, 0, 0}, {EV_POINTER, MENU, 1},
                      {EV_CONFINE, MENU, 0}));
        row("  a menu of Steam's holds no pointer while the game has the keys", w.focus == GAME && !(w.host_hold && w.host_hold_row == MENU));
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_LOCK, GAME, 0}, {EV_MENU, 0, 0}));
        row("the band's menu lets go of the lock (1f836930a)", w.host_hold == 0);
        w = run(STEPS({EV_OPEN, GAME, 0}, {EV_PICTURE, GAME, 1}, {EV_POINTER, GAME, 1}, {EV_LOCK, GAME, 0}, {EV_MENU, 0, 0}, {EV_MENU, 0, 0}));
        row("  and takes it again when it closes", w.host_hold == 1 && w.host_hold_row == GAME);
        w = run(STEPS({EV_OPEN, WLGAME, 0}, {EV_WL_FULLSCREEN, 0, 0}, {EV_POINTER, WLGAME, 1}, {EV_LOCK, WLGAME, 0}, {EV_SCENE, 0, 0}));
        row("a Scene step lets go of a Wayland game's lock", w.host_hold == 0 && w.fullscreen[WLGAME] && w.wl_fs[WLGAME] && w.wl_hidden[WLGAME]);

        // The fuzz.
        rng_state ^= seed * 0x9e3779b97f4a7c15ull;
        until = clock() + (clock_t)(seconds * CLOCKS_PER_SEC);
        while (clock() < until)
        {
                struct step seq[SEQ_MAX];
                int n = 1 + (int)rnd(SEQ_MAX);

                start(&w);
                sequences++;
                for (int k = 0; k < n; k++)
                {
                        unsigned int bad;

                        random_step(&seq[k]);
                        apply(&w, &seq[k]);
                        events++, checks += INVARIANTS;
                        if (!(bad = broken(&w)))
                                continue;
                        for (int i = 0; i < INVARIANTS; i++)
                                if (bad >> i & 1)
                                {
                                        violations[i]++;
                                        if (!shortest_len[i] || k + 1 < shortest_len[i])
                                                shortest_len[i] = k + 1, memcpy(shortest[i], seq, (size_t)(k + 1) * sizeof seq[0]);
                                }
                        break; // a broken world is not walked on: the next sequence
                }
        }
        printf("fuzz: %lu sequences, %lu events, %lu invariant checks in %.1f s (seed %#llx)\n", sequences, events, checks, seconds, seed);
        for (int i = 0; i < INVARIANTS; i++)
        {
                printf("  %-40s %lu broken\n", inv_name[i], violations[i]);
                if (violations[i])
                        print_steps(shortest[i], shortest_len[i]), failures++;
        }
        printf("%s\n", failures ? "FAIL" : "ok: every row and every invariant held");
        return failures != 0;
}
