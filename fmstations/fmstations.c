// FM STATIONS: finds the FM broadcast stations (87.5 - 108 MHz) and keeps them in a list with their names.
//
// Screens: 1 list, 2 play, 3 search, 4 name.
// The search goes over the whole band and adds the new stations; those already there keep their name and star.
// The name comes from the station itself (RDS) when the signal is good; one typed by hand always wins.
// It opens on the last station at the last volume (the same ones the system's FM RADIO app keeps).
//
// PTT closes the app, as in the others. The list is in the app's own storage, saved at most once every 5 seconds: leaving
// sooner, the app waits.
//
// Built on Open UV-5R Mini by MegaTheLEGEND: https://github.com/MegaTheLEGEND/Open-UV5R-Mini
#include <stddef.h>
#include "app/userapp.h"
#include "app/bcast.h"
#include "driver/system.h"
#include "platform/jl_sdk/fmrx.h"
#include "radio/radio.h"
#include "radio/rds.h"
#include "ui/textentry.h"

#define APP_VERSION "1.0"
#define APP_AUTHOR  "@sandrexx"
#define APP_NEEDS   "SYS_FEATURE_INPUT"

#define LOW     875u                        /* tenths of a MHz */
#define HIGH    1080u
#define MAXR    40u
#define NAMELEN 12u
#define ROWS    8u
#define STORE_KEY 0x52464D31u               /* "RFM1" */
#define SAVE_MS 5200u                       /* the system accepts one every 5 seconds */
#define NAME_MS 6000u                       /* in the search, how long to wait for a name */
#define GREEN_BAR RGB565(0, 110, 45)
#ifndef RGB565
#define RGB565(r, g, b) ((uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | (b) >> 3))
#endif

enum { P_START, P_LIST, P_PLAY, P_SCAN, P_NAMES, P_EDIT, P_ERROR };
enum { STAR = 1, OWN = 2 };                 /* OWN: name typed by hand */

typedef struct {
	uint16_t f;                         /* tenths of a MHz */
	uint8_t  flags;
	char     name[NAMELEN + 1];
} Station_t;

static struct {
	uint8_t   n, r[3];
	Station_t s[MAXR];
} s_d;

static const InputFeature_t   *s_in;
static const StorageFeature_t *s_store;
static uint8_t  s_maxr;                     /* how many fit in the app's space */
static uint8_t  s_phase, s_back;
static bool     s_full, s_changed, s_drawn, s_ok, s_probe;
static bool     s_dirty, s_exit;
static uint32_t s_saved_at;
static bool     s_saved_once;

static uint16_t s_f;                        /* the tuned frequency */
static uint8_t  s_vol;
static uint8_t  s_sel, s_top;
static uint32_t s_typed;                    /* frequency being typed */
static uint8_t  s_digits;
static uint32_t s_typed_at;

static int      s_level;                    /* 0-12 */
static bool     s_stereo;
static uint32_t s_level_at, s_hint_at;
static bool     s_hint2;
static char     s_ps[9];                    /* the name coming in, and since when it is the same */
static uint32_t s_ps_at;
static uint8_t  s_rt_off;
static uint32_t s_rt_at;
static volatile bool s_rds_new;

static uint16_t s_scan_f;                   /* search: the frequency being tried, and the two before */
static bool     s_hit1, s_hit2;
static int      s_r1, s_r2;
static uint8_t  s_found, s_ask;
static uint32_t s_ask_at;
static uint16_t s_was;                      /* where we were before the search */
static uint16_t s_last[2];                  /* the last ones found */

static TextEntry_t s_te;
static char     s_edit[NAMELEN + 1];
static uint16_t s_edit_f;

static uint16_t s_del;                      /* = pressed once on this station */
static const char *s_note;
static uint32_t s_note_at;

/* ------------------------------------------------------------------------------------------ list */
static unsigned len(const char *t)
{
	unsigned n = 0;

	while (t[n])
		n++;
	return n;
}

static int find(uint16_t f)
{
	for (unsigned i = 0; i < s_d.n; i++)
		if (s_d.s[i].f == f)
			return (int)i;
	return -1;
}

static void dirty(void) { s_dirty = true; }

/* in its place, in order of frequency; -1: list full */
static int add(uint16_t f)
{
	int at = find(f);
	unsigned i;

	if (at >= 0)
		return at;
	if (s_d.n >= s_maxr)
		return -1;
	for (i = s_d.n; i && s_d.s[i - 1].f > f; i--)
		s_d.s[i] = s_d.s[i - 1];
	memset(&s_d.s[i], 0, sizeof s_d.s[i]);
	s_d.s[i].f = f;
	s_d.n++;
	dirty();
	return (int)i;
}

static void del(unsigned at)
{
	for (; at + 1u < s_d.n; at++)
		s_d.s[at] = s_d.s[at + 1];
	s_d.n--;
	dirty();
}

static void load(void)
{
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1);
	uint32_t cap = APPDATA_MAX, got;

	s_d.n = 0;
	s_store = st && st->size >= offsetof(StorageFeature_t, save) + sizeof(st->save) ? st : 0;
	if (s_store && s_store->rev >= 2 && s_store->size >= sizeof(StorageFeature_t))
		cap = s_store->capacity();
	if (!cap)                               /* app installed without storage: it works but does not remember */
		s_store = 0;
	cap = cap > 4u ? (cap - 4u) / sizeof(Station_t) : MAXR;
	s_maxr = (uint8_t)(cap > MAXR ? MAXR : cap);
	if (!s_store)
		return;
	got = s_store->load(STORE_KEY, &s_d, sizeof s_d);
	if (got < 4u || s_d.n > s_maxr || got < 4u + s_d.n * sizeof(Station_t))
		s_d.n = 0;
	for (unsigned i = 0; i < s_d.n; i++) {
		s_d.s[i].name[NAMELEN] = 0;
		if (s_d.s[i].f < LOW || s_d.s[i].f > HIGH)
			s_d.n = 0;                  /* not our data */
	}
}

static void note(const char *t)
{
	s_note = t;
	s_note_at = gAppsUptimeMs;
	s_changed = true;
}

static bool save_now(void)
{
	bool ok = s_store && s_store->save(STORE_KEY, &s_d, 4u + s_d.n * sizeof(Station_t));

	s_saved_at = gAppsUptimeMs;
	s_saved_once = true;
	return ok;
}

static void save_tick(void)
{
	static uint8_t tries;

	if (!s_dirty) {
		tries = 0;
		return;
	}
	if (s_saved_once && gAppsUptimeMs - s_saved_at < SAVE_MS)
		return;
	if (save_now() || ++tries >= (s_exit ? 2u : 3u)) {   /* leaving: the first failure may just be "too soon" */
		if (tries >= 3u)
			note("COULD NOT SAVE");
		s_dirty = false;
		tries = 0;
	}
}

/* ------------------------------------------------------------------------------------------ receiver */
static void idle_rds(void)                      /* between ticks: catches more data */
{
	if (s_ok && RDS_Poll())
		s_rds_new = true;
}

static void tune(uint16_t f)
{
	s_f = f;
	s_ps[0] = 0;
	s_ps_at = gAppsUptimeMs;
	s_rt_off = 0;
	s_level = 0;
	s_stereo = false;
	s_level_at = gAppsUptimeMs;
	(void)FMRX_Tune(f * 100u);
}

static char clean(char c)
{
	if (c >= 'a' && c <= 'z')
		return (char)(c - 32);
	return c >= ' ' && c <= '_' ? c : ' ';
}

/* the RDS name without spaces around it; false: not there yet */
static bool rds_name(char out[9])
{
	const RdsInfo_t *r = RDS_Info();
	unsigned a = 0, n = 8, i;

	out[0] = 0;
	if (!r->pi)
		return false;
	while (a < 8 && clean(r->ps[a]) == ' ')
		a++;
	while (n > a && clean(r->ps[n - 1]) == ' ')
		n--;
	for (i = 0; a < n; i++, a++)
		out[i] = clean(r->ps[a]);
	out[i] = 0;
	return i > 1;
}

static bool same(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

/* true when the incoming name has been steady for ms milliseconds (it arrives two letters at a time) */
static bool name_steady(uint32_t ms)
{
	char now[9];

	if (!rds_name(now)) {
		s_ps_at = gAppsUptimeMs;
		return false;
	}
	if (!same(now, s_ps)) {
		Put(s_ps, now);
		s_ps_at = gAppsUptimeMs;
		return false;
	}
	return gAppsUptimeMs - s_ps_at >= ms;
}

static void learn(uint32_t ms)
{
	int at = find(s_f);

	if (at < 0 || s_d.s[at].name[0] || !name_steady(ms))
		return;
	Put(s_d.s[at].name, s_ps);
	dirty();
	s_changed = true;
}

static void show(uint8_t phase)
{
	s_phase = phase;
	s_full = s_changed = true;
	s_note = 0;
	s_del = 0;
	s_digits = 0;
	s_hint2 = false;
	s_hint_at = gAppsUptimeMs;
}

static void select(int at)
{
	if (at < 0)
		at = 0;
	s_sel = (uint8_t)at;
	if (s_sel < s_top)
		s_top = s_sel;
	if (s_sel >= s_top + ROWS)
		s_top = (uint8_t)(s_sel - ROWS + 1);
	if (s_top && s_top + ROWS > s_d.n)
		s_top = (uint8_t)(s_d.n > ROWS ? s_d.n - ROWS : 0);
}

static void to_list(void)
{
	select(find(s_f));
	show(P_LIST);
}

static void play(uint16_t f)
{
	tune(f);
	show(P_PLAY);
}

/* the next (1) or previous (-1) station in the list; stars: only the starred ones */
static void step(int dir, bool stars)
{
	int i, at = -1, n = s_d.n;

	if (!n) {
		note("THE LIST IS EMPTY");
		return;
	}
	for (i = 0; i < n; i++)
		if (dir > 0 ? s_d.s[i].f > s_f : s_d.s[n - 1 - i].f < s_f) {
			at = dir > 0 ? i : n - 1 - i;
			break;
		}
	if (at < 0)
		at = dir > 0 ? 0 : n - 1;
	for (i = 0; stars && i < n && !(s_d.s[at].flags & STAR); i++)
		at = (at + dir + n) % n;
	if (stars && !(s_d.s[at].flags & STAR)) {
		note("NO STARRED STATION");
		return;
	}
	if (s_d.s[at].f != s_f || find(s_f) < 0)
		play(s_d.s[at].f);
}

/* ------------------------------------------------------------------------------------------ search */
static void scan_start(void)
{
	s_was = s_f;
	s_scan_f = LOW;
	s_hit1 = s_hit2 = false;
	s_r1 = s_r2 = 0;
	s_found = 0;
	s_last[0] = s_last[1] = 0;
	FMRX_SetVolume(0);
	show(P_SCAN);
}

static void scan_end(void)
{
	FMRX_SetVolume(s_vol);
	if (find(s_was) < 0 && s_d.n)
		s_was = s_d.s[0].f;
	tune(s_was);
	to_list();
	if (s_d.n >= s_maxr)
		note("THE LIST IS FULL");
	else if (!s_found)
		note("NO NEW STATION");
}

/* a strong station is also heard 0.1 MHz beside it: of two neighbours the stronger one counts */
static void scan_tick(void)
{
	bool hit = false;
	int r = 0;

	if (s_scan_f <= HIGH) {
		s_f = s_scan_f;
		/* the system tells a station from noise only this way: start from LOW, then go on (0) */
		hit = FMRX_Seek(s_scan_f * 100u, s_scan_f == LOW ? LOW * 100u : 0u);
		r = FMRX_Rssi();
	}
	if (s_hit1 && (!s_hit2 || s_r1 > s_r2) && (!hit || s_r1 >= r)) {
		uint16_t f = (uint16_t)(s_scan_f - 1u);

		if (find(f) < 0 && add(f) >= 0) {
			s_found++;
			s_last[1] = s_last[0];
			s_last[0] = f;
		}
	}
	s_hit2 = s_hit1;
	s_r2 = s_r1;
	s_hit1 = hit;
	s_r1 = r;
	s_changed = true;
	if (s_scan_f++ > HIGH) {                /* end of the band: now the names */
		s_ask = 0;
		s_ask_at = 0;
		show(P_NAMES);
	}
}

static void names_tick(void)
{
	while (s_ask < s_d.n && s_d.s[s_ask].name[0] && !s_ask_at)
		s_ask++;
	if (s_ask >= s_d.n) {
		scan_end();
		return;
	}
	if (!s_ask_at) {
		tune(s_d.s[s_ask].f);
		s_ask_at = gAppsUptimeMs | 1u;
		s_changed = true;
		return;
	}
	learn(1200);
	if (s_d.s[s_ask].name[0] || gAppsUptimeMs - s_ask_at > NAME_MS
	    || (gAppsUptimeMs - s_ask_at > 2500u && !RDS_Info()->pilot)) {   /* no stereo pilot, no name */
		s_ask++;
		s_ask_at = 0;
		s_changed = true;
	}
}

/* ------------------------------------------------------------------------------------------ drawing */
static char *mhz(char *b, uint32_t f)
{
	b = Put(PutInt(b, (int)(f / 10u)), ".");
	*b++ = (char)('0' + f % 10u);
	*b = 0;
	return b;
}

static void centre(const char *t, int y, uint16_t color)
{
	char b[24];
	unsigned n = len(t), w = (n & 1u) ? 21u : 20u, i = 0;

	for (; i < (w - n) / 2u; i++)
		b[i] = ' ';
	Put(b + i, t);
	UI_PrintPadded(b, w == 21u ? 1 : 4, (uint8_t)y, color, COLOR_BG, (uint8_t)w);
}

static void centre_big(const char *t, int y, uint16_t color, unsigned k)
{
	unsigned n = len(t);

	ST7735S_FillRect(0, (uint8_t)y, LCD_WIDTH, (uint8_t)(8u * k), COLOR_BG);
	if (n * 6u * k <= 121u + k)
		UI_PrintString(t, (uint8_t)((128u - 6u * k * n + k) / 2u), (uint8_t)y, color, COLOR_BG, (uint8_t)k);
	else
		centre(t, y + 4, color);
}

static void right(const char *b, int y, uint16_t fg, uint16_t bg)
{
	UI_PrintString(b, (uint8_t)(126u - 6u * len(b)), (uint8_t)y, fg, bg, 1);
}

static void draw_list(void)
{
	char b[24];

	PutInt(Put(PutInt(b, s_d.n ? s_sel + 1 : 0), "/"), s_d.n);
	if (s_full) {
		Clear("FM STATIONS", b);
		Print(9, "# SEARCH    EXIT QUIT", COLOR_WARN);
	} else
		UI_TitleBar("FM STATIONS", b);
	if (!s_d.n) {
		ST7735S_FillRect(0, 14, LCD_WIDTH, 88, COLOR_BG);
		centre("THE LIST IS EMPTY", 40, COLOR_TEXT);
		centre("PRESS # TO SEARCH", 56, COLOR_INFO);
	}
	for (unsigned r = 0; r < ROWS && s_d.n; r++) {
		unsigned i = s_top + r, y = 16 + 11 * r;
		bool sel = i == s_sel;
		uint16_t bg = sel ? COLOR_ACCENT : COLOR_BG;
		const Station_t *t = &s_d.s[i];

		ST7735S_FillRect(0, (uint8_t)(y - 2), LCD_WIDTH, 11, bg);
		if (i >= s_d.n)
			continue;
		if (t->flags & STAR)
			UI_PrintString("*", 2, (uint8_t)y, sel ? COLOR_TEXT : COLOR_WARN, bg, 1);
		UI_PrintString(t->name[0] ? t->name : "NO NAME", 14, (uint8_t)y,
		               sel ? COLOR_TEXT : t->f == s_f ? COLOR_RX : t->name[0] ? COLOR_TEXT : COLOR_DIM, bg, 1);
		mhz(b, t->f);
		right(b, (int)y, sel ? COLOR_TEXT : COLOR_INFO, bg);
	}
	Print(8, s_note ? s_note : !s_d.n ? "" : s_hint2 ? "0 NAME       = DELETE" : "MENU PLAY     * STAR",
	      s_note ? COLOR_WARN : COLOR_DIM);
}

static void draw_text(void)                     /* the radio text line; scrolls when it is long */
{
	const char *rt = RDS_Info()->rt;
	char b[22];
	unsigned n = 64, i;

	while (n && clean(rt[n - 1]) == ' ')
		n--;
	if (n <= 21u) {
		for (i = 0; i < n; i++)
			b[i] = clean(rt[i]);
		b[i] = 0;
		s_rt_off = 0;
		centre(b, 76, COLOR_INFO);
		return;
	}
	for (i = 0; i < 21u; i++) {
		unsigned k = (s_rt_off + i) % (n + 3u);

		b[i] = k < n ? clean(rt[k]) : ' ';
	}
	b[21] = 0;
	UI_PrintPadded(b, 1, 76, COLOR_INFO, COLOR_BG, 21);
	if (gAppsUptimeMs - s_rt_at >= 350u) {
		s_rt_at = gAppsUptimeMs;
		s_rt_off = (uint8_t)((s_rt_off + 1u) % (n + 3u));
	}
}

static void draw_level(void)
{
	ST7735S_FillRect(0, 0, LCD_WIDTH, 11, GREEN_BAR);
	UI_PrintString("ON AIR", 2, 2, COLOR_TEXT, GREEN_BAR, 1);
	if (s_stereo)
		right("ST", 2, COLOR_TEXT, GREEN_BAR);
	for (int k = 0; k < 12; k++)
		ST7735S_FillRect((uint8_t)(5 + 10 * k), 65, 8, 7, k < s_level ? COLOR_RX : COLOR_FAINT);
}

static void draw_play(void)
{
	char b[24];
	int at = find(s_f);

	if (s_full) {
		Clear("", "");
		draw_level();
		Print(9, "*/# VOLUME  EXIT LIST", COLOR_DIM);
	}
	centre_big(at >= 0 && s_d.s[at].name[0] ? s_d.s[at].name : at >= 0 ? "NO NAME" : "NEW", 18,
	           at >= 0 && s_d.s[at].name[0] ? COLOR_TEXT : COLOR_DIM, 2);
	if (s_digits) {
		Put(PutInt(b, (int)s_typed), "_");
		centre_big(b, 38, COLOR_WARN, 3);
	} else {
		mhz(b, s_f);
		centre_big(b, 38, COLOR_RX, 3);
	}
	PutInt(Put(b, "VOLUME "), s_vol);
	centre(b, 88, COLOR_DIM);
	Print(8, s_note ? s_note : at < 0 ? "MENU ADD TO THE LIST" : s_hint2 ? "MENU NAME   A/B STARS" : "UP/DN CHANGE STATION",
	      s_note || at < 0 ? COLOR_WARN : COLOR_DIM);
}

static void draw_scan(void)
{
	char b[24];
	bool names = s_phase == P_NAMES;
	unsigned pct = names ? (s_d.n ? 100u * s_ask / s_d.n : 100u)
	                     : 100u * ((s_scan_f > HIGH ? HIGH : s_scan_f) - LOW) / (HIGH - LOW);
	unsigned w = 120u * pct / 100u;

	Put(PutInt(b, (int)pct), "%");
	if (s_full) {
		Clear(names ? "NAMES" : "SEARCH", b);
		Print(9, names ? "EXIT ENOUGH" : "EXIT STOP", COLOR_WARN);
	} else
		UI_TitleBar(names ? "NAMES" : "SEARCH", b);
	mhz(b, s_f);
	centre_big(b, 20, COLOR_TEXT, 3);
	if (w)
		ST7735S_FillRect(4, 48, (uint8_t)w, 6, COLOR_ACCENT);
	if (w < 120u)
		ST7735S_FillRect((uint8_t)(4u + w), 48, (uint8_t)(120u - w), 6, COLOR_FAINT);
	PutInt(Put(b, names ? "STATIONS " : "NEW "), names ? s_d.n : s_found);
	centre(b, 58, COLOR_RX);
	for (unsigned k = 0; k < 2; k++) {
		int at = -1;

		if (names)
			at = (int)s_ask - 1 - (int)k;
		else if (s_last[k])
			at = find(s_last[k]);
		ST7735S_FillRect(0, (uint8_t)(72 + 11 * k), LCD_WIDTH, 8, COLOR_BG);
		if (at < 0 || at >= s_d.n)
			continue;
		UI_PrintString(s_d.s[at].name[0] ? s_d.s[at].name : "NO NAME", 2, (uint8_t)(72 + 11 * k),
		               s_d.s[at].name[0] ? COLOR_TEXT : COLOR_DIM, COLOR_BG, 1);
		mhz(b, s_d.s[at].f);
		right(b, (int)(72 + 11 * k), COLOR_INFO, COLOR_BG);
	}
}

static void draw_edit(void)
{
	char b[24];

	if (s_full) {
		mhz(b, s_edit_f);
		Clear("NAME", b);
		Print(5, " 2 ABC  3 DEF  4 GHI", COLOR_DIM);
		Print(6, " 5 JKL  6 MNO  7 PQRS", COLOR_DIM);
		Print(7, " 8 TUV  9 WXYZ 0 _", COLOR_DIM);
		Print(8, "* DELETE LETTER", COLOR_DIM);
		Print(9, "MENU SAVE  EXIT LEAVE", COLOR_WARN);
		ST7735S_FillRect(4, 54, 120, 2, COLOR_ACCENT);
	}
	centre(s_te.numbers ? "NUMBERS   # LETTERS" : "LETTERS   # NUMBERS", 18, COLOR_DIM);
	TEXT_Line(&s_te, b, NAMELEN + 1u);
	centre_big(b, 36, COLOR_TEXT, 2);
}

/* ------------------------------------------------------------------------------------------ keys */
static void edit(uint16_t f, uint8_t back)
{
	int at = find(f);

	Put(s_edit, at >= 0 ? s_d.s[at].name : "");
	s_edit_f = f;
	s_back = back;
	show(P_EDIT);
	TEXT_Start(&s_te, s_edit, NAMELEN, TEXT_NAME);
}

static void key_edit(KEY_Code_t k)
{
	TextResult_t r = TEXT_Key(&s_te, k, gAppsUptimeMs);

	s_changed = true;
	if (r == TEXT_EDITING)
		return;
	if (r == TEXT_DONE) {
		int at = add(s_edit_f);

		if (at >= 0) {
			unsigned n = len(s_edit);

			while (n && s_edit[n - 1] == ' ')
				s_edit[--n] = 0;
			Put(s_d.s[at].name, s_edit);
			s_d.s[at].flags = (uint8_t)((s_d.s[at].flags & ~OWN) | (n ? OWN : 0));   /* empty: back to the station's own name */
			dirty();
		}
		select(find(s_edit_f));
		show(s_back);
		note(at >= 0 ? "SAVED" : "THE LIST IS FULL");
		return;
	}
	show(s_back);
}

static void volume(int d)
{
	int v = s_vol + d;

	s_vol = (uint8_t)(v < 0 ? 0 : v > 15 ? 15 : v);
	FMRX_SetVolume(s_vol);
	s_changed = true;
}

static void typed_done(void)
{
	uint32_t v = s_typed;

	s_digits = 0;
	s_changed = true;
	if (v >= 88u && v <= 108u)
		v *= 10u;
	if (v < LOW || v > HIGH)
		note("ONLY 87.5 TO 108");
	else
		play((uint16_t)v);
}

static void key_play(KEY_Code_t k)
{
	int d = KEY_Digit(k);

	if (d >= 0) {
		s_typed = s_digits ? s_typed * 10u + (uint32_t)d : (uint32_t)d;
		s_typed_at = gAppsUptimeMs;
		s_changed = true;
		if (++s_digits >= 4u || (s_digits == 3u && s_typed / 100u != 1u))
			typed_done();
	} else if (s_digits && k == KEY_ACT_MENU)
		typed_done();
	else if (s_digits && k == KEY_ACT_EXIT) {
		s_digits = 0;
		s_changed = true;
	} else if (k == KEY_ACT_EXIT)
		to_list();
	else if (k == KEY_ACT_MENU)
		edit(s_f, P_PLAY);
	else if (k == KEY_ACT_UP || k == KEY_ACT_DOWN)
		step(k == KEY_ACT_UP ? 1 : -1, false);
	else if (k == KEY_ACT_AB)
		step(1, true);
	else if (k == KEY_STAR)
		volume(-1);
	else if (k == KEY_HASH)
		volume(1);
}

static AppsResult_t key_list(KEY_Code_t k)
{
	if (k == KEY_ACT_EXIT) {
		if (!s_dirty || !s_store)
			return APPS_EXIT;
		s_exit = true;                      /* save first */
		note("SAVING...");
		return APPS_STAY;
	}
	if (k == KEY_HASH) {
		scan_start();
		return APPS_STAY;
	}
	if (!s_d.n)
		return APPS_STAY;
	if (k != KEY_EQUALS && s_del) {
		s_del = 0;
		s_note = 0;
	}
	s_changed = true;
	if (k == KEY_ACT_UP)
		select(s_sel ? s_sel - 1 : s_d.n - 1);
	else if (k == KEY_ACT_DOWN)
		select(s_sel + 1 < s_d.n ? s_sel + 1 : 0);
	else if (k == KEY_ACT_MENU)
		play(s_d.s[s_sel].f);
	else if (k == KEY_STAR) {
		s_d.s[s_sel].flags ^= STAR;
		dirty();
	} else if (k == KEY_0)
		edit(s_d.s[s_sel].f, P_LIST);
	else if (k == KEY_EQUALS) {
		if (s_del == s_d.s[s_sel].f) {
			del(s_sel);
			s_del = 0;
			select(s_sel < s_d.n ? s_sel : s_d.n - 1);
			note("DELETED");
		} else {
			s_del = s_d.s[s_sel].f;
			note("= AGAIN TO DELETE");
		}
	}
	return APPS_STAY;
}

static AppsResult_t key(KEY_Code_t k)
{
	if (s_phase == P_ERROR || s_phase == P_START)
		return k == KEY_ACT_EXIT ? APPS_EXIT : APPS_STAY;
	if (s_exit)
		return APPS_STAY;
	if (s_phase == P_LIST)
		return key_list(k);
	if (s_phase == P_PLAY)
		key_play(k);
	else if (s_phase == P_EDIT)
		key_edit(k);
	else if (k == KEY_ACT_EXIT)
		scan_end();
	return APPS_STAY;
}

/* ------------------------------------------------------------------------------------------ app */
static void enter(void)
{
	const InputFeature_t *f = (const InputFeature_t *)SYS_Feature(SYS_FEATURE_INPUT, INPUT_FEATURE_REV);

	s_in = f && f->size >= sizeof(InputFeature_t) && f->claim(INPUT_BIT(KEY_HASH)) ? f : 0;
	load();
	s_vol = APP_FmVolume() <= 15u ? APP_FmVolume() : 8;
	s_f = (uint16_t)(APP_FmKhz() / 100u);
	if (s_f < LOW || s_f > HIGH)
		s_f = s_d.n ? s_d.s[0].f : 1000u;
	s_ok = s_drawn = s_dirty = s_exit = s_saved_once = s_rds_new = false;
	s_sel = s_top = 0;
	show(P_START);
	RADIO_ProbeBegin();                     /* the two-way receiver is silent */
	s_probe = true;
}

static void leave(void)
{
	if (s_ok)                               /* during a search the station from before counts */
		APP_SetFm((s_phase == P_SCAN || s_phase == P_NAMES ? s_was : s_f) * 100u, s_vol);
	if (s_phase == P_EDIT)
		TEXT_End();
	if (s_dirty)
		(void)save_now();
	s_dirty = false;
	s_ok = false;
	gSystemIdle = 0;
	SYSTEM_SetTicksPerSec(0);
	FMRX_Close();
	FMRX_BeepPrepare();                     /* the audio goes back to the key beeps */
	if (s_probe)
		RADIO_ProbeEnd();
	s_probe = false;
	if (s_in)
		s_in->release(INPUT_BIT(KEY_HASH));
	s_in = 0;
}

static void start(void)
{
	if (!s_drawn) {                         /* the text first: switching on takes a moment */
		Clear("FM STATIONS", "");
		Print(4, "SWITCHING ON...", COLOR_DIM);
		s_drawn = true;
		return;
	}
	FMRX_SetVolume(s_vol);
	s_ok = FMRX_Open(s_f * 100u, FMRX_DAC | FMRX_RX | FMRX_FAST);
	if (!s_ok) {
		show(P_ERROR);
		return;
	}
	gSystemIdle = idle_rds;
	if (s_d.n)
		play(s_f);
	else {
		tune(s_f);
		show(P_LIST);
	}
}

/* the strength: from -100 (nothing) to -20; if positive, the old 0-60 scale, like the system's app */
static void level(void)
{
	int r = FMRX_Rssi(), l = r > 0 ? r * 12 / 60 : r < 0 ? (r + 100) * 12 / 80 : 0;

	s_level = l < 0 ? 0 : l > 12 ? 12 : l;
	s_stereo = FMRX_Stereo();
}

static AppsResult_t tick(bool full)
{
	s_full |= full;
	if (s_phase == P_START) {
		start();
		return APPS_STAY;
	}
	if (s_phase == P_ERROR) {
		if (s_full) {
			Clear("FM STATIONS", "");
			Print(3, "FM DID NOT SWITCH ON", COLOR_TX);
			Print(5, "SWITCH THE RADIO OFF", COLOR_DIM);
			Print(6, "AND ON, TRY AGAIN", COLOR_DIM);
			Print(9, "EXIT QUIT", COLOR_WARN);
			s_full = false;
		}
		return APPS_STAY;
	}
	BCAST_ClockCheck();                     /* with FM on the clock has to be recalibrated */
	if (s_in) {
		InputEdge_t e[4];
		uint8_t n = s_in->edges(e, 4);

		for (uint8_t i = 0; i < n; i++)
			if (e[i].down && e[i].contact == KEY_HASH)
				(void)key(KEY_HASH);
	}
	if (RDS_Poll())
		s_rds_new = true;
	if (s_note && !s_exit && gAppsUptimeMs - s_note_at > 2500u) {
		s_note = 0;
		s_del = 0;
		s_changed = true;
	}
	if (s_phase == P_SCAN)
		scan_tick();
	else if (s_phase == P_NAMES)
		names_tick();
	else {
		learn(3000);
		save_tick();
		APP_SetFm(s_f * 100u, s_vol);       /* the system saves it once it stays the same */
	}
	if (s_exit && !s_dirty)
		return APPS_EXIT;
	if ((s_phase == P_LIST || s_phase == P_PLAY) && gAppsUptimeMs - s_hint_at > 4000u) {
		s_hint_at = gAppsUptimeMs;
		s_hint2 = !s_hint2;
		s_changed = true;
	}
	if (s_phase == P_PLAY && s_digits && gAppsUptimeMs - s_typed_at > 4000u) {
		s_digits = 0;
		s_changed = true;
	}
	if (s_full || s_changed) {
		if (s_phase == P_LIST)
			draw_list();
		else if (s_phase == P_PLAY)
			draw_play();
		else if (s_phase == P_EDIT)
			draw_edit();
		else
			draw_scan();
		if (s_phase == P_PLAY && s_full)
			draw_text();
		s_full = s_changed = false;
	}
	if (s_phase == P_PLAY) {
		if (gAppsUptimeMs - s_level_at >= 500u) {
			s_level_at = gAppsUptimeMs;
			level();
			draw_level();
		}
		if (s_rds_new || gAppsUptimeMs - s_rt_at >= 350u) {
			s_rds_new = false;
			draw_text();
			if (gAppsUptimeMs - s_rt_at >= 350u)
				s_rt_at = gAppsUptimeMs;
		}
	}
	return APPS_STAY;
}

USER_APP_RX("FM STATIONS", enter, key, tick, leave,
	"MENU    PLAY / NAME\nUP/DN   STATION\nA/B     STARRED ONLY\n*/#     VOLUME\n0-9     FREQUENCY\nLIST:\n#       SEARCH\n*       STAR\n0       NAME\n=       DELETE\nEXIT    LIST / QUIT");
