/*
 * pad.c - manettes USB de Circle, vues comme une manette Super Nintendo
 *
 * Deux sortes de manettes (voir in_circle.c d'Advice OS) :
 *  - "connues" de Circle (PS3/PS4/Xbox/Switch Pro) : boutons nommés à la
 *    façon Xbox (A en bas, B à droite, X à gauche, Y en haut) ;
 *  - génériques (HID) : boutons bruts ; disposition courante des manettes
 *    USB façon SNES : Btn1 = X, Btn2 = A, Btn3 = B, Btn4 = Y, Btn5 = L,
 *    Btn6 = R, Btn9 = Select, Btn10 = Start.
 *
 * Un "code" physique est un bit : 0..15 pour une manette connue (masques de
 * circle/usb/usbgamepad.h), 16..31 pour les boutons bruts d'une générique.
 * Chaque bouton SNES d'un joueur correspond à un ensemble de codes (par
 * défaut : les deux sortes de manettes à la fois, et LT/RT en plus de LB/RB).
 */
#include <stdio.h>

#include "pad.h"
#include "circle_os.h"

/* masques des boutons des manettes connues (circle/usb/usbgamepad.h) */
#define CB_GUIDE	(1u << 0)
#define CB_LT		(1u << 3)
#define CB_RT		(1u << 4)
#define CB_LB		(1u << 5)
#define CB_RB		(1u << 6)
#define CB_Y		(1u << 7)
#define CB_B		(1u << 8)
#define CB_A		(1u << 9)
#define CB_X		(1u << 10)
#define CB_SELECT	(1u << 11)
#define CB_L3		(1u << 12)
#define CB_R3		(1u << 13)
#define CB_START	(1u << 14)

/* bouton brut n (1 = premier) d'une manette générique */
#define GEN(n)		(1u << (16 + (n) - 1))

static const struct {
	unsigned bit;
	const char *name;
	unsigned def;		/* codes par défaut */
} mappable[PAD_NUM_MAPPABLE] = {
	{ PAD_B,      "B (bottom)",  CB_A | GEN(3) },
	{ PAD_A,      "A (right)",  CB_B | GEN(2) },
	{ PAD_Y,      "Y (left)",   CB_X | GEN(4) },
	{ PAD_X,      "X (top)",    CB_Y | GEN(1) },
	{ PAD_L,      "L",          CB_LB | CB_LT | GEN(5) | GEN(7) },
	{ PAD_R,      "R",          CB_RB | CB_RT | GEN(6) | GEN(8) },
	{ PAD_SELECT, "Select",     CB_SELECT | GEN(9) },
	{ PAD_START,  "Start",      CB_START | GEN(10) },
};

static unsigned s_map[PAD_PLAYERS][PAD_NUM_MAPPABLE];
static int s_map_ready;

static void map_init(void)
{
	int p;

	if (s_map_ready)
		return;
	s_map_ready = 1;
	for (p = 0; p < PAD_PLAYERS; p++)
		pad_map_reset(p);
}

unsigned pad_mappable_bit(int n)
{
	return n >= 0 && n < PAD_NUM_MAPPABLE ? mappable[n].bit : 0;
}

const char *pad_mappable_name(int n)
{
	return n >= 0 && n < PAD_NUM_MAPPABLE ? mappable[n].name : "";
}

const char *pad_code_name(unsigned code)
{
	static const char *const known[16] = {
		"Guide", "?", "?", "LT", "RT", "LB", "RB", "Y",
		"B", "A", "X", "Select", "L3", "R3", "Start", "?",
	};
	static char buf[16];
	int i;

	for (i = 0; i < 32; i++)
		if (code == (1u << i))
			break;
	if (i >= 32)
		return "-";
	if (i < 16)
		return known[i];
	snprintf(buf, sizeof(buf), "Button %d", i - 16 + 1);
	return buf;
}

void pad_map_reset(int player)
{
	int n;

	if (player < 0 || player >= PAD_PLAYERS)
		return;
	s_map_ready = 1;
	for (n = 0; n < PAD_NUM_MAPPABLE; n++)
		s_map[player][n] = mappable[n].def;
}

void pad_map_set(int player, int n, unsigned code)
{
	int i;

	map_init();
	if (player < 0 || player >= PAD_PLAYERS || n < 0 || n >= PAD_NUM_MAPPABLE)
		return;
	for (i = 0; i < PAD_NUM_MAPPABLE; i++)
		s_map[player][i] &= ~code;
	s_map[player][n] = code;
}

void pad_map_load(int player, int n, unsigned codes)
{
	map_init();
	if (player < 0 || player >= PAD_PLAYERS || n < 0 || n >= PAD_NUM_MAPPABLE)
		return;
	s_map[player][n] = codes;
}

unsigned pad_map_get(int player, int n)
{
	map_init();
	if (player < 0 || player >= PAD_PLAYERS || n < 0 || n >= PAD_NUM_MAPPABLE)
		return 0;
	return s_map[player][n];
}

int pad_connected(int idx)
{
	struct circle_pad pad;

	circle_pad_get(idx, &pad);
	return pad.connected;
}

unsigned pad_raw(int idx)
{
	struct circle_pad pad;

	circle_pad_get(idx, &pad);
	if (!pad.connected)
		return 0;
	if (pad.known)
		return pad.buttons & 0xFFFF;
	return (pad.buttons & 0xFFFF) << 16;
}

unsigned gamepad_read(int idx)
{
	struct circle_pad pad;
	unsigned keys = 0, raw;
	int player = idx < PAD_PLAYERS ? idx : PAD_PLAYERS - 1;
	int n;

	map_init();
	circle_pad_get(idx, &pad);
	if (!pad.connected)
		return 0;

	if (pad.up)    keys |= PAD_UP;
	if (pad.down)  keys |= PAD_DOWN;
	if (pad.left)  keys |= PAD_LEFT;
	if (pad.right) keys |= PAD_RIGHT;

	raw = pad.known ? (pad.buttons & 0xFFFF) : (pad.buttons & 0xFFFF) << 16;
	for (n = 0; n < PAD_NUM_MAPPABLE; n++)
		if (raw & s_map[player][n])
			keys |= mappable[n].bit;

	if (pad.known && (pad.buttons & CB_GUIDE))
		keys |= PAD_MENU;

	return keys;
}

unsigned gamepad_read_any(void)
{
	return gamepad_read(0) | gamepad_read(1);
}
