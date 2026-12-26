// SCAN ZONE: tick one or more zones and it scans all their channels, stops on a signal and lets you answer with PTT.
//
// It keeps a list of who was heard. Once stopped it stays there: # (or UP / DOWN) goes on.
// Screens: 1 zones, 2 scan, 3 signal, 4 heard.
// The zones are the radio's own (table MMZ1 in the external flash at 0xC000), made on the web page. They are only read:
// the app writes nothing to the memory. Each channel is heard with its own squelch, tone and width.
//
// PTT transmits only while the scan is stopped on a channel, with that channel's frequency, tone and power. While the
// channels pass the app claims both PTTs: the system would otherwise close it and transmit on the main screen's channel.
//
// Built on Open UV-5R Mini by MegaTheLEGEND: https://github.com/MegaTheLEGEND/Open-UV5R-Mini
#include <stddef.h>
#include "app/userapp.h"
#include "driver/bk4819.h"
#include "driver/extflash.h"
#include "store/calib.h"

#define APP_VERSION "1.0"
#define APP_AUTHOR  "@sandrexx"
#define APP_NEEDS   "SYS_FEATURE_INPUT"

#define SLOTS   999u
#define MAPLEN  125u                        /* one bit per channel */
#define MAXZ    24u
#define TABLE   0xC000u
#define NAMES   (TABLE + 0x200u)
#define MAPS    (TABLE + 0x400u)
#define ROWS    7                           /* zones on the screen */
#define HEARD_N 16
#define HEARD_V 4                           /* heard channels on the screen */
#define CLAIMS  (INPUT_BIT(KEY_HASH) | INPUT_PTT)

/* times in milliseconds, on the radio's clock: the app's ticks are not all the same length */
#define T_CHECK 400u                        /* where the signal is strong: the real squelch takes up to 300 ms to open */
#define T_TONE  600u                         /* the same, on a channel with a tone */
#define DRAWN   4u                          /* parts of the scan screen */

/* The sweep looks only at the signal strength, 4 ms a channel, like the system's own (RADIO_ProbeHit); where it is
 * strong it stops and lets the squelch decide. */
#define LOOKS   3u                          /* channels per tick */
#define SETTLE  3200u                       /* microseconds before the reading */
#define OVER    8u                          /* 4 dB above the noise */
#define SURE    24u                         /* 12 dB above the squelch: a signal for sure */
#define NEAR    2500u                       /* 25 kHz: a neighbour channel */

#define GREEN_BAR RGB565(0, 110, 45)
#define RED_BAR   RGB565(170, 0, 0)

enum { E_OK = 0, E_SYSTEM, E_FLASH, E_NONE, E_BAD };
enum { P_READ = 0, P_LIST, P_SCAN, P_SIGNAL, P_HEARD };

typedef struct {
	uint32_t ms;                            /* gAppsUptimeMs of the last time */
	uint16_t ch;
	uint8_t  zone;
} Heard_t;

static const InputFeature_t *s_in;
static uint8_t  s_err, s_phase;
static bool     s_full, s_changed;          /* to draw again: everything, or the parts that change */

static uint8_t  s_n;                        /* how many zones */
static uint16_t s_count[MAXZ];              /* channels in each */
static uint32_t s_on;                       /* ticked zones, one bit each */
static uint8_t  s_sel, s_top;

static uint8_t  s_live[MAPLEN];             /* channels that exist */
static uint8_t  s_skip[MAPLEN];             /* skipped with 0, until the next start */
static uint8_t  s_done[MAPLEN];             /* already heard in this round: a channel in two zones is checked once */
static uint8_t  s_map[MAPLEN];              /* those of the zone in progress */
static uint16_t s_slot;

static bool     s_own;                      /* the receiver is the app's */
static Vfo_t    s_saved;
static Channel_t s_c;                       /* the channel being checked */
static int      s_ch, s_zone;
static uint16_t s_total, s_pos;
static uint8_t  s_draw;
static bool     s_talk;                     /* PTT belongs to the radio: it can transmit */
static bool     s_tx;                       /* transmitting now */
static bool     s_quiet;                    /* the signal has ended */
static uint32_t s_wait, s_level_at, s_drawn_at;
static bool     s_newzone;
static bool     s_sweep;                    /* fast pass over the channels (RADIO_Probe*) */
static uint16_t s_noise[2];                 /* the noise, in eighths: below 300 MHz and above; 0 = not known yet */
static uint16_t s_rssi;                     /* the strength read on the channel being tried */
static uint32_t s_since, s_secs;
static int      s_level;                    /* 0-9, 10-12 = S9+10, +20, +30 */

static Heard_t  s_heard[HEARD_N];
static uint8_t  s_heard_n, s_hsel, s_htop;

static const char *s_note;                  /* a yellow notice for 2 seconds */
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

/* the same checks as the system (store/zones.c) */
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

static void members(unsigned zone, uint8_t m[MAPLEN])
{
	EXTFLASH_Read(MAPS + 128u * zone, m, 64);
	EXTFLASH_Read(MAPS + 128u * zone + 64u, m + 64, MAPLEN - 64u);
	for (unsigned j = 0; j < MAPLEN; j++)
		m[j] &= s_live[j];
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

static unsigned ones(const uint8_t *p)
{
	unsigned k = 0;

	for (unsigned n = 0; n < MAPLEN; n++)
		for (uint8_t v = p[n]; v; v &= (uint8_t)(v - 1))
			k++;
	return k;
}

/* which channels exist, a few per tick so the radio does not stall */
static void read_live(void)
{
	for (unsigned k = 0; k < 64 && s_slot < SLOTS; k++, s_slot++)
		if (CHANNEL_Load(s_slot, &s_c))
			s_live[s_slot >> 3] |= (uint8_t)(1u << (s_slot & 7));
	if (s_slot < SLOTS)
		return;
	for (unsigned z = 0; z < s_n; z++) {
		members(z, s_map);
		s_count[z] = (uint16_t)ones(s_map);
	}
	s_phase = P_LIST;
	s_full = true;
}

/* ------------------------------------------------------------------------------------------ drawing */
static unsigned len(const char *t)
{
	unsigned n = 0;

	while (t[n])
		n++;
	return n;
}

/* a centred line that covers the one before */
static void centre(const char *t, int y, uint16_t color)
{
	char b[24];
	unsigned n = len(t), w = (n & 1u) ? 21u : 20u, i = 0;

	for (; i < (w - n) / 2u; i++)
		b[i] = ' ';
	Put(b + i, t);
	UI_PrintPadded(b, w == 21u ? 1 : 4, (uint8_t)y, color, COLOR_BG, (uint8_t)w);
}

/* big and centred; more than 10 letters do not fit and stay small */
static void centre_big(const char *t, int y, uint16_t color)
{
	unsigned n = len(t);

	ST7735S_FillRect(0, (uint8_t)y, LCD_WIDTH, 16, COLOR_BG);
	if (n <= 10)
		UI_PrintString(t, (uint8_t)((128u - 12u * n) / 2u + 1u), (uint8_t)y, color, COLOR_BG, 2);
	else
		centre(t, y + 4, color);
}

static void note(const char *t)
{
	s_note = t;
	s_note_at = gAppsUptimeMs;
	s_changed = true;
}

static char *channel_name(char *b, const Channel_t *c, int ch)
{
	return c->name[0] ? Put(b, c->name) : PutInt(Put(b, "CHANNEL "), ch + 1);
}

static void draw_list(void)
{
	char b[24], name[13];
	unsigned chosen = 0;

	for (unsigned z = 0; z < s_n; z++)
		chosen += s_on >> z & 1u;
	PutInt(Put(PutInt(b, (int)chosen), "/"), s_n);     /* short: the system draws the battery on the right */
	if (s_full) {
		Clear("SCAN ZONE", b);
		Print(8, "MENU TICK   * ALL", COLOR_DIM);
		Print(9, "# START     EXIT QUIT", COLOR_WARN);
	} else
		UI_TitleBar("SCAN ZONE", b);
	for (unsigned r = 0; r < ROWS; r++) {
		unsigned z = s_top + r, y = 16 + 11 * r, n;
		bool sel = z == s_sel, on = s_on >> z & 1u;
		uint16_t bg = sel ? COLOR_ACCENT : COLOR_BG, fg = sel || on ? COLOR_TEXT : COLOR_DIM;
		char *p = b;

		ST7735S_FillRect(0, (uint8_t)(y - 2), LCD_WIDTH, 11, bg);
		if (z >= s_n)
			continue;
		ST7735S_FillRect(3, (uint8_t)y, 7, 7, sel ? COLOR_TEXT : COLOR_DIM);
		ST7735S_FillRect(4, (uint8_t)(y + 1), 5, 5, bg);
		if (on)
			ST7735S_FillRect(5, (uint8_t)(y + 2), 3, 3, sel ? COLOR_TEXT : COLOR_RX);
		zone_name(z, name);
		p = Put(p, name);
		while (p < b + 14)
			*p++ = ' ';
		n = s_count[z];
		*p++ = n > 99 ? (char)('0' + n / 100) : ' ';
		*p++ = n > 9 ? (char)('0' + n / 10 % 10) : ' ';
		*p++ = (char)('0' + n % 10);
		*p = 0;
		UI_PrintString(b, 14, (uint8_t)y, fg, bg, 1);
	}
	Print(7, s_note ? s_note : "", COLOR_WARN);
}

/* one part per tick: drawing it all at once would slow the scan */
static void draw_scan(void)
{
	char b[24];

	if (s_full) {
		Put(PutInt(b, s_total), " CH");
		Clear("SCANNING", b);
		Print(9, "EXIT STOP", COLOR_DIM);
		s_newzone = s_changed = true;
		s_draw = 0;
		s_full = false;
		return;
	}
	if (s_changed) {
		centre(s_note ? s_note : "", 104, COLOR_WARN);
		s_changed = false;
		return;
	}
	if (s_draw == 0 && s_newzone) {
		unsigned at = 0, all = 0;

		for (unsigned z = 0; z < s_n; z++)
			if (s_on >> z & 1u) {
				all++;
				if ((int)z <= s_zone)
					at++;
			}
		zone_name((unsigned)s_zone, b);
		centre_big(b, 20, COLOR_INFO);
		PutInt(Put(PutInt(Put(b, "ZONE "), (int)at), " OF "), (int)all);
		centre(b, 40, COLOR_DIM);
		s_newzone = false;
	} else if (s_draw == 1) {
		channel_name(b, &s_c, s_ch);
		centre(b, 56, COLOR_TEXT);
	} else if (s_draw == 2) {
		APPS_FormatMhz(b, s_c.rx);
		centre(b, 68, COLOR_DIM);
	} else if (s_draw == DRAWN - 1) {
		unsigned w = s_total ? 120u * s_pos / s_total : 0;

		if (w > 120u)
			w = 120u;
		if (w)
			ST7735S_FillRect(4, 84, (uint8_t)w, 6, COLOR_ACCENT);
		if (w < 120u)
			ST7735S_FillRect((uint8_t)(4u + w), 84, (uint8_t)(120u - w), 6, COLOR_FAINT);
		PutInt(Put(PutInt(Put(b, "CHANNEL "), s_pos), " OF "), s_total);
		centre(b, 94, COLOR_DIM);
	} else if (s_draw >= DRAWN) {
		if (gAppsUptimeMs - s_drawn_at >= 120u) {      /* the passing channel, about 8 times a second */
			s_drawn_at = gAppsUptimeMs;
			s_draw = 0;
		}
		return;
	}
	s_draw++;
}

/* the level in S points: S9 = -93 dBm, 6 dB each */
static int level_now(void)
{
	int dbm = (int)RADIO_Rssi() / 2 - 160, s;

	if (RADIO_State() != RADIO_RX_OPEN)
		return 0;
	if (dbm >= -83)
		return dbm >= -63 ? 12 : dbm >= -73 ? 11 : 10;
	s = (dbm + 147) / 6;
	return s < 1 ? 1 : s > 9 ? 9 : s;
}

static void draw_signal(void)
{
	char b[24], *p = b;
	bool open = RADIO_State() == RADIO_RX_OPEN;
	uint16_t bar = s_tx ? RED_BAR : open ? GREEN_BAR : COLOR_BAR;

	if (s_full) {
		Clear("", "");
		zone_name((unsigned)s_zone, b);
		centre(b, 16, COLOR_INFO);
		channel_name(b, &s_c, s_ch);
		centre_big(b, 28, COLOR_TEXT);
		APPS_FormatMhz(b, s_c.rx);
		centre_big(b, 48, COLOR_RX);
		Print(8, "# SCAN ON", COLOR_WARN);
		Print(9, "0 SKIP      EXIT STOP", COLOR_DIM);
	}
	ST7735S_FillRect(0, 0, LCD_WIDTH, 11, bar);
	UI_PrintString(s_tx ? "TRANSMIT" : open ? "SIGNAL!" : "STOPPED HERE", 2, 2, COLOR_TEXT, bar, 1);
	*p++ = 'S';
	p = PutInt(p, s_level > 9 ? 9 : s_level);
	if (s_level > 9)
		p = PutInt(Put(p, "+"), (s_level - 9) * 10);
	if (open)
		UI_PrintString(b, (uint8_t)(126 - 6 * (p - b)), 2, COLOR_TEXT, bar, 1);
	for (int k = 0; k < 12; k++)
		ST7735S_FillRect((uint8_t)(5 + 10 * k), 68, 8, 9, k < s_level ? COLOR_RX : COLOR_FAINT);
	p = PutInt(Put(b, "LISTENING "), (int)(s_secs / 60u));
	*p++ = ':';
	*p++ = (char)('0' + s_secs % 60u / 10u);
	*p++ = (char)('0' + s_secs % 10u);
	*p = 0;
	if (s_tx)
		Put(b, "TALK NOW");
	else if (!open)
		Put(b, "SILENCE");
	centre(b, 82, s_tx ? COLOR_WARN : COLOR_DIM);
	Print(7, s_note ? s_note : "PTT TALK    MENU GO", s_note ? COLOR_WARN : COLOR_TEXT);
}

static void draw_heard(void)
{
	char b[24], name[13];

	if (s_full) {
		PutInt(b, s_heard_n);
		Clear("HEARD", b);
		Print(9, s_heard_n ? "MENU GO    EXIT ZONES" : "EXIT ZONES", COLOR_DIM);
		if (!s_heard_n)
			centre("NOBODY YET", 49, COLOR_DIM);
	}
	for (unsigned r = 0; r < HEARD_V && s_htop + r < s_heard_n; r++) {
		const Heard_t *h = &s_heard[s_htop + r];
		bool sel = s_htop + r == s_hsel;
		uint16_t bg = sel ? COLOR_ACCENT : COLOR_BG, dim = sel ? COLOR_TEXT : COLOR_DIM;
		uint32_t age = (gAppsUptimeMs - h->ms) / 1000u;
		unsigned y = 16 + 22 * r;
		Channel_t c;
		char *p;

		ST7735S_FillRect(0, (uint8_t)(y - 2), LCD_WIDTH, 22, bg);
		if (!CHANNEL_Load(h->ch, &c))
			c.name[0] = 0;
		channel_name(b, &c, h->ch);
		UI_PrintString(b, 2, (uint8_t)y, COLOR_TEXT, bg, 1);
		p = PutInt(b, (int)(age < 60u ? age : age < 3600u ? age / 60u : age / 3600u));
		p = Put(p, age < 60u ? "S" : age < 3600u ? "M" : "H");
		UI_PrintString(b, (uint8_t)(126 - 6 * (p - b)), (uint8_t)y, dim, bg, 1);
		zone_name(h->zone, name);
		UI_PrintString(name, 8, (uint8_t)(y + 10), dim, bg, 1);
	}
	Print(8, s_note ? s_note : "", COLOR_WARN);
}

static void draw_error(void)
{
	static const char *const T[][3] = {
		[E_SYSTEM] = { "SYSTEM TOO OLD", "UPDATE THE RADIO'S", "FIRMWARE" },
		[E_FLASH]  = { "MEMORY NOT READ", "SWITCH THE RADIO", "OFF AND ON" },
		[E_NONE]   = { "NO ZONES FOUND", "MAKE THEM ON THE SITE", "TOOLS, THEN ZONES" },
		[E_BAD]    = { "ZONES DAMAGED", "WRITE THEM AGAIN:", "TOOLS, THEN ZONES" },
	};

	Clear("SCAN ZONE", "");
	Print(2, T[s_err][0], COLOR_WARN);
	Print(4, T[s_err][1], COLOR_DIM);
	Print(5, T[s_err][2], COLOR_DIM);
	Print(9, "EXIT QUIT", COLOR_DIM);
}

/* ------------------------------------------------------------------------------------------ the receiver */
/* The selected side goes to the channel as the system would do it, but nothing is saved (APP_HoldSaves) and transmit
 * stays closed (rx_only). release() puts everything back. */
static void tune(void)
{
	uint8_t vol = gVfo.volume;

	if (!s_own) {
		APP_OwnSide();
		vol = gVfo.volume;
		s_saved = gVfo;
		APP_HoldSaves(true);
		s_own = true;
	}
	gVfo = s_saved;
	gVfo.volume = vol;
	gVfo.freq = s_c.rx;
	gVfo.tx_freq = s_c.tx;
	gVfo.power = s_c.low_power ? POWER_LOW : POWER_HIGH;
	gVfo.rx_only = true;                    /* transmit opens only in talk() */
	gVfo.rx_tone = s_c.rx_tone;
	gVfo.tx_tone = s_c.tx_tone;
	gVfo.narrow = s_c.narrow;
	gVfo.mod = s_c.has_ext ? (Modulation_t)s_c.mod : MOD_AUTO;
	gVfo.wfm = false;
	gVfo.ptt_id = s_c.ptt_id;
	if (s_c.has_ext && s_c.squelch <= 9u)
		gVfo.squelch = s_c.squelch;
	if (!gVfo.squelch)                      /* squelch 0 is always open: the scan would stay stuck there */
		gVfo.squelch = 1;
}

/* end of the fast pass: the real receiver on gVfo */
static void sweep_end(void)
{
	if (s_sweep)
		RADIO_ProbeEnd();
	else
		RADIO_Apply();
	s_sweep = false;
}

/* PTT to the radio (stopped on a channel) or to the app. If it is already held, wait until it is let go: whoever held it
 * during the scan must not end up transmitting on the first busy channel. */
static void talk(bool on)
{
	if (on == s_talk || !s_in || (on && (s_in->down() & INPUT_PTT)))
		return;
	if (on) {
		gVfo.rx_only = s_c.tx == 0;
		s_in->release(INPUT_PTT);
	} else {
		gVfo.rx_only = true;
		s_in->claim(INPUT_PTT);
	}
	s_talk = on;
}

static void release(void)
{
	uint8_t vol;

	if (!s_own)
		return;
	if (RADIO_State() == RADIO_TX)
		RADIO_EndTx();
	talk(false);
	vol = gVfo.volume;
	gVfo = s_saved;
	gVfo.volume = vol;
	sweep_end();
	APP_HoldSaves(false);
	s_own = false;
}

/* ------------------------------------------------------------------------------------------ the scan */
static void open_zone(int zone)
{
	s_zone = zone;
	members((unsigned)zone, s_map);
	for (unsigned j = 0; j < MAPLEN; j++) {
		s_map[j] &= (uint8_t)~(s_skip[j] | s_done[j]);
		s_done[j] |= s_map[j];
	}
	s_ch = -1;
	s_newzone = true;
}

static int next_zone(int z)
{
	for (z++; z < (int)s_n; z++)
		if (s_on >> z & 1u)
			return z;
	return -1;
}

static void new_round(void)
{
	memset(s_done, 0, sizeof s_done);
	s_pos = 0;
	open_zone(next_zone(-1));
}

static void stop(void)
{
	release();
	s_phase = P_HEARD;
	s_hsel = s_htop = 0;
	s_note = 0;
	s_full = true;
}

/* the next one of the zone after n, or -1 */
static int next_in_zone(int n)
{
	for (n++; n < (int)SLOTS; n++)
		if (s_map[n >> 3] >> (n & 7) & 1u)
			return n;
	return -1;
}

/* the next channel into s_c, zone after zone, and round again; false: none left */
static bool advance(void)
{
	while (s_total) {
		int n = next_in_zone(s_ch);

		if (n >= 0) {
			s_ch = n;
			if (CHANNEL_Load((uint16_t)n, &s_c)) {
				s_pos++;
				return true;
			}
			s_live[n >> 3] &= (uint8_t)~(1u << (n & 7));    /* deleted in the meantime */
			s_total--;
			continue;
		}
		n = next_zone(s_zone);
		if (n >= 0)
			open_zone(n);
		else
			new_round();
	}
	return false;
}

static uint16_t *noise_of(void) { return &s_noise[s_c.rx >= 30000000u]; }

static void learn(uint16_t r)
{
	uint16_t *n = noise_of();

	*n = *n ? (uint16_t)(*n - *n / 8u + r) : (uint16_t)(r * 8u);
}

/* the level at which the squelch opens: what the system gave the receiver, else its formula */
static unsigned open_level(void)
{
	unsigned o = BK4819_ReadRegister(0x78) >> 8;

	return o >= 20u && o < 200u ? o : (unsigned)(33 + 5 * gVfo.squelch) * 2u;
}

/* is there something on s_c? */
static bool hit(void)
{
	unsigned noise = *noise_of() / 8u, o = open_level();

	s_rssi = RADIO_ProbeRssi(s_c.rx, SETTLE);
	if (s_rssi + 4u >= o && (!noise || s_rssi >= noise + OVER || s_rssi >= o + SURE))
		return true;
	learn(s_rssi);
	return false;
}

/* A nearby radio is heard on the channels beside it too: if the next one is stronger, the signal is there. */
static void climb(void)
{
	for (;;) {
		Channel_t c;
		int n = next_in_zone(s_ch);
		uint16_t r;

		if (n < 0 || !CHANNEL_Load((uint16_t)n, &c) || c.rx > s_c.rx + NEAR || s_c.rx > c.rx + NEAR)
			return;
		r = RADIO_ProbeRssi(c.rx, SETTLE);
		if (r <= s_rssi)
			return;
		s_rssi = r;
		s_c = c;
		s_ch = n;
		s_pos++;
	}
}

static void sweep_tick(void)
{
	if (!s_sweep) {
		RADIO_ProbeBegin();
		s_sweep = true;
	}
	for (unsigned i = 0; i < LOOKS; i++) {
		if (!advance()) {
			stop();
			return;
		}
		tune();
		if (hit()) {
			climb();
			tune();
			sweep_end();
			s_wait = gAppsUptimeMs;
			s_draw = 0;
			return;
		}
	}
}

static void start(void)
{
	if (!s_on) {
		note("TICK A ZONE FIRST");
		return;
	}
	memset(s_skip, 0, sizeof s_skip);
	memset(s_done, 0, sizeof s_done);
	for (int z = next_zone(-1); z >= 0; z = next_zone(z))
		open_zone(z);                       /* s_done ends up as the union of the chosen zones */
	s_total = (uint16_t)ones(s_done);
	if (!s_total) {
		note("ZONES HAVE NO CHANNEL");
		return;
	}
	s_note = 0;
	s_phase = P_SCAN;
	s_full = true;
	s_noise[0] = s_noise[1] = 0;
	new_round();
	s_ch = -1;
	if (!advance()) {
		stop();
		return;
	}
	s_ch = -1;                              /* the first one is shown now and checked on the next tick */
	s_pos = 0;
	tune();
	RADIO_ProbeBegin();
	s_sweep = true;
}

static void resume(void)
{
	talk(false);
	s_phase = P_SCAN;
	s_note = 0;
	s_full = true;
	RADIO_ProbeBegin();
	s_sweep = true;
}

static void skip(void)
{
	s_skip[s_ch >> 3] |= (uint8_t)(1u << (s_ch & 7));
	s_total--;
	s_pos--;
	if (s_total)
		resume();
	else
		stop();
}

/* to the top of the heard list; a channel is there only once */
static void hear(void)
{
	unsigned i = 0;

	while (i < s_heard_n && s_heard[i].ch != s_ch)
		i++;
	if (i == s_heard_n) {
		if (s_heard_n < HEARD_N)
			s_heard_n++;
		else
			i--;
	}
	for (; i; i--)
		s_heard[i] = s_heard[i - 1];
	s_heard[0].ch = (uint16_t)s_ch;
	s_heard[0].zone = (uint8_t)s_zone;
	s_heard[0].ms = gAppsUptimeMs;
}

static void scan_tick(void)
{
	if (s_sweep) {
		if (!s_full && !s_changed && s_draw >= DRAWN)      /* a tick draws or listens, never both */
			sweep_tick();
		return;
	}
	if (RADIO_State() == RADIO_RX_OPEN) {
		hear();
		s_phase = P_SIGNAL;
		s_since = gAppsUptimeMs;
		s_secs = 0;
		s_quiet = false;
		s_level_at = gAppsUptimeMs;
		s_level = level_now();
		s_note = 0;
		s_full = true;
		return;
	}
	if (gAppsUptimeMs - s_wait >= (s_c.rx_tone ? T_TONE : T_CHECK)) {     /* strong but not a station: it is the noise here */
		learn(s_rssi);
		RADIO_ProbeBegin();
		s_sweep = true;
	}
}

static void signal_tick(void)
{
	bool tx = RADIO_State() == RADIO_TX;
	const char *why = APP_TxRefused();

	talk(true);
	if (why && !s_note)                     /* the radio cannot transmit here: the reason, in its own words */
		note(why);
	if (tx != s_tx) {
		s_tx = tx;
		s_level = 0;
		s_quiet = true;
		s_changed = true;
	}
	if (tx)
		return;
	if (RADIO_State() == RADIO_RX_OPEN) {
		if (s_quiet) {                  /* someone else talking: the time starts again */
			s_since = gAppsUptimeMs;
			s_changed = true;
		}
		s_quiet = false;
		s_heard[0].ms = gAppsUptimeMs;
		if ((gAppsUptimeMs - s_since) / 1000u != s_secs) {
			s_secs = (gAppsUptimeMs - s_since) / 1000u;
			s_changed = true;
		}
	} else {
		if (!s_quiet)
			s_changed = true;
		s_quiet = true;
	}
	if (gAppsUptimeMs - s_level_at >= 200u) {                  /* the level, 5 times a second */
		int l = level_now();

		s_level_at = gAppsUptimeMs;
		if (l != s_level) {
			s_level = l;
			s_changed = true;
		}
	}
}

/* ------------------------------------------------------------------------------------------ the app */
static void enter(void)
{
	const InputFeature_t *f = (const InputFeature_t *)SYS_Feature(SYS_FEATURE_INPUT, INPUT_FEATURE_REV);

	s_in = f && f->size >= sizeof(InputFeature_t) && f->claim(CLAIMS) ? f : 0;
	s_phase = P_READ;
	s_full = s_changed = true;
	s_own = s_sweep = s_talk = s_tx = false;
	s_note = 0;
	s_on = 0;
	s_n = s_sel = s_top = s_heard_n = 0;
	s_slot = 0;
	memset(s_live, 0, sizeof s_live);
	s_err = !s_in ? E_SYSTEM : !gAppsFlashOk ? E_FLASH : check_table();
}

static void leave(void)
{
	release();
	if (s_in)
		s_in->release(CLAIMS);
	s_in = 0;
	s_talk = false;
}

static AppsResult_t go_to(int ch)               /* leave the app on that channel */
{
	gAppsChannel = ch;
	return APPS_CHANNEL;
}

static AppsResult_t key_list(KEY_Code_t k)
{
	if (k == KEY_ACT_EXIT)
		return APPS_EXIT;
	s_note = 0;
	if (k == KEY_ACT_MENU)
		s_on ^= 1ul << s_sel;
	else if (k == KEY_STAR) {
		uint32_t all = (1ul << s_n) - 1u;

		s_on = s_on == all ? 0 : all;
	} else if (k == KEY_ACT_UP)
		s_sel = (uint8_t)(s_sel ? s_sel - 1 : s_n - 1);
	else if (k == KEY_ACT_DOWN)
		s_sel = (uint8_t)(s_sel + 1 < s_n ? s_sel + 1 : 0);
	if (s_sel < s_top)
		s_top = s_sel;
	if (s_sel >= s_top + ROWS)
		s_top = (uint8_t)(s_sel - ROWS + 1);
	s_changed = true;
	return APPS_STAY;
}

static AppsResult_t key_heard(KEY_Code_t k)
{
	if (k == KEY_ACT_EXIT) {
		s_phase = P_LIST;
		s_note = 0;
		s_full = true;
		return APPS_STAY;
	}
	if (!s_heard_n)
		return APPS_STAY;
	if (k == KEY_ACT_MENU)
		return go_to(s_heard[s_hsel].ch);
	if (k == KEY_ACT_UP)
		s_hsel = (uint8_t)(s_hsel ? s_hsel - 1 : s_heard_n - 1);
	else if (k == KEY_ACT_DOWN)
		s_hsel = (uint8_t)(s_hsel + 1 < s_heard_n ? s_hsel + 1 : 0);
	if (s_hsel < s_htop)
		s_htop = s_hsel;
	if (s_hsel >= s_htop + HEARD_V)
		s_htop = (uint8_t)(s_hsel - HEARD_V + 1);
	s_changed = true;
	return APPS_STAY;
}

static AppsResult_t key(KEY_Code_t k)
{
	if (s_err || s_phase == P_READ)
		return k == KEY_ACT_EXIT ? APPS_EXIT : APPS_STAY;
	if (RADIO_State() == RADIO_TX)          /* PTT has to be let go first */
		return APPS_STAY;
	if (s_phase == P_LIST)
		return key_list(k);
	if (s_phase == P_HEARD)
		return key_heard(k);
	if (k == KEY_ACT_EXIT)
		stop();
	else if (s_phase == P_SIGNAL && k == KEY_0)
		skip();
	else if (s_phase == P_SIGNAL && k == KEY_ACT_MENU)
		return go_to(s_ch);
	else if (s_phase == P_SIGNAL && (k == KEY_ACT_UP || k == KEY_ACT_DOWN))
		resume();
	return APPS_STAY;
}

/* # and the PTTs: claimed by the app, they arrive here */
static void contacts(void)
{
	InputEdge_t e[4];
	uint8_t n = s_in->edges(e, 4);

	for (uint8_t i = 0; i < n; i++) {
		if (!e[i].down)
			continue;
		if (e[i].contact == KEY_HASH) {
			if (s_phase == P_LIST)
				start();
			else if (s_phase == P_SIGNAL && RADIO_State() != RADIO_TX)
				resume();
		} else if (e[i].contact == INPUT_PTT_A || e[i].contact == INPUT_PTT_B) {
			if (s_phase == P_SIGNAL)
				;                       /* it is the radio's, or will be once let go */
			else if (s_phase == P_HEARD && s_heard_n)
				note("PRESS MENU, THEN PTT");
			else if (s_phase != P_READ)
				note("NO TRANSMIT HERE");
		}
	}
}

static AppsResult_t tick(bool full)
{
	s_full |= full;
	if (s_err) {
		if (s_full)
			draw_error();
		s_full = false;
		return APPS_STAY;
	}
	contacts();
	if (s_phase == P_READ) {
		if (s_full) {
			Clear("SCAN ZONE", "");
			Print(4, "READING CHANNELS", COLOR_DIM);
			s_full = false;
		}
		read_live();
		return APPS_STAY;
	}
	if (s_note && gAppsUptimeMs - s_note_at > 2000u) {
		s_note = 0;
		s_changed = true;
	}
	if (s_phase == P_SCAN)
		scan_tick();
	else if (s_phase == P_SIGNAL)
		signal_tick();
	else if (s_phase == P_HEARD && gAppsUptimeMs - s_since >= 1000u) {   /* how long ago, every second */
		s_since = gAppsUptimeMs;
		s_changed = true;
	}
	if (s_phase == P_SCAN) {
		draw_scan();
		return APPS_STAY;
	}
	if (s_full || s_changed) {
		if (s_phase == P_LIST)
			draw_list();
		else if (s_phase == P_SIGNAL)
			draw_signal();
		else
			draw_heard();
		s_full = s_changed = false;
	}
	return APPS_STAY;
}

/* the receiver is the app's: no dual watch and no calls on top */
static bool busy(void) { return true; }

USER_APP_FULL("SCAN ZONE", enter, key, tick, leave, false, true,
	"MENU    TICK / GO\n*       ALL ZONES\n#       START / ON\n0       SKIP IT\nUP/DN   CHOOSE / ON\nEXIT    STOP / QUIT\nPTT     TALK",
	busy);
