#ifndef LAUNCH_SHORTCUTS_H
#define LAUNCH_SHORTCUTS_H

/* Intuition menu equivalents and the raw keys used by the US-keymap guest. */
#define GL_SHORTCUT_QUIT "Q"
#define GL_SHORTCUT_ABOUT "?"
#define GL_SHORTCUT_OPEN_DRAWER "D"
#define GL_SHORTCUT_SCAN "R"
#define GL_SHORTCUT_ADD_GAME "A"
#define GL_SHORTCUT_EDIT_INFO "I"
#define GL_SHORTCUT_HIDDEN_VIEW "H"
#define GL_SHORTCUT_FAVOURITE "F"
#define GL_SHORTCUT_HIDE_GAME "U"
#define GL_SHORTCUT_LAUNCH_OPTIONS "P"
#define GL_SHORTCUT_SETTINGS "T"

enum {
	GL_KEY_QUIT = 0x10,
	GL_KEY_SCAN = 0x13,
	GL_KEY_SETTINGS = 0x14,
	GL_KEY_HIDE_GAME = 0x16,
	GL_KEY_EDIT_INFO = 0x17,
	GL_KEY_LAUNCH_OPTIONS = 0x19,
	GL_KEY_ADD_GAME = 0x20,
	GL_KEY_OPEN_DRAWER = 0x22,
	GL_KEY_FAVOURITE = 0x23,
	GL_KEY_HIDDEN_VIEW = 0x25,
	GL_KEY_ABOUT = 0x3a, /* Shift with Right Amiga produces '?'. */
	GL_KEY_HELP = 0x5f
};

#endif
