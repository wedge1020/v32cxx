/*
 * title.c -- the title screen.
 *
 * On Unix Rogue is started from a shell, and what it does is decided by
 * its command line: `rogue` plays, `rogue <file>` restores the game saved
 * in that file, `rogue -s` prints the top ten. A console has no command line, so this
 * is one: v32c++ calls v32_main_args() at the top of main(), the player
 * picks from a menu, and main() gets the argv that choice stands for.
 * Rogue's main() does the rest, exactly as it would on Unix.
 *
 * The banner is drawn with the BIOS font's shade blocks (characters 17 to
 * 20: three dither patterns and a solid block).
 */

#include <curses.h>
#include "rogue.h"

void rogue_exit(int status);

/*
 * The gamepad port read for a v32kbd keyboard (v32io): 0 to 3, the
 * console's gamepads 1 to 4. Gamepad 3 (port 2) by default, next to the
 * gamepad that plays; `make KBD_PORT=n` picks another, and -1 turns it off.
 */
#ifndef ROGUE_KBD_PORT
#define ROGUE_KBD_PORT	2
#endif

#define TITLE_NEW	0
#define TITLE_RESUME	1
#define TITLE_SCORES	2
#define TITLE_HELP	3
#define TITLE_ITEMS	4

static char *title_items[TITLE_ITEMS] = {
    "New game",
    "Resume a saved game",
    "Hall of fame",
    "Instructions",
};

/* ---- the banner ------------------------------------------------------------ */

#define BANNER_ROWS	6
#define BANNER_TOP	3
#define BANNER_LEFT	15

static char *title_banner[BANNER_ROWS] = {
    "#######    ######    ######   ##    ##  ########",
    "##    ##  ##    ##  ##        ##    ##  ##      ",
    "##    ##  ##    ##  ##  ####  ##    ##  ######  ",
    "#######   ##    ##  ##    ##  ##    ##  ##      ",
    "##  ##    ##    ##  ##    ##  ##    ##  ##      ",
    "##   ###   ######    ######    ######   ########",
};

/*
 * title_band:
 *	One row of a shade block across the screen.
 */
static void
title_band(int y, int shade, int ink)
{
    v32term_fill(y, 0, 1, V32TERM_COLS, shade | V32TERM_INK(ink));
}

static void
title_draw_banner()
{
    int y, x;
    char *row;

    title_band(0, V32TERM_SHADE_DARK, V32INK_BROWN);
    title_band(1, V32TERM_SHADE_HALF, V32INK_BROWN);
    title_band(2, V32TERM_SHADE_LIGHT, V32INK_BROWN);
    title_band(BANNER_TOP + BANNER_ROWS + 1, V32TERM_SHADE_LIGHT, V32INK_BROWN);
    title_band(BANNER_TOP + BANNER_ROWS + 2, V32TERM_SHADE_HALF, V32INK_BROWN);

    /* the letters' shadow first, one cell down and right, then the letters */
    for (y = 0; y < BANNER_ROWS; y++)
    {
	row = title_banner[y];
	for (x = 0; row[x] != '\0'; x++)
	    if (row[x] == '#')
		v32term_set(BANNER_TOP + y + 1, BANNER_LEFT + x + 1,
		    V32TERM_SHADE_HALF | V32TERM_INK(V32INK_ORANGE));
    }
    for (y = 0; y < BANNER_ROWS; y++)
    {
	row = title_banner[y];
	for (x = 0; row[x] != '\0'; x++)
	    if (row[x] == '#')
		v32term_set(BANNER_TOP + y, BANNER_LEFT + x,
		    V32TERM_SHADE_SOLID | V32TERM_INK(V32INK_YELLOW));
    }
}

/*
 * title_center:
 *	Text in the middle of a row.
 */
static void
title_center(int y, char *text, int attr)
{
    v32term_text(y, (V32TERM_COLS - (int) strlen(text)) / 2, text, attr);
}

/* ---- the memory card --------------------------------------------------------- */

/*
 * The first version of this port kept the top ten on the card as raw
 * data under this signature. Such a card is this game's own, with
 * nothing on it but that list: it is turned into a card with files.
 */
static char title_old_signature[20] = "ROGUE 5.4.4 SCORES";

static void
title_adopt_old_card()
{
    char on_card[20];
    int i;

    if (!card_is_connected())
	return;
    card_read_data(on_card, 0, 20);
    for (i = 0; i < 20; i++)
	if (on_card[i] != title_old_signature[i])
	    return;
    v32file_format();
}

static bool
title_have_save()
{
    return save_slots_used() > 0;
}

static void
title_card_line(int y)
{
    static char line[V32TERM_COLS + 1];
    char *text = "";
    int ink = V32INK_GRAY;

    switch (v32file_card())
    {
	case V32FILE_NO_CARD:
	    text = "No memory card: games cannot be saved, scores will not be kept";
	    ink = V32INK_ORANGE;
	    break;
	case V32FILE_FOREIGN:
	    text = "The memory card holds another game's data: it will not be used";
	    ink = V32INK_ORANGE;
	    break;
	default:
	    sprintf(line, "Memory card: %d of %d saved-game slots in use", save_slots_used(), SAVE_SLOTS);
	    text = line;
    }
    v32term_fill(y, 0, 1, V32TERM_COLS, ' ');
    title_center(y, text, V32TERM_INK(ink));
}

/*
 * title_keyboard_line:
 *	Say so when a keyboard is connected (nothing otherwise: most
 *	players have none, and need not hear about it).
 */
static void
title_keyboard_line(int y)
{
    v32term_fill(y, 0, 1, V32TERM_COLS, ' ');
    if (v32term_kbd_connected())
	title_center(y, "Keyboard connected: type Rogue's commands, or use the gamepad",
	    V32TERM_INK(V32INK_GREEN));
}

/* ---- instructions -------------------------------------------------------------- */

#define HELP_PAGES	4
#define HELP_LINES	16

static char *title_help[HELP_PAGES][HELP_LINES] = {
    {
	"THE DUNGEONS OF DOOM",
	"",
	"You are @. Find the Amulet of Yendor, somewhere below level 25,",
	"and bring it back up alive. Each level is nine rooms joined by",
	"passages; the stairs (%) lead down.",
	"",
	"Walk into a monster (a letter) to fight it. Walk over a thing",
	"to pick it up:",
	"",
	"    !  potion      ?  scroll      :  food       *  gold",
	"    )  weapon      ]  armor       =  ring       /  wand or staff",
	"    ^  trap        +  door        #  passage    %  stairs",
	"",
	"Potions, scrolls, rings and wands are unknown until tried.",
	"You get hungry: eat. Hit points come back with time.",
	"When you die, that is the end. There is one life.",
    },
    {
	"CONTROLS",
	"",
	"    D-pad            move  (two directions at once: diagonal)",
	"    L + D-pad        run",
	"    R + D-pad        fight to the death in that direction",
	"    A                search for hidden doors and traps;",
	"                     on a staircase: take the stairs",
	"    R + A            search ten times",
	"    X                inventory",
	"    B                things to do with an item: eat, quaff, read,",
	"                     wield, wear, throw, zap, drop, pick up...",
	"    Y                every other command: rest, stairs, save,",
	"                     discoveries, help, options, quit...",
	"    START            keyboard: type any Rogue key directly",
	"",
	"In menus: up and down, A picks, B cancels.",
    },
    {
	"KEYBOARD",
	"",
	"A v32io keyboard (v32kbd) on gamepad port 3 plays Rogue the way",
	"it is played on a terminal: every command is its own key, and",
	"the gamepad keeps working beside it.",
	"",
	"    h j k l y u b n    move (shifted: run)",
	"    arrow keys         move (with shift: run)",
	"    s  search    i  inventory    >  <  stairs    .  rest",
	"    e q r w W T P R t z d     eat, quaff, read, wield...",
	"    ?  every command    S  save and stop    Q  quit",
	"",
	"In menus: the arrows choose, Enter picks, Escape cancels, and the",
	"key Rogue asked for (a pack letter, y or n) answers at once.",
	"Questions that want text are typed on the keyboard; a gamepad",
	"button brings up the on-screen keyboard instead.",
    },
    {
	"SAVING",
	"",
	"Y, then \"Save the game and stop\", writes the game to one of",
	"four slots on the memory card and returns here.",
	"",
	"\"Resume a saved game\" picks one up where you left it -- and",
	"erases it from the card. A saved game can be resumed once:",
	"saving is for taking a break, not for a second chance.",
	"",
	"The ten best scores are kept on the memory card too.",
	"",
	"",
	"Rogue: Exploring the Dungeons of Doom",
	"Copyright (C) 1980-1983, 1985, 1999",
	"Michael Toy, Ken Arnold and Glenn Wichman",
	"Vircon32 version built with v32c++",
    },
};

static void
title_instructions()
{
    int page = 0, i, key;
    char footer[V32TERM_COLS + 1];

    for (;;)
    {
	v32term_clear();
	title_band(0, V32TERM_SHADE_HALF, V32INK_BROWN);
	title_band(V32TERM_ROWS - 3, V32TERM_SHADE_LIGHT, V32INK_BROWN);
	for (i = 0; i < HELP_LINES; i++)
	    v32term_text(2 + i, 7, title_help[page][i],
		V32TERM_INK(i == 0 ? V32INK_YELLOW : V32INK_WHITE));
	sprintf(footer, "Page %d of %d     A or right: next     left: back     B or Esc: title screen",
	    page + 1, HELP_PAGES);
	title_center(V32TERM_ROWS - 1, footer, V32TERM_INK(V32INK_CYAN));
	for (;;)
	{
	    v32pad_poll();
	    key = v32term_kbd_getc();
	    if (v32pad_hit(V32PAD_B) || v32pad_hit(V32PAD_START) || key == ESCAPE)
		return;
	    if (v32pad_hit(V32PAD_A) || v32pad_hit(V32PAD_RIGHT)
		|| (key & ~V32KBD_SHIFTED) == V32KBD_RIGHT || key == '\n' || key == ' ')
	    {
		if (page == HELP_PAGES - 1)
		    return;
		page++;
		break;
	    }
	    if ((v32pad_hit(V32PAD_LEFT) || (key & ~V32KBD_SHIFTED) == V32KBD_LEFT) && page > 0)
	    {
		page--;
		break;
	    }
	}
    }
}

/* ---- the menu ---------------------------------------------------------------- */

#define MENU_TOP	14
#define MENU_LEFT	28
#define MENU_WIDTH	25
#define SLOT_LEFT	18
#define SLOT_WIDTH	44

static int title_slot = -1;	/* the saved game to resume */

/*
 * title_pick_slot:
 *	Which saved game to resume. Returns the slot, or -1 for "back".
 */
static int
title_pick_slot()
{
    static char label[V32TERM_COLS + 1];
    int slot, sel = -1, attr, key;

    for (slot = SAVE_SLOTS - 1; slot >= 0; slot--)
	if (save_slot_used(slot))
	    sel = slot;
    v32term_fill(MENU_TOP - 1, 0, TITLE_ITEMS + 2, V32TERM_COLS, ' ');
    title_center(V32TERM_ROWS - 1, "Up / down: choose     A or Enter: resume     B or Esc: back",
	V32TERM_INK(V32INK_CYAN));
    for (;;)
    {
	if (sel < 0)
	    return -1;
	for (slot = 0; slot < SAVE_SLOTS; slot++)
	{
	    save_slot_label(slot, label);
	    attr = V32TERM_INK(save_slot_used(slot) ? V32INK_WHITE : V32INK_DIM);
	    if (slot == sel)
		attr = V32TERM_REVERSE | V32TERM_INK(V32INK_YELLOW);
	    v32term_fill(MENU_TOP + slot, SLOT_LEFT, 1, SLOT_WIDTH, ' ' | attr);
	    v32term_text(MENU_TOP + slot, SLOT_LEFT + 2, label, attr);
	}
	v32pad_poll();
	key = v32term_kbd_getc() & ~V32KBD_SHIFTED;
	if (v32pad_hit(V32PAD_UP) || key == V32KBD_UP)
	    do
		sel = (sel + SAVE_SLOTS - 1) % SAVE_SLOTS;
	    while (!save_slot_used(sel));
	if (v32pad_hit(V32PAD_DOWN) || key == V32KBD_DOWN)
	    do
		sel = (sel + 1) % SAVE_SLOTS;
	    while (!save_slot_used(sel));
	if (v32pad_hit(V32PAD_B) || key == ESCAPE)
	    return -1;
	if (v32pad_hit(V32PAD_A) || v32pad_hit(V32PAD_START) || key == '\n')
	    return sel;
	if (!save_slot_used(sel))
	    sel = -1;			/* the card was taken out */
    }
}

/*
 * title_menu:
 *	Show the title screen and return what the player picked.
 */
static int
title_menu()
{
    int sel, i, attr, key;
    bool have_save;
    bool redraw = TRUE;

    sel = title_have_save() ? TITLE_RESUME : TITLE_NEW;
    for (;;)
    {
	have_save = title_have_save();
	if (redraw)
	{
	    v32term_clear();
	    title_draw_banner();
	    title_center(12, "Exploring the Dungeons of Doom", V32TERM_INK(V32INK_WHITE));
	    title_center(V32TERM_ROWS - 3, "Rogue 5.4.4  (C) 1980-1985, 1999 M. Toy, K. Arnold, G. Wichman",
		V32TERM_INK(V32INK_GRAY));
	    title_center(V32TERM_ROWS - 1, "Up / down: choose        A, START or Enter: select",
		V32TERM_INK(V32INK_CYAN));
	    redraw = FALSE;
	}
	for (i = 0; i < TITLE_ITEMS; i++)
	{
	    attr = V32TERM_INK(V32INK_WHITE);
	    if (i == TITLE_RESUME && !have_save)
		attr = V32TERM_INK(V32INK_DIM);
	    if (i == sel)
		attr = V32TERM_REVERSE | V32TERM_INK(V32INK_YELLOW);
	    v32term_fill(MENU_TOP + i, MENU_LEFT, 1, MENU_WIDTH, ' ' | attr);
	    v32term_text(MENU_TOP + i, MENU_LEFT + 2, title_items[i], attr);
	}
	title_card_line(V32TERM_ROWS - 5);

	title_keyboard_line(V32TERM_ROWS - 4);

	v32pad_poll();
	key = v32term_kbd_getc() & ~V32KBD_SHIFTED;
	if (v32pad_hit(V32PAD_UP) || key == V32KBD_UP)
	    do
		sel = (sel + TITLE_ITEMS - 1) % TITLE_ITEMS;
	    while (sel == TITLE_RESUME && !have_save);
	if (v32pad_hit(V32PAD_DOWN) || key == V32KBD_DOWN)
	    do
		sel = (sel + 1) % TITLE_ITEMS;
	    while (sel == TITLE_RESUME && !have_save);
	if (sel == TITLE_RESUME && !have_save)
	    sel = TITLE_NEW;		/* the card was taken out */
	if (v32pad_hit(V32PAD_A) || v32pad_hit(V32PAD_START) || key == '\n')
	{
	    if (sel == TITLE_RESUME)
	    {
		title_slot = title_pick_slot();
		if (title_slot >= 0)
		    return sel;
	    }
	    else if (sel != TITLE_HELP)
		return sel;
	    else
		title_instructions();
	    redraw = TRUE;
	}
    }
}

/*
 * v32_main_args:
 *	Called by main() before anything else (v32c++ arranges that for
 *	a C program that defines this function). Sets the console up,
 *	shows the title screen, and returns the command line the
 *	player's choice stands for.
 */
char **
v32_main_args(int *argc, char **argv)
{
    static char *args[3];
    int choice;

    v32file_signature = "ROGUE 5.4.4";
    v32term_init();
    v32term_key_source = rogue_pad_getkey;
    v32term_kbd_attach(ROGUE_KBD_PORT);
    curses_ink_hook = rogue_ink;
    v32_exit_hook = rogue_exit;
    v32_exit_prompt = "\n[Press START (or Enter) for the title screen]";
    title_adopt_old_card();
    save_adopt_old();

    choice = title_menu();
    v32term_clear();
    v32term_goto(0, 0);

    args[0] = argv[0];
    args[1] = NULL;
    args[2] = NULL;
    *argc = 1;
    if (choice == TITLE_RESUME)
    {
	args[1] = save_slot_name(title_slot);
	*argc = 2;
    }
    else if (choice == TITLE_SCORES)
    {
	args[1] = "-s";
	*argc = 2;
    }
#ifdef ROGUE_TEST_DEATH
    else
    {
	/* for testing the score list: `rogue -d` dies at once, with gold */
	args[1] = "-d";
	*argc = 2;
    }
#endif
    return args;
}
