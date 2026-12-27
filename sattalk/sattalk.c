// SAT TALK: the FM satellites from anywhere. Type your locator (once) and the time: the radio works out the passes by itself.
// MENU shows the sky (where to point) and the map with the orbit. Doppler is always corrected. Without the time you start by
// ear, choosing how high the pass is.
//
// PTT works as soon as a satellite is open, even before it rises; in the list and the settings it is blocked.
// It transmits only on that satellite's uplink and tone. An amateur radio licence is needed.
//
// Built on Open UV-5R Mini by MegaTheLEGEND: https://github.com/MegaTheLEGEND/Open-UV5R-Mini
#include <stddef.h>
#include "app/userapp.h"
#include "driver/bk4819.h"
#include "driver/system.h"
#include "radio/radio.h"
#include "store/calib.h"

#define APP_VERSION "1.0"
#define APP_NEEDS   "SYS_FEATURE_INPUT"

typedef struct {
	char name[7];
	uint32_t down, up;
	uint16_t tone;
	uint8_t state;
	float a, inc, ecc;
	uint64_t u0, un;
	float drag;
	uint32_t w0;
	float wn;
	uint32_t o0;
	float on;
} Sat_t;
typedef struct { int32_t at, dur; uint8_t el, a0, a1; } Pass_t;   /* UTC, seconds, degrees, directions / 2 */

/* ORBITS: data of 2026-12-27, refreshed about once a month. No position in here. */
#define ORB_AT    31104000             /* seconds since 1 Jan 2026 (UTC): the orbits are counted from here */
#define ORB_DAY   "27 DEC"
#define EARTH0    0x43E8218FAA000000ull
#define EARTH_W   0xC2B65F310000ull
static const Sat_t SAT[] = {
	/* name, downlink, uplink (10 Hz), tone 0.1 Hz, state, km from the centre, inclination, eccentricity, place on the orbit and turns
	 * a second (2^-64 of a turn), how it speeds up (turns/day2), perigee and node (2^-32 of a turn) and how they turn a day */
	{ "SO-50", 43679500u, 14585000u, 670, 0, 6997.5f, 1.126645f, 0.006429f, 0x2CC58CDD0B780000ull, 0xB4059DD100000ull, 4.26129e-6f, 2701527759u, -0.00076956f, 3009670790u, -0.008596090f },
	{ "SO-131", 43688800u, 14592500u, 0, 0, 6884.3f, 1.700511f, 0.000002f, 0x4E7486C3DEB07000ull, 0xB85CE867D4000ull, 6.91116e-5f, 1021713097u, -0.00972452f, 825071602u, 0.002737867f },
	{ "AO-123", 43540000u, 14585000u, 670, 0, 6829.8f, 1.697685f, 0.001252f, 0xEA035914E2608000ull, 0xBA952F54B0000ull, 5.34985e-5f, 4091009663u, -0.01003969f, 2719321361u, 0.002754104f },
	{ "RS95S", 43695000u, 14592000u, 670, 1, 6851.6f, 1.699509f, 0.000847f, 0xFC7CBAF61B04000ull, 0xB9AFB7C952000ull, 7.12331e-5f, 459748550u, -0.00990236f, 890401488u, 0.002762595f },
	{ "ISS", 43780000u, 14599000u, 670, 2, 6793.8f, 0.901152f, 0.000657f, 0x1FA9A582818B7000ull, 0xBC3D032718000ull, 6.16528e-5f, 2047095730u, 0.01027029f, 784635803u, -0.013775821f },
	{ "PO-101", 14590000u, 43750000u, 1413, 2, 6942.9f, 1.712576f, 0.001010f, 0x2322C67167BA9000ull, 0xB610C2D81E000ull, 2.08063e-5f, 3020974466u, -0.00927657f, 2454414176u, 0.002903681f },
	{ "AO-91", 14596000u, 43525000u, 670, 2, 6899.9f, 1.700666f, 0.014415f, 0xDA3B7F21B9D8000ull, 0xB7C92C3869000ull, 4.11930e-5f, 259966943u, -0.00965546f, 2675734615u, 0.002721762f },
};
/* END OF ORBITS */
#define SATS    ((int)(sizeof SAT / sizeof SAT[0]))
#define DAY     86400
#define STORE_KEY 0x5341544Bu               /* "SATK" */
#define CLAIMS  (INPUT_BIT(KEY_HASH) | INPUT_PTT)
#define EARLY   10                          /* seconds before it rises: start listening */
#define MIN_EL  10                          /* lower passes are not shown */
#define OLD     (35 * DAY)                  /* orbits to refresh */
#define STEP    120
#define HIST    12
#define RE      6371.0f
#define PI      3.14159265f
#ifndef RGB565
#define RGB565(r, g, b) ((uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | (b) >> 3))
#endif
#define GREEN_BAR RGB565(0, 110, 45)
#define RED_BAR   RGB565(150, 10, 10)

enum { P_LOC, P_ASK, P_SET, P_LIST, P_NEXT, P_BLIND, P_LIVE, P_ERROR };
enum { F_SEEK, F_FOUND, F_NONE };

static const InputFeature_t *s_in;
static uint8_t  s_phase;
static bool     s_full, s_changed;
static struct { char loc[7]; int8_t tz; int32_t clock; uint32_t ms; } s_kept;   /* tz in half hours; clock UTC, -1 never set */
static bool     s_has_loc, s_timed;         /* locator typed; the time is known */
static int32_t  s_clock;                    /* UTC, seconds since 1 Jan 2026, when SYSTEM_Ms was s_ms */
static uint32_t s_ms;

static char     s_ed[7], s_dig[11];         /* the locator and DDMMYYHHMM being typed */
static int8_t   s_tz;
static uint8_t  s_pos;
static int8_t   s_tap = -1;                 /* the last number key pressed on this letter */
static int      s_sel, s_band = 1;          /* satellite; low, medium, high pass */
static int32_t  s_drawn;                    /* the second already drawn */

static Pass_t   s_next[SATS], s_hist[HIST], s_cur;
static uint8_t  s_found[SATS], s_hn, s_hi;
static struct { int8_t sat; bool more, up; int32_t t, from, end; } s_seek;      /* more: for s_hist, not for s_next */

static float    s_cla, s_sla, s_ox, s_oz;   /* where we are */
static uint32_t s_olon;

static bool     s_own, s_talk, s_tx, s_open = true, s_low;
static Vfo_t    s_saved;
static float    s_cn, s_w, s_r;             /* the pass without the time */
static int32_t  s_shift;                    /* 10 Hz */
static int      s_el, s_level;
static uint32_t s_level_at, s_tx_at;

enum { V_NUM, V_SKY, V_MAP };
#define TRACK 24                            /* pieces of the pass in the sky */
static uint8_t  s_view;
static uint8_t  s_tx_[TRACK + 1], s_ty_[TRACK + 1], s_dx, s_dy;
static int32_t  s_track_at, s_map_at;       /* which pass the points belong to; when the map was drawn */
static int8_t   s_track_sat = -1;

static const char *s_note;
static char     s_vol[12];
static uint32_t s_note_at;

static unsigned len(const char *t)
{
	unsigned n = 0;

	while (t[n])
		n++;
	return n;
}

/* ------------------------------------------------------------------------------------------ sums */
static float sinf_(float x)
{
	float x2;

	while (x > PI)
		x -= 2 * PI;
	while (x < -PI)
		x += 2 * PI;
	if (x > PI / 2)
		x = PI - x;
	else if (x < -PI / 2)
		x = -PI - x;
	x2 = x * x;
	return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72 * (1 - x2 / 110)))));
}
static float cosf_(float x) { return sinf_(x + PI / 2); }
static float sqrtf_(float v)
{
	union { float f; uint32_t u; } r;

	if (v <= 0)
		return 0;
	r.f = v;
	r.u = (r.u >> 1) + 0x1FBD1DF5u;
	for (int i = 0; i < 3; i++)
		r.f = (r.f + v / r.f) / 2;
	return r.f;
}
static float atan2f_(float y, float x)      /* to half a tenth of a degree: enough for directions and height */
{
	float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, t, a;

	if (ax + ay < 1e-6f)
		return 0;
	t = ax > ay ? ay / ax : ax / ay;
	a = t * (PI / 4 + 0.273f * (1 - t));
	if (ay >= ax)
		a = PI / 2 - a;
	if (x < 0)
		a = PI - a;
	return y < 0 ? -a : a;
}
static float asinf_(float s) { return atan2f_(s, sqrtf_(1 - s * s)); }
static float acosf_(float c) { return PI / 2 - asinf_(c); }
static float rad(uint32_t p) { return (float)(int32_t)p * (PI / 2147483648.0f); }

/* turns as a real number to 2^-32 of a turn (whole turns do not matter) */
static uint32_t turn(float g)
{
	g -= (float)(int32_t)g;
	return (uint32_t)(int32_t)(g * 65536.0f * 32768.0f) << 1;
}
static uint32_t phase(uint64_t p0, uint64_t rate, int32_t t)
{
	return (uint32_t)((p0 + rate * (uint64_t)(int64_t)t) >> 32);
}

/* ------------------------------------------------------------------------------------------ where we are */
static void place(void)
{
	const char *l = s_kept.loc;
	float lat = (float)((l[1] - 'A') * 10 + l[3] - '0') - 90 + ((float)(l[5] - 'A') + 0.5f) / 24;
	float lon = (float)((l[0] - 'A') * 20 + (l[2] - '0') * 2) - 180 + ((float)(l[4] - 'A') + 0.5f) / 12;
	float c;

	s_sla = sinf_(lat * PI / 180);
	s_cla = cosf_(lat * PI / 180);
	c = 6378.137f / sqrtf_(1 - 0.00669438f * s_sla * s_sla);
	s_ox = c * s_cla;
	s_oz = c * 0.99330562f * s_sla;
	s_olon = turn(lon / 360);
}

/* the satellite seen from here at time t (UTC): east, north, up, in km */
typedef struct { float e, n, u, d; } Look_t;

/* the satellite from the centre of the earth (km), with our meridian at zero */
static void where(int sat, int32_t t, float p[3])
{
	const Sat_t *s = &SAT[sat];
	int32_t dt = t - ORB_AT;
	float days = (float)dt / DAY, m, u, r, node, cu, su, cn, sn, ci;
	uint32_t up = phase(s->u0, s->un, dt) + turn(s->drag * days * days);

	m = rad(up - s->w0 - turn(s->wn * days));
	u = rad(up) + s->ecc * (2 * sinf_(m) + 1.25f * s->ecc * sinf_(2 * m));
	r = s->a * (1 - s->ecc * cosf_(m));
	node = rad(s->o0 + turn(s->on * days) - phase(EARTH0, EARTH_W, dt) - s_olon);
	cu = cosf_(u);
	su = sinf_(u);
	cn = cosf_(node);
	sn = sinf_(node);
	ci = cosf_(s->inc);
	p[0] = r * (cn * cu - sn * su * ci);
	p[1] = r * (sn * cu + cn * su * ci);
	p[2] = r * su * sinf_(s->inc);
}
static void look(int sat, int32_t t, Look_t *o)
{
	float p[3], x, y, z;

	where(sat, t, p);
	x = p[0] - s_ox;
	y = p[1];
	z = p[2] - s_oz;
	o->e = y;
	o->n = s_cla * z - s_sla * x;
	o->u = s_cla * x + s_sla * z;
	o->d = sqrtf_(x * x + y * y + z * z);
}
static float height(int sat, int32_t t)     /* degrees */
{
	Look_t l;

	look(sat, t, &l);
	return asinf_(l.u / l.d) * 180 / PI;
}
static bool above(int sat, int32_t t)
{
	Look_t l;

	look(sat, t, &l);
	return l.u > 0;
}
static uint8_t heading(int sat, int32_t t)
{
	Look_t l;
	int a;

	look(sat, t, &l);
	a = (int)(atan2f_(l.e, l.n) * 90 / PI + 180.5f) % 180;
	return (uint8_t)a;
}

/* ------------------------------------------------------------------------------------------ clock */
static int32_t now(void) { return s_clock + (int32_t)((SYSTEM_Ms() - s_ms) / 1000u); }
static int32_t local(int32_t t) { return t + s_kept.tz * 1800; }

static char *two(char *o, int v)
{
	*o++ = (char)('0' + v / 10 % 10);
	*o++ = (char)('0' + v % 10);
	*o = 0;
	return o;
}
/* the local time of t */
static char *hm(char *o, int32_t t)
{
	t = local(t) % DAY;
	return two(Put(two(o, (int)(t / 3600)), ":"), (int)(t / 60 % 60));
}
static char *hms(char *o, int32_t t) { return two(Put(hm(o, t), ":"), (int)(local(t) % 60)); }
static char *ms(char *o, int32_t s) { return two(Put(PutInt(o, (int)(s / 60)), ":"), (int)(s % 60)); }
static char *left_(char *o, int32_t s)      /* 7:04, or 5:07:04 */
{
	if (s < 3600)
		return ms(o, s);
	return two(Put(two(Put(PutInt(o, (int)(s / 3600)), ":"), (int)(s / 60 % 60)), ":"), (int)(s % 60));
}
static const char *weekday(int32_t t)       /* 1 Jan 2026 is a Thursday */
{
	static const char D[7][4] = { "THU", "FRI", "SAT", "SUN", "MON", "TUE", "WED" };
	return D[local(t) / DAY % 7];
}
static int month_days(int y, int m)
{
	return m == 2 ? (y % 4 ? 28 : 29) : m == 4 || m == 6 || m == 9 || m == 11 ? 30 : 31;
}
static void date(int32_t t, int *day, int *month, int *year)      /* year: 26... */
{
	int d = (int)(local(t) / DAY), y = 26, m = 1;

	while (d >= month_days(y, m)) {
		d -= month_days(y, m);
		if (++m > 12) {
			m = 1;
			y++;
		}
	}
	*day = d + 1;
	*month = m;
	*year = y;
}
static char *put_date(char *o, int32_t t)   /* MON 28/12 */
{
	int d, m, y;

	date(t, &d, &m, &y);
	return two(Put(two(Put(Put(o, weekday(t)), " "), d), "/"), m);
}

static void note(const char *t)
{
	s_note = t;
	s_note_at = gAppsUptimeMs;
	s_changed = true;
}
static void show(uint8_t phase_)
{
	s_phase = phase_;
	s_full = s_changed = true;
	s_note = 0;
	s_drawn = -1;
	s_map_at = -1000;
}

static void keep(void)
{
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1);

	if (st)
		(void)st->save(STORE_KEY, &s_kept, sizeof s_kept);
}

/* ------------------------------------------------------------------------------------------ looking for passes, a piece at a time */
static void seek_reset(void)
{
	s_seek.sat = -1;
	for (int i = 0; i < SATS; i++)
		s_found[i] = F_SEEK;
}
static void seek_start(int sat, int32_t from, bool more)
{
	s_seek.sat = (int8_t)sat;
	s_seek.more = more;
	s_seek.from = from;
	s_seek.t = more ? from : from - 1500;   /* go back: it may be up already */
	s_seek.end = from + 3 * DAY;
	s_seek.up = above(sat, s_seek.t);
}
static int32_t edge(int sat, int32_t lo, int32_t hi)              /* the horizon was crossed between lo and hi */
{
	bool end = above(sat, hi);

	while (hi - lo > 1) {
		int32_t c = (lo + hi) / 2;

		if (above(sat, c) == end)
			hi = c;
		else
			lo = c;
	}
	return hi;
}
/* a piece of the search: true when it is over (found says how) */
static bool seek_some(Pass_t *p, uint8_t *found)
{
	int sat = s_seek.sat;

	for (int k = 0; k < 6; k++) {
		int32_t t = s_seek.t + STEP, a, b, c;
		bool up = above(sat, t);

		if (up && !s_seek.up) {
			float h;

			a = edge(sat, s_seek.t, t);
			for (b = t + STEP, k = 0; above(sat, b) && k < 30; k++)
				b += STEP;
			b = edge(sat, b - STEP, b);
			p->at = a;
			p->dur = b - a;
			c = b;
			while (c - a > 4) {             /* the highest point: close in from both sides */
				int32_t m = (a + c) / 2;
				if (height(sat, m) < height(sat, m + 2))
					a = m;
				else
					c = m + 2;
			}
			h = height(sat, (a + c) / 2);
			s_seek.t = b;
			s_seek.up = false;
			if (h >= MIN_EL && b > s_seek.from) {
				p->el = (uint8_t)(h + 0.5f);
				p->a0 = heading(sat, p->at);
				p->a1 = heading(sat, b);
				*found = F_FOUND;
				return true;
			}
			return false;
		}
		s_seek.t = t;
		s_seek.up = up;
		if (t > s_seek.end) {
			*found = F_NONE;
			return true;
		}
	}
	return false;
}
static void seek_tick(void)
{
	Pass_t p;
	uint8_t f;

	if (!s_timed)
		return;
	if (s_seek.sat < 0) {
		for (int k = 0; k < SATS; k++) {
			int i = (s_sel + k) % SATS;     /* the chosen one first */

			if (s_found[i] == F_FOUND && s_next[i].at + s_next[i].dur <= now())
				s_found[i] = F_SEEK;
			if (s_found[i] == F_SEEK) {
				seek_start(i, now(), false);
				return;
			}
		}
		return;
	}
	if (!seek_some(&p, &f))
		return;
	if (s_seek.more) {
		if (f == F_FOUND && s_phase == P_NEXT && s_hn < HIST) {
			s_hist[s_hn] = p;
			s_hi = s_hn++;
			s_cur = p;
			show(P_NEXT);
		} else
			note("NO MORE");
	} else {
		s_found[s_seek.sat] = f;
		s_next[s_seek.sat] = p;
		s_changed = true;
	}
	s_seek.sat = -1;
}

/* ------------------------------------------------------------------------------------------ locator and time */
static void set_loc(void)
{
	static const char EX[] = "IO91WM";

	for (int i = 0; i < 7; i++)
		s_ed[i] = s_has_loc ? s_kept.loc[i] : EX[i];
	s_tz = s_has_loc ? s_kept.tz : 0;
	s_pos = 0;
	s_tap = -1;
	show(P_LOC);
}
static char loc_next(int d)                 /* the letter after or before the chosen one */
{
	static const char TOP[] = "RR99XX";
	char lo = s_pos == 2 || s_pos == 3 ? '0' : 'A', c = (char)(s_ed[s_pos] + d);

	return c > TOP[s_pos] ? lo : c < lo ? TOP[s_pos] : c;
}
static void loc_turn(int d)                 /* the arrows; at the end the time zone, by half hours */
{
	if (s_pos == 6) {
		int z = s_tz + d;

		s_tz = (int8_t)(z > 28 ? -24 : z < -24 ? 28 : z);
	} else
		s_ed[s_pos] = loc_next(d);
}
/* the keys as on a phone: 4 once G, twice H, three times I */
static void loc_tap(int d)
{
	static const char FIRST[] = "ADGJMPTW";     /* from 2 to 9 */
	char top = s_pos < 2 ? 'R' : 'X', a, n, c;

	if (s_pos == 6 || d < 2)
		return;
	a = FIRST[d - 2];
	n = d == 9 ? 'Z' + 1 : FIRST[d - 1];
	if (a > top)                            /* the first two letters stop at R */
		return;
	c = d == s_tap ? (char)(s_ed[s_pos] + 1) : a;
	s_ed[s_pos] = c >= n || c > top ? a : c;
	s_tap = (int8_t)d;
}
static void set_from(int32_t t)             /* the ten digits, from time t */
{
	int d, m, y;

	date(t, &d, &m, &y);
	hm(two(two(two(s_dig, d), m), y), t);
	s_dig[8] = s_dig[9];                    /* drop the colon */
	s_dig[9] = s_dig[10];
	s_dig[10] = 0;
	s_pos = 0;
	show(P_SET);
}
static int32_t guess(void)                  /* where to start when typing the date */
{
	return s_timed ? now() : s_kept.clock > ORB_AT ? s_kept.clock : ORB_AT;
}
static void loc_done(void)
{
	for (int i = 0; i < 7; i++)
		s_kept.loc[i] = s_ed[i];
	s_kept.tz = s_tz;
	s_has_loc = true;
	keep();
	place();
	seek_reset();
	if (s_timed)
		show(P_LIST);
	else
		set_from(guess());
}
static void set_done(void)
{
	int v[5];
	int32_t d;

	for (int i = 0; i < 5; i++)
		v[i] = (s_dig[2 * i] - '0') * 10 + s_dig[2 * i + 1] - '0';
	if (v[3] > 23 || v[4] > 59 || v[1] < 1 || v[1] > 12 || v[2] < 26 || v[2] > 40 || v[0] < 1
	    || v[0] > month_days(v[2], v[1])) {
		note("WRONG DATE OR TIME");
		return;
	}
	d = v[0] - 1;
	for (int y = 26; y < v[2]; y++)
		d += y % 4 ? 365 : 366;
	for (int m = 1; m < v[1]; m++)
		d += month_days(v[2], m);
	d = d * DAY + v[3] * 3600 + v[4] * 60 - s_kept.tz * 1800;
	if (d < ORB_AT - 3 * DAY) {
		note("DATE IN THE PAST");
		return;
	}
	s_clock = d;
	s_ms = SYSTEM_Ms();
	s_timed = true;
	s_kept.clock = s_clock;
	s_kept.ms = s_ms;
	keep();
	seek_reset();
	show(P_LIST);
}
static void no_time(void)
{
	s_timed = false;
	s_clock = 0;
	s_ms = SYSTEM_Ms();
	seek_reset();
	show(P_LIST);
}

/* ------------------------------------------------------------------------------------------ Doppler */
static void shift_of(float v)               /* v: km/s, positive when moving away */
{
	s_shift = (int32_t)(-v / 299792.458f * (float)SAT[s_sel].down);
}
static void real(int32_t t)
{
	Look_t a, b;
	float h;

	look(s_sel, t - 2, &a);
	look(s_sel, t + 2, &b);
	shift_of((b.d - a.d) / 4);
	h = height(s_sel, t);
	s_el = h < 0 ? 0 : (int)(h + 0.5f);
}
/* without the time: a made-up pass, as high as chosen; it starts when MENU is pressed */
static void arc(void)
{
	static const uint8_t EL[3] = { 20, 45, 75 };
	float el = EL[s_band] * PI / 180, n;

	s_r = SAT[s_sel].a;
	n = acosf_(RE / s_r * cosf_(el)) - el;
	s_cn = cosf_(n < 0 ? 0 : n);
	s_w = sqrtf_(398600.0f / s_r) / s_r - 7.292e-5f * cosf_(SAT[s_sel].inc);
	s_cur.at = now();
	s_cur.dur = (int32_t)(2 * acosf_(RE / s_r / s_cn) / s_w);
	s_cur.el = EL[s_band];
}
static void fake(float t)                   /* t: seconds from the highest point */
{
	float c = s_cn * cosf_(s_w * t), d = sqrtf_(RE * RE + s_r * s_r - 2 * RE * s_r * c);
	float s = (s_r * c - RE) / d;

	s_el = s <= 0 ? 0 : (int)(asinf_(s) * 180 / PI + 0.5f);
	shift_of(RE * s_r * s_cn * sinf_(s_w * t) * s_w / d);
}
static void doppler(void)
{
	int32_t t = now() - s_cur.at;

	if (s_phase != P_LIVE || t < 0)
		t = 0;
	if (t > s_cur.dur)
		t = s_cur.dur;
	if (s_timed)
		real(s_cur.at + t);
	else
		fake((float)t - (float)s_cur.dur / 2);
}

/* ------------------------------------------------------------------------------------------ the radio */
static uint32_t round1k(int32_t f) { return ((uint32_t)f + 50u) / 100u * 100u; }

/* gVfo on the satellite; nothing is saved and transmit stays closed (rx_only) until talk() opens it */
static void tune(void)
{
	const Sat_t *a = &SAT[s_sel];
	uint32_t rx = round1k((int32_t)a->down + s_shift), tx = a->up;
	uint8_t sq = s_open && s_phase != P_NEXT ? 0 : 1;             /* no noise before it rises */
	bool first = !s_own;

	if (RADIO_State() == RADIO_TX)
		return;
	if (first) {
		uint8_t vol;

		APP_OwnSide();
		s_saved = gVfo;
		vol = gVfo.volume;
		APP_HoldSaves(true);
		s_own = true;
		gVfo.volume = vol;
		gVfo.rx_only = true;
		gVfo.rx_tone = 0;
		gVfo.tx_tone = a->tone;
		gVfo.narrow = !a->tone;             /* SO-131: no tone, narrow FM */
		gVfo.mod = MOD_FM;
		gVfo.wfm = false;
		gVfo.ptt_id = 0;
		gVfo.power = s_low ? POWER_LOW : POWER_HIGH;
	}
	if (a->up > 30000000u)                  /* UHF uplink: the other way round, so it reaches the satellite on frequency */
		tx = round1k((int32_t)a->up - (int32_t)((float)s_shift * (float)a->up / (float)a->down));
	gVfo.tx_freq = tx;
	if (first || gVfo.freq != rx || gVfo.squelch != sq) {
		gVfo.freq = rx;
		gVfo.squelch = sq;
		RADIO_Apply();
	}
}

/* PTT to the radio or to the app; if it is already held, wait until it is let go */
static void talk(bool on)
{
	if (on == s_talk || !s_in || (on && (s_in->down() & INPUT_PTT)))
		return;
	gVfo.rx_only = !on;
	if (on)
		s_in->release(INPUT_PTT);
	else
		s_in->claim(INPUT_PTT);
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
	RADIO_Apply();
	APP_HoldSaves(false);
	s_own = s_tx = false;
}

static void on_air(uint8_t phase_)          /* the three screens with the radio on the satellite */
{
	s_level = 0;
	show(phase_);
}
static void open_sat(void)
{
	if (!s_timed) {
		arc();
		on_air(P_BLIND);
		return;
	}
	if (s_found[s_sel] == F_SEEK) {
		note("WAIT, WORKING IT OUT");
		return;
	}
	if (s_found[s_sel] == F_NONE) {
		note("NO PASS FROM HERE");
		return;
	}
	s_cur = s_hist[0] = s_next[s_sel];
	s_hn = 1;
	s_hi = 0;
	on_air(s_cur.at - EARLY <= now() ? P_LIVE : P_NEXT);
}
static void back(void)
{
	release();
	if (s_seek.more)
		s_seek.sat = -1;
	show(P_LIST);
}

/* ------------------------------------------------------------------------------------------ drawing */
static void centre(const char *t, int y, uint16_t color)
{
	char b[24];
	unsigned n = len(t), w = (n & 1u) ? 21u : 20u, i = 0;

	for (; i < (w - n) / 2u; i++)
		b[i] = ' ';
	Put(b + i, t);
	UI_PrintPadded(b, w == 21u ? 1 : 4, (uint8_t)y, color, COLOR_BG, (uint8_t)w);
}
static void big(const char *t, int y, uint16_t color, unsigned k)   /* always the same length: nothing to clear */
{
	unsigned n = len(t);

	UI_PrintString(t, (uint8_t)((128u - 6u * k * n + k) / 2u), (uint8_t)y, color, COLOR_BG, (uint8_t)k);
}
static void right(const char *b, int y, uint16_t fg, uint16_t bg)
{
	UI_PrintString(b, (uint8_t)(126u - 6u * len(b)), (uint8_t)y, fg, bg, 1);
}
/* on the right, within n characters: covers what was there */
static void right_in(const char *t, int y, uint16_t fg, unsigned n)
{
	char b[24];
	unsigned i = 0, l = len(t);

	for (; i + l < n; i++)
		b[i] = ' ';
	Put(b + i, t);
	right(b, y, fg, COLOR_BG);
}
static void mhz(char *b, uint32_t f)        /* 436.795 */
{
	char *o = PutInt(b, (int)(f / 100000u));
	unsigned k = f % 100000u / 100u;

	*o++ = '.';
	*o++ = (char)('0' + k / 100u);
	two(o, (int)(k % 100u));
}
static char *tone(char *o, uint16_t t) { return !t ? Put(o, "OFF") : PutInt(Put(PutInt(o, t / 10), "."), t % 10); }

static const char *compass(uint8_t half)
{
	static const char C[8][3] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	return C[(half * 2 + 22) / 45 % 8];
}
static char *zone(char *o, int z)           /* +1, -3:30 */
{
	int h = z < 0 ? -z : z;

	o = PutInt(Put(o, z < 0 ? "-" : "+"), h / 2);
	return h & 1 ? Put(o, ":30") : o;
}

/* the little arrow up or down, 2 n wide */
static void arrow(int x, int y, int n, bool up, uint16_t c)
{
	for (int i = 0; i < n; i++)
		ST7735S_FillRect((uint8_t)(x - 1 - i), (uint8_t)(up ? y + i : y + n - 1 - i), (uint8_t)(2 * i + 2), 1, c);
}
/* a line with the two arrow symbols; the text leaves the first cells empty */
static void arrows(const char *text, int y, uint16_t c)
{
	UI_PrintPadded(text, 2, (uint8_t)y, c, COLOR_BG, 21);
	arrow(8, y + 1, 5, true, c);
	arrow(22, y + 1, 5, false, c);
}
static void draw_loc(void)
{
	char b[24];

	if (s_full) {
		Clear("SAT TALK", "WHERE");
		centre("YOUR LOCATOR", 14, COLOR_DIM);
		Print(8, "* BACK      # NEXT", COLOR_DIM);
		Print(9, "MENU SAVE", COLOR_WARN);
	}
	for (int i = 0; i < 6; i++) {
		char c[2] = { s_ed[i], 0 };
		bool on = i == s_pos;

		UI_PrintString(c, (uint8_t)(12 + 18 * i), 36, on ? COLOR_WARN : COLOR_TEXT, COLOR_BG, 2);
		arrow(17 + 18 * i, 27, 5, true, on ? COLOR_WARN : COLOR_BG);
		arrow(17 + 18 * i, 54, 5, false, on ? COLOR_WARN : COLOR_BG);
	}
	zone(Put(b, "TIME ZONE "), s_tz);
	centre(b, 66, s_pos == 6 ? COLOR_WARN : COLOR_TEXT);
	arrow(123, 65, 4, true, s_pos == 6 ? COLOR_WARN : COLOR_BG);
	arrow(123, 71, 4, false, s_pos == 6 ? COLOR_WARN : COLOR_BG);
	if (s_pos == 6)
		arrows("     HALF AN HOUR", 80, COLOR_INFO);
	else {                                  /* up H   down F: the letter that comes next */
		char n[2] = { loc_next(1), 0 }, p[2] = { loc_next(-1), 0 };

		Put(Put(Put(Put(b, "   "), n), "      "), p);
		UI_PrintPadded(b, 2, 80, COLOR_INFO, COLOR_BG, 21);
		arrow(8, 81, 5, true, COLOR_INFO);
		arrow(50, 81, 5, false, COLOR_INFO);
	}
	UI_PrintPadded(s_pos == 6 ? "HOURS FROM UTC" : s_pos == 2 || s_pos == 3 ? "OR NUMBER KEYS" : "OR KEYS LIKE A PHONE",
		2, 91, COLOR_INFO, COLOR_BG, 21);
}

static void draw_ask(void)
{
	char b[22];
	int32_t t = now();

	if (s_full) {
		Clear("SAT TALK", s_kept.loc);
		centre("IT IS", 20, COLOR_DIM);
		centre("IS IT RIGHT?", 72, COLOR_TEXT);
		Print(7, "MENU YES", COLOR_WARN);
		Print(8, "0 CHANGE", COLOR_DIM);
		Print(9, "# NO TIME  EXIT QUIT", COLOR_DIM);
	}
	hms(b, t);
	big(b, 34, COLOR_RX, 2);
	put_date(b, t);
	centre(b, 56, COLOR_INFO);
}

static void draw_set(void)
{
	static const uint8_t X[10] = { 16, 28, 52, 64, 88, 100, 34, 46, 70, 82 };

	if (s_full) {
		Clear("SAT TALK", s_kept.loc);
		centre("DAY, MONTH, YEAR", 14, COLOR_DIM);
		UI_PrintString("/", 40, 30, COLOR_DIM, COLOR_BG, 2);
		UI_PrintString("/", 76, 30, COLOR_DIM, COLOR_BG, 2);
		centre("TIME NOW", 53, COLOR_DIM);
		UI_PrintString(":", 58, 69, COLOR_DIM, COLOR_BG, 2);
		arrows("     OR NUMBER KEYS", 93, COLOR_INFO);
		Print(9, "# NO TIME  * BACK", COLOR_DIM);
	}
	for (unsigned i = 0; i < 10; i++) {
		char c[2] = { s_dig[i], 0 };
		int y = i < 6 ? 30 : 69;
		uint16_t w = i == s_pos ? COLOR_WARN : COLOR_BG;

		UI_PrintString(c, X[i], (uint8_t)y, i == s_pos ? COLOR_WARN : COLOR_TEXT, COLOR_BG, 2);
		arrow(X[i] + 5, y - 6, 4, true, w);
		arrow(X[i] + 5, y + 16, 4, false, w);
	}
	Print(8, s_note ? s_note : "MENU ON THE MINUTE", COLOR_WARN);
}

static void draw_list(void)
{
	static const char *const ST[] = { "ACTIVE", "UNCERTAIN", "OFF" };
	const uint16_t sc[] = { COLOR_RX, COLOR_WARN, COLOR_DIM };
	char b[24];
	bool old = s_timed && now() - ORB_AT > OLD;

	if (s_timed)
		hm(b, now());
	else
		Put(b, "BY EAR");
	if (s_full) {
		Clear("SAT TALK", b);
		Print(7, s_timed ? "NEXT: TIME, DEGREES" : "MENU OPEN", COLOR_DIM);
		Print(9, "0 TIME  # LOCATOR", COLOR_DIM);
	} else
		UI_TitleBar("SAT TALK", b);
	for (int i = 0; i < SATS; i++) {
		const Pass_t *p = &s_next[i];
		bool sel = i == s_sel;
		uint16_t bg = sel ? COLOR_ACCENT : COLOR_BG, c = sel ? COLOR_TEXT : COLOR_INFO;
		uint8_t y = (uint8_t)(16 + 11 * i);

		ST7735S_FillRect(0, (uint8_t)(y - 2), LCD_WIDTH, 11, bg);
		UI_PrintString(SAT[i].name, 2, y, sel ? COLOR_TEXT : sc[SAT[i].state], bg, 1);
		if (!s_timed) {
			mhz(b, SAT[i].down);
			right(b, y, c, bg);
		} else if (s_found[i] == F_SEEK)
			right("...", y, c, bg);
		else if (s_found[i] == F_NONE)
			right("NO PASS", y, c, bg);
		else if (p->at <= now())
			right("NOW", y, sel ? COLOR_TEXT : COLOR_RX, bg);
		else {
			char *o = b;

			if (local(p->at) / DAY != local(now()) / DAY)
				o = Put(Put(o, weekday(p->at)), " ");
			two(Put(hm(o, p->at), "  "), p->el);
			right(b, y, c, bg);
		}
	}
	Put(Put(Put(b, "ON "), ORB_DAY " "), ST[SAT[s_sel].state]);
	Print(8, s_note ? s_note : old ? "OLD ORBITS: UPDATE" : b, s_note || old ? COLOR_WARN : sc[SAT[s_sel].state]);
}

static void draw_next(void)
{
	const Sat_t *a = &SAT[s_sel];
	int32_t left = s_cur.at - now();
	char b[24], *o;

	hms(b, now());
	if (s_full) {
		Clear(a->name, b);
		o = Put(b, "RISES ");
		put_date(o, s_cur.at);
		centre(b, 15, COLOR_DIM);
		hms(b, s_cur.at);
		big(b, 25, COLOR_TEXT, 2);
		Put(PutInt(Put(b, "HIGHEST "), s_cur.el), " DEG");
		centre(b, 57, COLOR_INFO);
		o = Put(b, compass(s_cur.a0));
		o = Put(Put(o, " TO "), compass(s_cur.a1));
		ms(Put(o, "  "), s_cur.dur);
		centre(b, 68, COLOR_TEXT);
		o = Put(b, "UP ");
		mhz(o, a->up);
		tone(Put(b + len(b), a->tone ? " T" : " TONE "), a->tone);
		centre(b, 79, COLOR_DIM);
		arrows("     OTHER PASSES", 104, COLOR_DIM);
		Print(9, "MENU SKY   EXIT LEAVE", COLOR_DIM);
	} else
		UI_TitleBar(a->name, b);
	Print(7, s_note ? s_note : "PTT ALREADY WORKS", s_note ? COLOR_WARN : COLOR_RX);
	if (left < 0)
		left = 0;
	o = Put(b, "IN ");
	if (left >= DAY)
		o = Put(PutInt(o, (int)(left / DAY)), left >= 2 * DAY ? " DAYS " : " DAY ");
	left_(o, left % DAY);
	centre(b, 45, COLOR_WARN);
}

static void draw_blind(void)
{
	static const char *const N[3][2] = { { "LOW", "10-30 DEG" }, { "MEDIUM", "30-60 DEG" }, { "HIGH", "60-90 DEG" } };
	char b[24];

	if (s_full) {
		Clear(SAT[s_sel].name, "BY EAR");
		centre("HOW HIGH IS THE PASS", 17, COLOR_DIM);
		Print(9, "PTT TALK  EXIT LIST", COLOR_DIM);
	}
	for (int i = 0; i < 3; i++) {
		uint16_t bg = i == s_band ? COLOR_ACCENT : COLOR_BG;
		uint8_t y = (uint8_t)(33 + 13 * i);

		ST7735S_FillRect(0, (uint8_t)(y - 3), LCD_WIDTH, 13, bg);
		UI_PrintString(N[i][0], 4, y, COLOR_TEXT, bg, 1);
		right(N[i][1], y, i == s_band ? COLOR_TEXT : COLOR_DIM, bg);
	}
	mhz(Put(b, "LISTEN "), gVfo.freq);
	centre(b, 77, COLOR_RX);
	if (s_note)
		Print(7, s_note, COLOR_WARN);
	else
		arrows("     HEIGHT", 93, COLOR_DIM);
	Print(8, "MENU WHEN YOU HEAR IT", COLOR_WARN);
}

static void bar(int y, int n, uint16_t color)
{
	for (int k = 0; k < 12; k++)
		ST7735S_FillRect((uint8_t)(5 + 10 * k), (uint8_t)y, 8, 7, k < n ? color : COLOR_FAINT);
}

/* listening during the pass, and transmitting always */
static void draw_live(void)
{
	const Sat_t *a = &SAT[s_sel];
	int32_t t = now() - s_cur.at, left = s_cur.dur - t;
	uint16_t bg = s_tx ? RED_BAR : GREEN_BAR;
	bool wait = s_phase != P_LIVE;
	char b[24], *o;
	int w;

	if (s_full) {
		Clear("", "");
		ST7735S_FillRect(0, 0, LCD_WIDTH, 11, bg);
		Put(Put(b, a->name), s_tx ? " TX" : " RX");
		UI_PrintString(b, 2, 2, COLOR_TEXT, bg, 1);
		if (!s_timed)
			right("BY EAR", 2, COLOR_TEXT, bg);
		if (s_tx) {
			mhz(b, gVfo.tx_freq);
			big(b, 15, COLOR_TX, 3);
			o = tone(Put(b, "TONE "), a->tone);
			Put(o, s_low ? "   LOW" : "   HIGH");
			centre(b, 42, COLOR_TEXT);
			centre("MICROPHONE", 53, COLOR_DIM);
			UI_PrintString("TALKING", 2, 76, COLOR_DIM, COLOR_BG, 1);
			if (!wait || s_timed)
				UI_PrintString(wait ? "RISES IN" : "PASS", 2, 87, COLOR_DIM, COLOR_BG, 1);
			if (wait && s_timed)
				Print(8, "NOT UP YET", COLOR_WARN);
			Print(9, "RELEASE PTT TO LISTEN", COLOR_DIM);
		} else
			Print(9, s_timed ? "MENU SKY   EXIT LEAVE" : "1/3 TIME   EXIT LIST", COLOR_DIM);
	}
	if (s_timed) {
		hms(b, now());
		right(b, 2, COLOR_TEXT, bg);
	}
	if (left < 0)
		left = 0;
	if (s_tx) {
		ms(b, (int32_t)((gAppsUptimeMs - s_tx_at) / 1000u));
		right_in(b, 76, COLOR_WARN, 5);
		if (!wait || s_timed) {
			left_(b, wait ? (t < 0 ? -t : 0) : left);
			right_in(b, 87, COLOR_TEXT, 8);
		}
		return;
	}
	mhz(b, gVfo.freq);
	big(b, 15, COLOR_RX, 3);
	w = (int)((s_shift + (s_shift < 0 ? -50 : 50)) / 100);
	Put(PutInt(Put(b, w > 0 ? "DOPPLER +" : "DOPPLER "), w), " KHZ");
	centre(b, 42, COLOR_INFO);
	if (t < 0)
		PutInt(Put(b, "RISES IN "), (int)-t);
	else
		Put(PutInt(Put(b, "ELEV "), s_el), " DEG");
	UI_PrintPadded(b, 2, 66, COLOR_TEXT, COLOR_BG, 14);
	ms(b, left);
	right_in(b, 66, COLOR_WARN, 6);
	w = t <= 0 ? 0 : t >= s_cur.dur ? 124 : (int)(124 * t / s_cur.dur);
	if (w)
		ST7735S_FillRect(2, 77, (uint8_t)w, 5, COLOR_ACCENT);
	if (w < 124)
		ST7735S_FillRect((uint8_t)(2 + w), 77, (uint8_t)(124 - w), 5, COLOR_FAINT);
	mhz(Put(b, "TALK ON "), gVfo.tx_freq);
	UI_PrintPadded(b, 2, 87, COLOR_DIM, COLOR_BG, 21);
	Print(8, s_note ? s_note : "PTT TALK    0 NOISE", COLOR_WARN);
}


/* ------------------------------------------------------------------------------------------ the sky and the map */
#define SKY_X 44
#define SKY_Y 67
#define SKY_R 37
#define MAP_Y 14
#define MAP_H 62
#define SEA   RGB565(8, 22, 48)
#define LAND  RGB565(46, 96, 60)
static const uint32_t WORLD[MAP_H][4] = {   /* from 84 N to 68 S, a dot every 2.8 degrees */
	{ 0x00000000u, 0x00007000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x007FFF80u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x00FFFF80u, 0x00000000u, 0x04000000u },
	{ 0x00000000u, 0x00FFFF80u, 0x00000000u, 0xFFF00000u },
	{ 0x00000000u, 0x003FFF80u, 0x0000000Fu, 0xFFFFE000u },
	{ 0x00FF07FFu, 0x000FFF00u, 0x00C0007Fu, 0xFFFFFFF0u },
	{ 0x03FFFFFFu, 0xC00FFE00u, 0x07F8FFFFu, 0xFFFFFFFFu },
	{ 0x0FFFFFFFu, 0xC00FF800u, 0x0FFFFFFFu, 0xFFFFFFFFu },
	{ 0x07FFFFFFu, 0x000FE000u, 0x3EFFFFFFu, 0xFFFFFFFEu },
	{ 0x07FFFFFEu, 0x070F8000u, 0x3CFFFFFFu, 0xFFFFFE70u },
	{ 0x0181FFFEu, 0x0FC00000u, 0x0CFFFFFFu, 0xFFFFC0C0u },
	{ 0x00007FFFu, 0xCFE00003u, 0x19FFFFFFu, 0xFFFF81C0u },
	{ 0x00003FFFu, 0xEFF0000Fu, 0x3FFFFFFFu, 0xFFFF8180u },
	{ 0x00001FFFu, 0xFFE00003u, 0xFFFFFFFFu, 0xFFFFC000u },
	{ 0x00000FFFu, 0xFFC00001u, 0xFFFFFFFFu, 0xFFFF8000u },
	{ 0x00000FFFu, 0xFFC00001u, 0xFFFFFFFFu, 0xFFFF0000u },
	{ 0x00000FFFu, 0xFF000003u, 0xDFE3FFFFu, 0xFFFE2000u },
	{ 0x00000FFFu, 0xFE000007u, 0x8DFFFFFFu, 0xFFFC2000u },
	{ 0x00000FFFu, 0xFC000007u, 0x057FFFFFu, 0xFFFC4000u },
	{ 0x000007FFu, 0xF8000007u, 0xF00FFFFFu, 0xFFE4C000u },
	{ 0x000003FFu, 0xF0000007u, 0xF00FFFFFu, 0xFFE10000u },
	{ 0x000001FFu, 0xE0000007u, 0xFFFFFFFFu, 0xFFE00000u },
	{ 0x000001FEu, 0x0000000Fu, 0xFFFFFFFFu, 0xFFE00000u },
	{ 0x000000FCu, 0x0000001Fu, 0xFFFFFFFFu, 0xFFE00000u },
	{ 0x0000007Cu, 0x0000001Fu, 0xFFFFF0FFu, 0xFF800000u },
	{ 0x0000003Cu, 0x0000003Fu, 0xFFFFF87Fu, 0xFF000000u },
	{ 0x0000001Eu, 0x8000003Fu, 0xFFFFF03Eu, 0x7C000000u },
	{ 0x00000003u, 0x8000003Fu, 0xFFFFE038u, 0x3C100000u },
	{ 0x00000001u, 0xC000003Fu, 0xFFFF8030u, 0x3E100000u },
	{ 0x00000000u, 0x6200001Fu, 0xFFFFC010u, 0x1E100000u },
	{ 0x00000000u, 0x07E0001Fu, 0xFFFFC010u, 0x10180000u },
	{ 0x00000000u, 0x0FF0000Fu, 0xFFFF8000u, 0x10000000u },
	{ 0x00000000u, 0x0FFC0007u, 0xFFFF0000u, 0x00C00000u },
	{ 0x00000000u, 0x0FFC0000u, 0x1FFF0000u, 0x01C00000u },
	{ 0x00000000u, 0x0FFE0000u, 0x1FFE0000u, 0x11F00000u },
	{ 0x00000000u, 0x1FFF8000u, 0x0FFE0000u, 0x0991C000u },
	{ 0x00000000u, 0x1FFFE000u, 0x0FFC0000u, 0x0400E000u },
	{ 0x00000000u, 0x0FFFE000u, 0x0FFC0000u, 0x02007800u },
	{ 0x00000000u, 0x0FFFE000u, 0x0FFC0000u, 0x00000000u },
	{ 0x00000000u, 0x07FFE000u, 0x0FFC0000u, 0x00032000u },
	{ 0x00000000u, 0x07FFC000u, 0x0FFCC000u, 0x0007A000u },
	{ 0x00000000u, 0x03FFC000u, 0x0FFCC000u, 0x001FF000u },
	{ 0x00000000u, 0x01FFC000u, 0x07F88000u, 0x003FF000u },
	{ 0x00000000u, 0x01FF8000u, 0x07F08000u, 0x00FFF800u },
	{ 0x00000000u, 0x01FF0000u, 0x07F00000u, 0x007FFC00u },
	{ 0x00000000u, 0x01FE0000u, 0x03F00000u, 0x007FFC00u },
	{ 0x00000000u, 0x03FC0000u, 0x03E00000u, 0x007FFC00u },
	{ 0x00000000u, 0x03F80000u, 0x03C00000u, 0x007DFC00u },
	{ 0x00000000u, 0x03F00000u, 0x00000000u, 0x0000FC00u },
	{ 0x00000000u, 0x03F00000u, 0x00000000u, 0x00007006u },
	{ 0x00000000u, 0x03C00000u, 0x00000000u, 0x00000006u },
	{ 0x00000000u, 0x03800000u, 0x00000000u, 0x00000004u },
	{ 0x00000000u, 0x03800000u, 0x00000000u, 0x00000008u },
	{ 0x00000000u, 0x03000000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x03000000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u },
	{ 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u },
};

static void dot(int x, int y, uint16_t c) { ST7735S_FillRect((uint8_t)x, (uint8_t)y, 1, 1, c); }
static void spot(int x, int y, int r, uint16_t c)
{
	ST7735S_FillRect((uint8_t)(x - r), (uint8_t)(y - r), (uint8_t)(2 * r + 1), (uint8_t)(2 * r + 1), c);
}
static void line(int x, int y, int x1, int y1, uint16_t c)
{
	int dx = x1 > x ? x1 - x : x - x1, dy = y1 > y ? y - y1 : y1 - y, e = dx + dy;

	for (;;) {
		int e2 = 2 * e;

		dot(x, y, c);
		if (x == x1 && y == y1)
			return;
		if (e2 >= dy) {
			e += dy;
			x += x1 > x ? 1 : -1;
		}
		if (e2 <= dx) {
			e += dx;
			y += y1 > y ? 1 : -1;
		}
	}
}
static void ring(int r, uint16_t c)
{
	int x = r, y = 0, e = 1 - r;

	while (x >= y) {
		dot(SKY_X + x, SKY_Y + y, c);
		dot(SKY_X - x, SKY_Y + y, c);
		dot(SKY_X + x, SKY_Y - y, c);
		dot(SKY_X - x, SKY_Y - y, c);
		dot(SKY_X + y, SKY_Y + x, c);
		dot(SKY_X - y, SKY_Y + x, c);
		dot(SKY_X + y, SKY_Y - x, c);
		dot(SKY_X - y, SKY_Y - x, c);
		y++;
		if (e < 0)
			e += 2 * y + 1;
		else
			e += 2 * (y - --x) + 1;
	}
}
/* the place in the circle: horizon on the edge, overhead in the centre, north up */
static void sky_xy(int32_t t, uint8_t *x, uint8_t *y)
{
	Look_t l;
	float flat, k;

	look(s_sel, t, &l);
	flat = sqrtf_(l.e * l.e + l.n * l.n);
	k = l.u <= 0 ? SKY_R : SKY_R * (1 - asinf_(l.u / l.d) * 2 / PI);
	if (flat < 1)
		flat = 1;
	*x = (uint8_t)(SKY_X + l.e / flat * k + 0.5f);
	*y = (uint8_t)(SKY_Y - l.n / flat * k + 0.5f);
}
static void draw_sky(void)
{
	static const struct { char t[2]; uint8_t x, y; } NS[] = {
		{ "N", SKY_X - 2, SKY_Y - SKY_R + 3 }, { "S", SKY_X - 2, SKY_Y + SKY_R - 9 },
		{ "E", SKY_X + SKY_R - 7, SKY_Y - 3 }, { "W", SKY_X - SKY_R + 3, SKY_Y - 3 },
	};
	bool live_ = s_phase == P_LIVE;
	int32_t t = now() - s_cur.at;
	int gone = -1;
	uint8_t x = s_dx, y = s_dy;

	if (s_track_at != s_cur.at || s_track_sat != s_sel) {
		for (int i = 0; i <= TRACK; i++)
			sky_xy(s_cur.at + s_cur.dur * i / TRACK, &s_tx_[i], &s_ty_[i]);
		s_track_at = s_cur.at;
		s_track_sat = (int8_t)s_sel;
	}
	if (live_) {
		t = t < 0 ? 0 : t > s_cur.dur ? s_cur.dur : t;
		sky_xy(s_cur.at + t, &x, &y);
		gone = (int)(t * TRACK / s_cur.dur);
	}
	if (!s_full && x == s_dx && y == s_dy)
		return;
	if (!s_full && s_dx)
		spot(s_dx, s_dy, 2, COLOR_BG);
	s_dx = live_ ? x : 0;
	s_dy = y;
	ST7735S_FillRect(SKY_X, SKY_Y - SKY_R, 1, 2 * SKY_R, COLOR_FAINT);
	ST7735S_FillRect(SKY_X - SKY_R, SKY_Y, 2 * SKY_R, 1, COLOR_FAINT);
	ring(SKY_R / 3, COLOR_FAINT);
	ring(SKY_R * 2 / 3, COLOR_FAINT);
	ring(SKY_R, COLOR_DIM);
	for (unsigned i = 0; i < 4; i++)
		UI_PrintString(NS[i].t, NS[i].x, NS[i].y, COLOR_TEXT, COLOR_BG, 1);
	for (int i = 0; i < TRACK; i++)
		line(s_tx_[i], s_ty_[i], s_tx_[i + 1], s_ty_[i + 1], i < gone ? COLOR_ACCENT : COLOR_INFO);
	spot(s_tx_[0], s_ty_[0], 1, COLOR_RX);
	spot(s_tx_[TRACK], s_ty_[TRACK], 1, COLOR_TX);
	if (live_)
		spot(x, y, 2, COLOR_WARN);
}

/* a point of the earth (direction from the centre, our meridian at zero) on the map; false if outside */
static bool map_xy(const float p[3], int *x, int *y)
{
	float lat = asinf_(p[2] / sqrtf_(p[0] * p[0] + p[1] * p[1] + p[2] * p[2])) * 180 / PI;

	*x = (int)((turn(atan2f_(p[1], p[0]) / (2 * PI)) + s_olon + 0x80000000u) >> 25);
	*y = MAP_Y + (int)((84 - lat) * MAP_H / 152);
	return lat < 84 && *y < MAP_Y + MAP_H;
}
static int32_t map_time(void) { return s_phase == P_LIVE && now() < s_cur.at ? s_cur.at : now(); }

static void draw_map(void)
{
	float p[3], q[3], c, s, flat;
	int32_t t = map_time();
	int x, y;

	if (!s_full && t - s_map_at < 10 && t >= s_map_at)
		return;
	s_map_at = t;
	ST7735S_SetWindow(0, MAP_Y, 128, MAP_H);
	for (y = 0; y < MAP_H; y++)
		for (x = 0; x < 128; x++)
			ST7735S_PushPixel(WORLD[y][x >> 5] >> (31 - (x & 31)) & 1u ? LAND : SEA);
	ST7735S_End();
	for (int i = 0; i < 200; i++) {         /* the path: one turn, dashed */
		where(s_sel, t + 30 * i, p);
		if ((i & 3) != 3 && map_xy(p, &x, &y))
			dot(x, y, COLOR_INFO);
	}
	/* who hears it now: the circle of the earth the satellite sees */
	where(s_sel, t, p);
	c = sqrtf_(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
	for (int i = 0; i < 3; i++)
		p[i] /= c;
	c = RE / c;
	s = sqrtf_(1 - c * c);
	flat = sqrtf_(p[0] * p[0] + p[1] * p[1]);
	for (int i = 0; i < 120; i++) {
		float a = (float)i * (2 * PI / 120), e = sinf_(a) * s, n = cosf_(a) * s;

		q[0] = p[0] * c - p[1] / flat * e - p[2] * p[0] / flat * n;
		q[1] = p[1] * c + p[0] / flat * e - p[2] * p[1] / flat * n;
		q[2] = p[2] * c + flat * n;
		if (map_xy(q, &x, &y))
			dot(x, y, COLOR_WARN);
	}
	if (map_xy(p, &x, &y) && x > 0 && x < 127)
		spot(x, y, 1, COLOR_WARN);
	q[0] = s_cla;
	q[1] = 0;
	q[2] = s_sla;
	if (map_xy(q, &x, &y) && x > 0 && x < 127)
		spot(x, y, 1, COLOR_TX);
}

static void khz(char *b)                    /* +8 KHZ */
{
	int w = (int)((s_shift + (s_shift < 0 ? -50 : 50)) / 100);

	Put(PutInt(Put(b, w > 0 ? "+" : ""), w), " KHZ");
}
/* text in a cell n wide: nothing to clear first */
static void cell(const char *t, int x, int y, uint16_t c, unsigned n)
{
	UI_PrintPadded(t, (uint8_t)x, (uint8_t)y, c, COLOR_BG, (uint8_t)n);
}
static void draw_graph(void)
{
	const Sat_t *a = &SAT[s_sel];
	bool live_ = s_phase == P_LIVE, sky = s_view == V_SKY;
	int32_t left = live_ ? s_cur.at + s_cur.dur - now() : s_cur.at - now();
	int y = sky ? 15 : 82;
	char b[24], *o;

	if (left < 0)
		left = 0;
	hms(b, now());
	if (s_full) {
		Clear(live_ ? "" : a->name, live_ ? "" : b);
		if (live_) {
			ST7735S_FillRect(0, 0, LCD_WIDTH, 11, GREEN_BAR);
			Put(Put(b, a->name), " RX");
			UI_PrintString(b, 2, 2, COLOR_TEXT, GREEN_BAR, 1);
		}
	} else if (!live_)
		UI_TitleBar(a->name, b);
	if (live_) {
		hms(b, now());
		right(b, 2, COLOR_TEXT, GREEN_BAR);
		mhz(b, gVfo.freq);
		cell(b, 2, y, COLOR_RX, 9);
		khz(b);
		cell(b, 62, y, COLOR_INFO, 10);
	} else {
		cell("RISES IN", 2, y, COLOR_DIM, 9);
		o = b;
		if (left >= DAY)
			o = Put(PutInt(o, (int)(left / DAY)), "D ");
		left_(o, left % DAY);
		cell(b, 62, y, COLOR_WARN, 10);
	}
	if (sky) {
		draw_sky();
		if (live_ || s_full) {
			two(b, live_ ? s_el : s_cur.el);
			cell("ELEV", 90, 30, COLOR_DIM, 6);
			UI_PrintString(b, 90, 40, COLOR_WARN, COLOR_BG, 2);
		}
		if (live_) {
			Put(Put(b, compass(heading(s_sel, map_time()))), " ");
			b[2] = 0;
			cell("AIM", 90, 62, COLOR_DIM, 6);
			UI_PrintString(b, 90, 72, COLOR_WARN, COLOR_BG, 2);
			ms(b, left);
			right_in(b, 94, COLOR_TEXT, 5);
		} else if (s_full) {
			Put(b, compass(s_cur.a0));
			cell(b, 90, 62, COLOR_RX, 6);
			Put(Put(b, "TO "), compass(s_cur.a1));
			cell(b, 90, 73, COLOR_TX, 6);
			ms(b, s_cur.dur);
			cell(b, 90, 87, COLOR_TEXT, 6);
		}
	} else {
		float p[3], h;
		int lat, lon;
		Look_t l;

		draw_map();
		where(s_sel, map_time(), p);
		h = sqrtf_(p[0] * p[0] + p[1] * p[1]);
		lat = (int)(atan2f_(p[2], h) * 180 / PI + 90.5f) - 90;
		lon = (int)(rad(turn(atan2f_(p[1], p[0]) / (2 * PI)) + s_olon) * 180 / PI + 180.5f) - 180;
		o = PutInt(Put(b, "OVER "), lat < 0 ? -lat : lat);
		o = PutInt(Put(o, lat < 0 ? "S " : "N "), lon < 0 ? -lon : lon);
		Put(o, lon < 0 ? " WEST" : " EAST");
		cell(b, 2, 93, COLOR_TEXT, 21);
		look(s_sel, map_time(), &l);
		PutInt(Put(b, "KM "), (int)l.d);
		cell(b, 2, 104, COLOR_DIM, 12);
		if (live_) {
			ms(b, left);
			right_in(b, 104, COLOR_WARN, 5);
		}
	}
	Print(9, s_note ? s_note : sky ? "PTT TALK   MENU MAP" : "PTT TALK MENU NUMBERS", COLOR_WARN);
}

/* ------------------------------------------------------------------------------------------ keys */
static void volume(int d)
{
	int v = gVfo.volume + d;

	gVfo.volume = (uint8_t)(v < 0 ? 0 : v > 15 ? 15 : v);
	RADIO_Apply();
	PutInt(Put(s_vol, "VOLUME "), gVfo.volume);
	note(s_vol);
}

/* the screens with the radio on the satellite */
static void key_air(KEY_Code_t k)
{
	int d = k == KEY_ACT_UP ? 1 : k == KEY_ACT_DOWN ? -1 : 0;

	if (k == KEY_ACT_EXIT)
		back();
	else if (k == KEY_STAR)
		volume(-1);
	else if (k == KEY_HASH)
		volume(1);
	else if (k == KEY_6) {
		s_low = !s_low;
		gVfo.power = s_low ? POWER_LOW : POWER_HIGH;
		note(s_low ? "LOW POWER" : "HIGH POWER");
	} else if (k == KEY_ACT_MENU && s_timed && s_phase != P_BLIND) {
		s_view = (uint8_t)((s_view + 1) % 3);
		show(s_phase);
	} else if (s_phase == P_NEXT) {
		if (d < 0 && s_hi) {
			s_cur = s_hist[--s_hi];
			show(P_NEXT);
		} else if (d > 0 && s_hi + 1 < s_hn) {
			s_cur = s_hist[++s_hi];
			show(P_NEXT);
		} else if (d > 0 && s_hn < HIST) {
			if (s_seek.sat < 0 || !s_seek.more)
				seek_start(s_sel, s_cur.at + s_cur.dur + 60, true);
			note("WORKING IT OUT");
		} else if (d > 0)
			note("NO MORE");
	} else if (k == KEY_0) {                /* the noise: always open (weak ones are heard too) or squelch 1 */
		s_open = !s_open;
		tune();
		note(s_open ? "NOISE: ON" : "NOISE: OFF");
	} else if (s_phase == P_BLIND) {
		if (d) {                            /* up is the row above */
			s_band = (s_band + 3 - d) % 3;
			arc();
			s_drawn = -1;
		} else if (k == KEY_ACT_MENU) {
			arc();
			on_air(P_LIVE);
		}
	} else if (k == KEY_1 || k == KEY_3) {  /* the clock was a little slow, or a little fast */
		s_clock += k == KEY_1 ? 5 : -5;
		note(k == KEY_1 ? "5 SECONDS EARLIER" : "5 SECONDS LATER");
	}
}
static void key_loc(KEY_Code_t k, int d)
{
	if (d < 0 || d != s_tap)
		s_tap = -1;
	if (k == KEY_ACT_UP)
		loc_turn(1);
	else if (k == KEY_ACT_DOWN)
		loc_turn(-1);
	else if (k == KEY_STAR)
		s_pos = (uint8_t)(s_pos ? s_pos - 1 : 6);
	else if (k == KEY_HASH)
		s_pos = (uint8_t)(s_pos < 6 ? s_pos + 1 : 0);
	else if (k == KEY_ACT_MENU)
		loc_done();
	else if (d >= 0 && (s_pos == 2 || s_pos == 3))
		s_ed[s_pos++] = (char)('0' + d);
	else if (d >= 0)
		loc_tap(d);
}
static void set_turn(int d)                 /* the arrows change the digit; the tens stop at their highest */
{
	static const char TOP[] = "3919992959";
	char c = (char)(s_dig[s_pos] + d);

	s_dig[s_pos] = c > TOP[s_pos] ? '0' : c < '0' ? TOP[s_pos] : c;
}
static void key_set(KEY_Code_t k, int d)
{
	s_note = 0;
	if (d >= 0) {
		s_dig[s_pos] = (char)('0' + d);
		if (s_pos < 9)
			s_pos++;
	} else if (k == KEY_STAR)
		s_pos = (uint8_t)(s_pos ? s_pos - 1 : 0);
	else if (k == KEY_ACT_UP || k == KEY_ACT_DOWN)
		set_turn(k == KEY_ACT_UP ? 1 : -1);
	else if (k == KEY_HASH)
		no_time();
	else if (k == KEY_ACT_MENU)
		set_done();
}

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);

	if (RADIO_State() == RADIO_TX)
		return APPS_STAY;
	s_changed = true;
	if (s_own || s_phase == P_NEXT || s_phase == P_BLIND || s_phase == P_LIVE) {
		key_air(k);
		return APPS_STAY;
	}
	if (k == KEY_ACT_EXIT) {
		if (s_phase == P_LOC && s_has_loc) {
			if (s_timed)
				show(P_LIST);
			else
				set_from(guess());
			return APPS_STAY;
		}
		return APPS_EXIT;
	}
	if (s_phase == P_LOC)
		key_loc(k, d);
	else if (s_phase == P_SET)
		key_set(k, d);
	else if (s_phase == P_ASK) {
		if (k == KEY_ACT_MENU) {
			s_timed = true;
			seek_reset();
			show(P_LIST);
		} else if (k == KEY_0)
			set_from(now());
		else if (k == KEY_HASH)
			no_time();
	} else if (s_phase == P_LIST) {
		s_note = 0;
		if (k == KEY_ACT_UP)
			s_sel = (s_sel + SATS - 1) % SATS;
		else if (k == KEY_ACT_DOWN)
			s_sel = (s_sel + 1) % SATS;
		else if (k == KEY_ACT_MENU)
			open_sat();
		else if (k == KEY_0)
			set_from(guess());
		else if (k == KEY_HASH)
			set_loc();
	}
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
		if (e[i].contact == KEY_HASH)
			(void)key(KEY_HASH);
		else if ((e[i].contact == INPUT_PTT_A || e[i].contact == INPUT_PTT_B) && !s_talk && s_phase == P_LIST)
			note("OPEN A SAT FIRST");
	}
}

/* ------------------------------------------------------------------------------------------ app */
static bool kept_ok(void)
{
	static const char TOP[] = "RR99XX";

	for (int i = 0; i < 6; i++)
		if (s_kept.loc[i] < (i == 2 || i == 3 ? '0' : 'A') || s_kept.loc[i] > TOP[i])
			return false;
	return !s_kept.loc[6] && s_kept.tz >= -24 && s_kept.tz <= 28;
}

static void enter(void)
{
	const InputFeature_t *f = (const InputFeature_t *)SYS_Feature(SYS_FEATURE_INPUT, INPUT_FEATURE_REV);
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1);

	s_in = f && f->size >= sizeof(InputFeature_t) && f->claim(CLAIMS) ? f : 0;
	s_own = s_talk = s_tx = s_timed = false;
	s_sel = 0;
	s_track_sat = -1;
	s_clock = 0;
	s_ms = SYSTEM_Ms();
	seek_reset();
	if (!s_in) {
		show(P_ERROR);
		return;
	}
	s_has_loc = st && st->load(STORE_KEY, &s_kept, sizeof s_kept) == sizeof s_kept && kept_ok();
	if (!s_has_loc) {
		s_kept.clock = -1;
		set_loc();
		return;
	}
	place();
	/* the radio has not been switched off since (perhaps): the time from before, to confirm */
	if (s_kept.clock >= 0 && s_ms >= s_kept.ms) {
		s_clock = s_kept.clock;
		s_ms = s_kept.ms;
		show(P_ASK);
		return;
	}
	set_from(guess());
}

static void leave(void)
{
	release();
	if (s_in)
		s_in->release(CLAIMS);
	s_in = 0;
	s_talk = false;
}

/* the voice: 6 dB a block, like the system bar */
static int mic_level(void)
{
	unsigned a = BK4819_ReadRegister(0x64) & 0x7FFFu;
	int n = 0;

	for (a >>= 3; a; a >>= 1)
		n++;
	return n;
}

static void air_tick(bool second)
{
	bool tx = RADIO_State() == RADIO_TX;
	const char *why = APP_TxRefused();

	if (tx != s_tx) {
		s_tx = tx;
		s_tx_at = gAppsUptimeMs;
		s_level = 0;
		s_full = true;
		second = true;
	}
	if (second && !tx) {
		doppler();
		tune();
	}
	if (!tx && s_phase == P_LIVE && now() - s_cur.at > s_cur.dur) {       /* it has set */
		release();
		RADIO_Beep(800, 200);
		show(P_LIST);
		note("IT HAS SET");
		return;
	}
	if (!tx)
		talk(true);
	if (why && !s_note)
		note(why);
	if ((tx || s_phase == P_LIVE) && gAppsUptimeMs - s_level_at >= 200u) {
		int l = tx ? mic_level() : ((int)RADIO_Rssi() / 2 - 160 + 128) / 5;

		s_level_at = gAppsUptimeMs;
		s_level = l < 0 ? 0 : l > 12 ? 12 : l;
		if (tx || !s_timed || s_view == V_NUM)
			bar(tx ? 63 : 54, s_level, tx ? COLOR_TX : COLOR_RX);
	}
}

static AppsResult_t tick(bool full)
{
	bool second;

	s_full |= full;
	if (s_phase == P_ERROR) {
		if (s_full) {
			Clear("SAT TALK", "");
			Print(3, "SYSTEM TOO OLD", COLOR_WARN);
			Print(5, "UPDATE THE FIRMWARE", COLOR_DIM);
			Print(9, "EXIT QUIT", COLOR_DIM);
		}
		s_full = false;
		return APPS_STAY;
	}
	contacts();
	if (s_note && gAppsUptimeMs - s_note_at > 2500u) {
		s_note = 0;
		s_changed = true;
	}
	if (s_phase == P_LIST || (s_phase == P_NEXT && s_seek.sat >= 0 && s_seek.more))
		seek_tick();
	second = now() != s_drawn;
	if (s_phase == P_NEXT && second && !s_hi && s_cur.at - EARLY <= now()) {
		if (!s_tx)
			RADIO_Beep(1200, 200);
		on_air(P_LIVE);
	}
	if (s_phase == P_NEXT || s_phase == P_BLIND || s_phase == P_LIVE)
		air_tick(second);
	if (!s_full && !s_changed && (!second || s_phase == P_SET || s_phase == P_LOC))
		return APPS_STAY;
	s_drawn = now();
	if (s_full)
		s_level_at = 0;
	if (s_tx)
		draw_live();
	else if (s_phase == P_LOC)
		draw_loc();
	else if (s_phase == P_ASK)
		draw_ask();
	else if (s_phase == P_SET)
		draw_set();
	else if (s_phase == P_LIST)
		draw_list();
	else if (s_timed && s_view && (s_phase == P_NEXT || s_phase == P_LIVE))
		draw_graph();
	else if (s_phase == P_NEXT)
		draw_next();
	else if (s_phase == P_BLIND)
		draw_blind();
	else
		draw_live();
	s_full = s_changed = false;
	return APPS_STAY;
}

static bool busy(void) { return true; }     /* no dual watch and no calls on top */

USER_APP_FULL("SAT TALK", enter, key, tick, leave, false, true,
	"MENU    OPEN\nUP/DN   CHOOSE\n0       TIME / NOISE\n#       LOCATOR\nON A SATELLITE:\nMENU    SKY, MAP\nPTT     TALK\n*/#     VOLUME\n6       POWER\n1/3     TIME +-5 S\nEXIT    BACK",
	busy);
