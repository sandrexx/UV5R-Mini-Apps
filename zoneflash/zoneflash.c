// ZONEFLASH: the zones as colored tiles, each zone's channels with name and frequency. The radio follows the cursor, so you
// hear the highlighted channel, and PTT talks on it with the app open. MENU stays on that channel, EXIT puts all back.
//
// Screens: 1 zones (8 a page), 2 a zone's channels (9 a page). It always opens on the zones, the one in use highlighted.
// The zones are the radio's own (table MMZ1 in the external flash at 0xC000), made on the web page. They are only read: the
// app never writes channels or zones. The chosen zone and channel are saved by the system, as its own menu does.
// PTT uses the channel's own shift, tone and power. From VFO mode it goes to channels; V/M brings the frequency back.
// # changes the colors (nine sets), and the choice is kept.
//
// Built on Open UV-5R Mini by MegaTheLEGEND: https://github.com/MegaTheLEGEND/Open-UV5R-Mini
#include <stddef.h>
#include "app/userapp.h"
#include "driver/extflash.h"

#define APP_VERSION "1.0"
#define APP_AUTHOR  "@sandrexx"
#define APP_NEEDS   "SYS_FEATURE_ZONE"
#define STORE_KEY   0x5A464331u

#define SLOTS   999u
#define MAPLEN  125u                        /* one bit a channel */
#define MAXZ    24u
#define TABLE   0xC000u
#define NAMES   (TABLE + 0x200u)
#define MAPS    (TABLE + 0x400u)
#define TILES   8u                          /* zones a page, two columns */
#define ROWS    9u                          /* channels a page */

#define C_WHITE RGB565(255, 255, 255)
#define C_BLACK RGB565(0, 0, 0)
#define C_TX    RGB565(230, 0, 20)
#define C_HEAR  RGB565(0, 135, 55)
#define C_NOTE  RGB565(255, 225, 0)

/* the color sets: # goes to the next */
typedef struct {
	const char *name;
	uint16_t bg, head, head_text, tile[2], num, tile_text, count, edge, row[2], row_text, freq, sel, sel_text, foot, foot_key;
} Theme_t;

static const Theme_t THEMES[] = {
	{ "MEADOW",
	  RGB565(0, 50, 50), RGB565(0, 170, 110), RGB565(255, 255, 255), RGB565(0, 110, 80), RGB565(0, 100, 130),
	  RGB565(200, 255, 60), RGB565(255, 255, 255), RGB565(200, 255, 60), RGB565(200, 255, 60), RGB565(0, 50, 50),
	  RGB565(0, 75, 75), RGB565(255, 255, 255), RGB565(200, 255, 60), RGB565(200, 255, 60), RGB565(0, 45, 40),
	  RGB565(0, 120, 85), RGB565(255, 255, 255) },
	{ "FIRE",
	  RGB565(60, 0, 0), RGB565(255, 190, 0), RGB565(90, 0, 0), RGB565(190, 20, 0), RGB565(220, 80, 0),
	  RGB565(255, 235, 60), RGB565(255, 255, 255), RGB565(255, 235, 120), RGB565(255, 235, 60), RGB565(60, 0, 0),
	  RGB565(105, 10, 0), RGB565(255, 255, 255), RGB565(255, 215, 60), RGB565(255, 190, 0), RGB565(90, 0, 0),
	  RGB565(190, 20, 0), RGB565(255, 255, 255) },
	{ "NEON",
	  RGB565(0, 0, 0), RGB565(255, 0, 150), RGB565(255, 255, 255), RGB565(70, 0, 90), RGB565(0, 55, 95),
	  RGB565(0, 255, 240), RGB565(255, 120, 220), RGB565(0, 255, 240), RGB565(0, 255, 240), RGB565(0, 0, 0),
	  RGB565(35, 0, 50), RGB565(255, 130, 225), RGB565(0, 255, 240), RGB565(0, 255, 240), RGB565(60, 0, 70),
	  RGB565(70, 0, 90), RGB565(0, 255, 240) },
	{ "ITALY",
	  RGB565(245, 245, 245), RGB565(0, 140, 70), RGB565(255, 255, 255), RGB565(0, 140, 70), RGB565(205, 25, 40),
	  RGB565(255, 255, 255), RGB565(255, 255, 255), RGB565(255, 255, 255), RGB565(20, 20, 20), RGB565(255, 255, 255),
	  RGB565(222, 240, 228), RGB565(0, 90, 45), RGB565(190, 15, 30), RGB565(205, 25, 40), RGB565(255, 255, 255),
	  RGB565(205, 25, 40), RGB565(255, 255, 255) },
	{ "SEA",
	  RGB565(0, 40, 85), RGB565(0, 195, 205), RGB565(0, 35, 75), RGB565(0, 105, 165), RGB565(0, 140, 150),
	  RGB565(255, 215, 120), RGB565(255, 255, 255), RGB565(200, 250, 255), RGB565(255, 125, 95), RGB565(0, 40, 85),
	  RGB565(0, 65, 120), RGB565(255, 255, 255), RGB565(110, 245, 245), RGB565(255, 125, 95), RGB565(50, 10, 20),
	  RGB565(0, 105, 165), RGB565(255, 255, 255) },
	{ "GOLD",
	  RGB565(0, 0, 0), RGB565(225, 170, 30), RGB565(0, 0, 0), RGB565(60, 44, 8), RGB565(38, 38, 42),
	  RGB565(255, 215, 80), RGB565(255, 225, 130), RGB565(255, 255, 255), RGB565(255, 205, 50), RGB565(0, 0, 0),
	  RGB565(38, 30, 8), RGB565(255, 225, 130), RGB565(255, 255, 255), RGB565(225, 170, 30), RGB565(0, 0, 0),
	  RGB565(60, 44, 8), RGB565(255, 215, 80) },
	{ "DAYLIGHT",
	  RGB565(255, 255, 255), RGB565(0, 90, 215), RGB565(255, 255, 255), RGB565(255, 225, 90), RGB565(150, 220, 255),
	  RGB565(200, 20, 30), RGB565(0, 20, 70), RGB565(0, 60, 160), RGB565(200, 20, 30), RGB565(255, 255, 255),
	  RGB565(220, 238, 255), RGB565(0, 20, 70), RGB565(200, 20, 30), RGB565(0, 90, 215), RGB565(255, 255, 255),
	  RGB565(0, 90, 215), RGB565(255, 255, 255) },
	{ "CANDY",
	  RGB565(255, 225, 240), RGB565(235, 60, 140), RGB565(255, 255, 255), RGB565(255, 150, 195), RGB565(195, 165, 250),
	  RGB565(150, 0, 80), RGB565(70, 0, 60), RGB565(110, 0, 90), RGB565(150, 0, 80), RGB565(255, 232, 244),
	  RGB565(238, 218, 255), RGB565(70, 0, 60), RGB565(200, 0, 100), RGB565(120, 235, 195), RGB565(0, 60, 45),
	  RGB565(145, 75, 205), RGB565(255, 255, 255) },
	{ "ARMY",
	  RGB565(32, 38, 18), RGB565(195, 175, 115), RGB565(35, 38, 15), RGB565(80, 92, 42), RGB565(105, 85, 48),
	  RGB565(255, 195, 60), RGB565(245, 235, 200), RGB565(255, 215, 120), RGB565(255, 165, 40), RGB565(32, 38, 18),
	  RGB565(55, 64, 30), RGB565(245, 235, 200), RGB565(255, 205, 95), RGB565(255, 165, 40), RGB565(35, 30, 8),
	  RGB565(80, 92, 42), RGB565(245, 235, 200) },
};
#define NTHEMES (sizeof THEMES / sizeof THEMES[0])
#define T       (&THEMES[s_theme])

enum { E_OK = 0, E_SYSTEM, E_FLASH, E_NONE, E_BAD };
enum { P_READ = 0, P_ZONES, P_CHANS };
enum { A_NO = 0, A_TX, A_REFUSED };

static const ZoneFeature_t *s_z;
static uint8_t  s_err, s_phase;
static bool     s_full, s_changed;
static uint8_t  s_n;
static uint16_t s_count[MAXZ];
static uint8_t  s_live[MAPLEN];
static uint8_t  s_map[MAPLEN];
static uint16_t s_slot;
static uint8_t  s_sel;
static int      s_now, s_now_zone;
static uint16_t s_total, s_csel;
static const InputFeature_t *s_in;          /* to have the # key, usually the F key */
static uint8_t  s_theme;
static bool     s_unsaved;
static uint32_t s_theme_at;
static bool     s_tuned;
static bool     s_was_mr;
static uint8_t  s_air;
static bool     s_open;
static const char *s_note;
static uint32_t s_note_at;

/* ------------------------------------------------------------------------------------------ the zone table */
static uint16_t crc16(uint16_t crc, const uint8_t *p, unsigned n)
{
	while (n--) {
		crc ^= (uint16_t)(*p++ << 8);
		for (int i = 0; i < 8; i++)
			crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
	}
	return crc;
}

/* the same checks as the system's (store/zones.c) */
static uint8_t check_table(void)
{
	uint8_t b[64];
	uint16_t crc, want;
	unsigned count, i;

	EXTFLASH_Read(TABLE, b, 64);
	for (i = 0; i < 64 && b[i] == 0xFF; i++)
		;
	if (i == 64)
		return E_NONE;
	count = b[5];
	if (b[0] != 'M' || b[1] != 'M' || b[2] != 'Z' || b[3] != '1' || b[4] != 1 || count > MAXZ || b[6]
	    || (unsigned)(b[8] | b[9] << 8) != SLOTS)
		return E_BAD;
	want = (uint16_t)(b[62] | b[63] << 8);
	crc = crc16(0, b, 62);
	for (unsigned z = 0; z < count; z++) {
		EXTFLASH_Read(NAMES + 16u * z, b, 16);
		crc = crc16(crc, b, 16);
	}
	for (unsigned z = 0; z < count; z++)
		for (unsigned at = 0; at < 128u; at += 64u) {
			EXTFLASH_Read(MAPS + 128u * z + at, b, 64);
			crc = crc16(crc, b, 64);
		}
	if (crc != want)
		return E_BAD;
	s_n = (uint8_t)count;
	return count ? E_OK : E_NONE;
}

static void members(unsigned zone)
{
	EXTFLASH_Read(MAPS + 128u * zone, s_map, 64);
	EXTFLASH_Read(MAPS + 128u * zone + 64u, s_map + 64, MAPLEN - 64u);
	for (unsigned j = 0; j < MAPLEN; j++)
		s_map[j] &= s_live[j];
}

static unsigned ones(void)
{
	unsigned k = 0;

	for (unsigned n = 0; n < MAPLEN; n++)
		for (uint8_t v = s_map[n]; v; v &= (uint8_t)(v - 1))
			k++;
	return k;
}

static void zone_name(unsigned zone, char b[13])
{
	uint8_t r[16];
	unsigned i = 0;

	EXTFLASH_Read(NAMES + 16u * zone, r, 16);
	for (; i < 12 && r[i] >= 0x20 && r[i] <= 0x7E; i++)
		b[i] = (char)r[i];
	b[i] = 0;
}

static bool on_map(unsigned n) { return s_map[n >> 3] >> (n & 7) & 1u; }

static int slot_of(unsigned k)
{
	for (unsigned n = 0; n < SLOTS; n++)
		if (on_map(n) && !k--)
			return (int)n;
	return -1;
}

/* the radio on the cursor's channel. Nothing is saved until MENU. */
static void tune(void)
{
	int n = slot_of(s_csel);

	if (n < 0)
		return;
	if (!s_tuned) {
		APP_OwnSide();
		APP_HoldSaves(true);
		s_tuned = true;
	}
	APP_TuneChannel(n);                     /* in VFO mode the system keeps the frequency first */
}

static void untune(void)                    /* back as it was before the zone was opened */
{
	if (!s_tuned)
		return;
	if (!s_was_mr)
		APP_SetChannelMode(false);
	else if (s_now >= 0)
		APP_TuneChannel(s_now);
	APP_HoldSaves(false);
	s_tuned = false;
}

static void open_zone(unsigned zone)
{
	members(zone);
	s_total = (uint16_t)ones();
	s_sel = (uint8_t)zone;
	s_csel = 0;
	if (s_now >= 0 && on_map((unsigned)s_now))
		for (unsigned n = 0; n < (unsigned)s_now; n++)
			s_csel += on_map(n);
	s_phase = P_CHANS;
	s_note = 0;
	s_full = true;
	tune();
}

/* which channels exist, a few each tick so the radio never stalls */
static void read_live(void)
{
	Channel_t c;

	for (unsigned k = 0; k < 64 && s_slot < SLOTS; k++, s_slot++)
		if (CHANNEL_Load(s_slot, &c))
			s_live[s_slot >> 3] |= (uint8_t)(1u << (s_slot & 7));
	if (s_slot < SLOTS)
		return;
	for (unsigned z = 0; z < s_n; z++) {
		members(z);
		s_count[z] = (uint16_t)ones();
	}
	s_phase = P_ZONES;
	s_full = true;
	if (s_now_zone >= 0)
		s_sel = (uint8_t)s_now_zone;
}

/* ------------------------------------------------------------------------------------------ drawing */
static unsigned len(const char *t)
{
	unsigned n = 0;

	while (t[n])
		n++;
	return n;
}

static void text(const char *t, unsigned x, unsigned y, uint16_t color, uint16_t bg)
{
	UI_PrintString(t, (uint8_t)x, (uint8_t)y, color, bg, 1);
}

/* 145.6375: four decimals, from 10 Hz steps */
static void mhz(char *b, uint32_t f)
{
	b = Put(PutInt(b, (int)(f / 100000u)), ".");
	for (uint32_t d = 10000u; d >= 10u; d /= 10u)
		*b++ = (char)('0' + f / d % 10u);
	*b = 0;
}

static void fill(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t c)
{
	ST7735S_FillRect((uint8_t)x, (uint8_t)y, (uint8_t)w, (uint8_t)h, c);
}

static void right_text(const char *t)
{
	fill(82, 0, 46, 14, T->head);
	text(t, 126u - 6u * len(t), 3, T->head_text, T->head);
}

static void page(const char *title)
{
	fill(0, 0, LCD_WIDTH, 14, T->head);
	fill(0, 14, LCD_WIDTH, 102, T->bg);
	fill(0, 116, LCD_WIDTH, 12, T->foot);
	text(title, 4, 3, T->head_text, T->head);
}

/* the key line (pairs: key, what it does), or a notice */
static void foot(const char *t, uint16_t color, uint16_t bg)
{
	fill(0, 116, LCD_WIDTH, 12, bg);
	text(t, 2, 119, color, bg);
}

static void keys_line(const char *const *k)
{
	unsigned x = 2;

	if (s_air == A_TX) {                    /* where it really transmits */
		const Vfo_t *v = APP_Vfo();
		char b[24];

		mhz(Put(b, "TALKING ON "), v->tx_freq ? v->tx_freq : v->freq);
		foot(b, C_WHITE, C_TX);
		return;
	}
	if (s_air == A_REFUSED) {
		const char *why = APP_TxRefused();

		foot(why ? why : "NO TRANSMIT", C_BLACK, C_NOTE);
		return;
	}
	if (s_note) {
		foot(s_note, C_BLACK, C_NOTE);
		return;
	}
	fill(0, 116, LCD_WIDTH, 12, T->foot);
	for (; k[0]; k += 2) {
		text(k[0], x, 119, T->foot_key, T->foot);
		x += 6u * len(k[0]) + 2u;
		text(k[1], x, 119, C_WHITE, T->foot);
		x += 6u * len(k[1]) + 5u;
	}
}

static void draw_zones(void)
{
	static const char *const K[] = { "1-9", "OPEN", "#", "COLORS", "EXIT", "", 0 };
	unsigned first = s_sel / TILES * TILES;
	char b[24];

	if (s_full) {
		page("ZONEFLASH");
		right_text(APP_Side() == 'B' ? "SIDE B" : "SIDE A");
	}
	for (unsigned i = 0; i < TILES; i++) {
		unsigned z = first + i, x = 1u + 63u * (i & 1u), y = 15u + 25u * (i >> 1), n;
		uint16_t bg = T->tile[((i & 1u) + (i >> 1)) & 1u];

		if (z >= s_n) {
			fill(x, y, 62, 24, T->bg);
			continue;
		}
		n = s_count[z];
		fill(x, y, 62, 24, z == s_sel ? T->edge : bg);
		if (z == s_sel)
			fill(x + 2u, y + 2u, 58, 20, bg);
		if ((int)z == s_now_zone)
			fill(x, y, 3, 24, T->edge);
		PutInt(b, (int)z + 1);
		text(b, x + 4u, y + 3u, T->num, bg);
		Put(PutInt(b, (int)n), " CH");
		if (!n)
			Put(b, "EMPTY");
		text(b, x + 59u - 6u * len(b), y + 3u, T->count, bg);
		zone_name(z, b);
		b[9] = 0;
		text(b, x + 4u, y + 13u, T->tile_text, bg);
	}
	keys_line(K);
}

static void draw_chans(void)
{
	static const char *const K[] = { "MENU", "GO", "*", "PAGE", "EXIT", "", 0 };
	char b[24];
	unsigned first = s_csel / ROWS * ROWS;
	int n = slot_of(first);

	if (s_full) {
		zone_name(s_sel, b);
		page(b);
	}
	PutInt(Put(PutInt(b, s_csel + 1), "/"), s_total);
	right_text(b);
	for (unsigned r = 0; r < ROWS; r++) {
		unsigned y = 15u + 11u * r;
		bool sel = first + r == s_csel;
		uint16_t bg = sel ? s_open ? C_HEAR : T->sel : T->row[r & 1u], ink = s_open ? C_WHITE : T->sel_text;
		Channel_t c;

		if (n < 0 || !CHANNEL_Load((uint16_t)n, &c)) {
			fill(0, y, LCD_WIDTH, 11, T->bg);
			n = -1;
			continue;
		}
		fill(0, y, LCD_WIDTH, 11, bg);
		if (n == s_now)
			fill(0, y, 3, 11, sel ? ink : T->edge);
		if (c.name[0]) {
			Put(b, c.name);
			b[12] = 0;
		} else
			PutInt(Put(b, "CHANNEL "), n + 1);
		text(b, 4, y + 2u, sel ? ink : T->row_text, bg);
		mhz(b, c.rx);
		text(b, 126u - 6u * len(b), y + 2u, sel ? ink : T->freq, bg);
		for (n++; n < (int)SLOTS && !on_map((unsigned)n); n++)
			;
		if (n >= (int)SLOTS)
			n = -1;
	}
	keys_line(K);
}

static void draw_error(void)
{
	static const char *const M[][3] = {
		[E_SYSTEM] = { "OLD SYSTEM", "UPDATE THE RADIO", "ON THE WEB PAGE" },
		[E_FLASH]  = { "MEMORY NOT READ", "SWITCH THE RADIO", "OFF AND ON" },
		[E_NONE]   = { "NO ZONES", "MAKE THEM ON THE WEB", "TOOLS, THEN ZONES" },
		[E_BAD]    = { "BAD ZONE TABLE", "WRITE IT AGAIN ON WEB", "TOOLS, THEN ZONES" },
	};

	page("ZONEFLASH");
	text(M[s_err][0], 4, 36, T->freq, T->bg);
	text(M[s_err][1], 4, 56, T->row_text, T->bg);
	text(M[s_err][2], 4, 68, T->row_text, T->bg);
	text("EXIT QUIT", 2, 119, C_WHITE, T->foot);
}

/* ------------------------------------------------------------------------------------------ the app */
static void note(const char *t)
{
	s_note = t;
	s_note_at = gAppsUptimeMs;
	s_changed = true;
}

/* the color set is kept in the app's own storage; the radio takes one save every 5 seconds */
static void save_theme(void)
{
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1);
	uint32_t v = s_theme;

	if (s_unsaved && (!st || st->save(STORE_KEY, &v, sizeof v) == sizeof v))
		s_unsaved = false;
}

static void next_theme(void)
{
	static char b[24];

	s_theme = (uint8_t)((s_theme + 1u) % NTHEMES);
	PutInt(Put(PutInt(Put(Put(b, T->name), " "), s_theme + 1), "/"), (int)NTHEMES);
	note(b);
	s_theme_at = gAppsUptimeMs;
	s_unsaved = s_full = true;
}

static void enter(void)
{
	const InputFeature_t *in = (const InputFeature_t *)SYS_Feature(SYS_FEATURE_INPUT, INPUT_FEATURE_REV);
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1);
	uint32_t v = 0;
	const ZoneFeature_t *f = (const ZoneFeature_t *)SYS_Feature(SYS_FEATURE_ZONE, ZONE_FEATURE_REV);

	s_in = in && in->size >= sizeof(InputFeature_t) && in->claim(INPUT_BIT(KEY_HASH)) ? in : 0;
	s_theme = st && st->load(STORE_KEY, &v, sizeof v) == sizeof v && v < NTHEMES ? (uint8_t)v : 0;
	s_unsaved = false;
	s_z = f && f->size >= sizeof(ZoneFeature_t) ? f : 0;
	s_phase = P_READ;
	s_full = s_changed = true;
	s_note = 0;
	s_n = s_sel = 0;
	s_slot = 0;
	s_was_mr = APP_ChannelMode();
	s_now = s_was_mr ? APP_Channel() : -1;
	s_tuned = s_open = false;
	s_air = A_NO;
	s_now_zone = -1;
	memset(s_live, 0, sizeof s_live);
	s_err = !s_z ? E_SYSTEM : !gAppsFlashOk ? E_FLASH : check_table();
	if (!s_err && s_now >= 0)
		s_now_zone = (int)s_z->get(APP_Side() == 'B') - 1;
	if (s_now_zone >= (int)s_n)
		s_now_zone = -1;
}

static void leave(void)
{
	untune();
	save_theme();
	if (s_in)
		s_in->release(INPUT_BIT(KEY_HASH));
	s_in = 0;
}

static AppsResult_t go(void)
{
	int n = slot_of(s_csel);

	if (n < 0)
		return APPS_STAY;
	if (!s_z->set(s_sel + 1u)) {
		note("THE RADIO REFUSED");
		return APPS_STAY;
	}
	APP_HoldSaves(false);
	s_tuned = false;                        /* stay here */
	gAppsChannel = n;
	return APPS_CHANNEL;
}

static void try_zone(unsigned z)
{
	if (z >= s_n)
		note("NO SUCH ZONE");
	else if (!s_count[z]) {
		s_sel = (uint8_t)z;
		note("EMPTY ZONE");
	} else
		open_zone(z);
}

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);
	bool back = k == KEY_ACT_EXIT || k == KEY_EQUALS;       /* = that opened it also goes one step back */

	if (s_err || s_phase == P_READ)
		return back ? APPS_EXIT : APPS_STAY;
	if (RADIO_State() == RADIO_TX)           /* nothing changes while you talk */
		return APPS_STAY;
	s_note = 0;
	s_changed = true;
	if (s_phase == P_ZONES) {
		if (back)
			return APPS_EXIT;
		if (d >= 0)
			try_zone(d ? (unsigned)d - 1u : 9u);
		else if (k == KEY_ACT_MENU)
			try_zone(s_sel);
		else if (k == KEY_ACT_UP)
			s_sel = (uint8_t)(s_sel ? s_sel - 1 : s_n - 1);
		else if (k == KEY_ACT_DOWN)
			s_sel = (uint8_t)(s_sel + 1 < s_n ? s_sel + 1 : 0);
		return APPS_STAY;
	}
	if (back) {
		untune();
		s_phase = P_ZONES;
		s_full = true;
		return APPS_STAY;
	}
	if (k == KEY_ACT_MENU)
		return go();
	if (k == KEY_ACT_UP)
		s_csel = (uint16_t)(s_csel ? s_csel - 1 : s_total - 1);
	else if (k == KEY_ACT_DOWN)
		s_csel = (uint16_t)(s_csel + 1 < s_total ? s_csel + 1 : 0);
	else if (k == KEY_STAR) {                                /* the next page, and from the last to the first */
		unsigned next = (s_csel / ROWS + 1u) * ROWS;

		s_csel = (uint16_t)(next < s_total ? next : 0);
	} else
		return APPS_STAY;
	tune();
	return APPS_STAY;
}

static AppsResult_t tick(bool full)
{
	InputEdge_t e[4];
	uint8_t n = s_in ? s_in->edges(e, 4) : 0;

	s_full |= full;
	for (uint8_t i = 0; i < n; i++)
		if (e[i].contact == KEY_HASH && e[i].down && !s_err && s_phase != P_READ && RADIO_State() != RADIO_TX)
			next_theme();
	if (s_unsaved && gAppsUptimeMs - s_theme_at > 1500u && RADIO_State() == RADIO_RX) {
		s_theme_at = gAppsUptimeMs;             /* tried again if the radio says no */
		save_theme();
	}
	if (s_err) {
		if (s_full)
			draw_error();
		s_full = false;
		return APPS_STAY;
	}
	if (s_phase == P_READ) {
		if (s_full) {
			page("ZONEFLASH");
			s_full = false;
		}
		read_live();
		return APPS_STAY;
	}
	{
		RadioState_t st = RADIO_State();
		uint8_t air = st == RADIO_TX ? A_TX : APP_TxRefused() ? A_REFUSED : A_NO;
		bool open = st == RADIO_RX_OPEN;

		if (air != s_air || open != s_open) {
			s_air = air;
			s_open = open;
			s_changed = true;
		}
	}
	if (s_note && gAppsUptimeMs - s_note_at > 2000u) {
		s_note = 0;
		s_changed = true;
	}
	if (s_full || s_changed) {
		if (s_phase == P_ZONES)
			draw_zones();
		else
			draw_chans();
		s_full = s_changed = false;
	}
	return APPS_STAY;
}

static bool own_rx(void) { return true; }

USER_APP_FULL("ZONEFLASH", enter, key, tick, leave, false, true,
	"1-9     OPEN A ZONE\nUP/DN   CHOOSE\nMENU    OPEN / GO\n*       NEXT PAGE\n#       COLORS\nEXIT    BACK\n=       BACK\nPTT     TALK THERE", own_rx);
