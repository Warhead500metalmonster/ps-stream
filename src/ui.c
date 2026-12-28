// Custom-painted interface, included from main.c. Immediate mode: ui_frame() draws the current
// page and handles input in one pass, and runs again after every mouse or status change.

#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <dbghelp.h>
#include <psapi.h>
#include <math.h>
#include <shellapi.h>

#include "i18n.c"

#define UI_W 920
#define WEAK_SIGNAL 50 // Wi-Fi signal percent below which distance is the likely problem
#define WEAK_WINDOW_MS 30000
#define TIMER_UPDATE_RECHECK 4
#define WEAK_LOST_FRAMES 30
#define WEAK_DROPOUTS 3
#define WEAK_REPEAT_MS 300000
// Weak windows in a row before saying a modem restart is what helps: 2 minutes, longer than a passing burst
#define WEAK_STREAK_MODEM 4
// 3 frames missing over and over is the loop of a bitrate too tight for the PS5's repair frames:
// 1852 times in 38 min at 6 Mbps on 2026-12-01, none at 28.5 Mbps. Lowering the quality, as the
// warning used to suggest, makes it worse, so then the warning offers a higher one.
#define LOOP_GAPS3 12 // in one warning window of 30 s
#define LOOP_RAISE_BELOW_KBPS 28500
// A loop that stays through this many windows in a row, though each asked for a fresh picture, gets a
// new connection. On 2026-12-05 loops ran for 20 minutes and more, and restarting the app ended one at
// once. The fresh picture never ended one (3 loops of 2026-12-12 and 12-13), and the new connection
// ended both of 2026-12-13, so it comes after one try, a minute in. At most once in LOOP_RESTART_REST_MS,
// so a link that loops anyway isn't cut again and again.
#define LOOP_RESTART_WINDOWS 2
#define LOOP_RESTART_REST_MS 600000
// The PC downloading this much on top of the stream, with the PC to modem link weak too, is what made
// the sound break up on 2026-12-12: 16 to 20 Mbps down on the PC's 2.4 GHz Wi-Fi, ping to the modem
// up to 295 ms, for a stream of 0.9 Mbps
#define PC_UPLOAD_BUSY_MBPS 2.5
#define PC_DOWNLOAD_BUSY_MBPS 8
// The PC's leg counts as fine at most this many lost pings in 30 and no reply slower than this
#define MODEM_OK_LOST 2
#define MODEM_OK_MS 150
#define WIFI_MOVED_RECENT_MS 90000 // a router's channel move this recent explains a dropout
// A test copy must never find, or be stopped by, the copy someone is using
#ifdef PSSTREAM_TEST
#define WINDOW_CLASS L"PSStreamTestWindow"
#define INSTANCE_MUTEX L"PSStreamTestInstance"
#else
#define WINDOW_CLASS L"PSStreamWindow"
#define INSTANCE_MUTEX L"PSStreamSingleInstance"
#endif
#define UI_H 662

#define COLOR(a, r, g, b) ((ARGB)(((ARGB)(a) << 24) | ((ARGB)(r) << 16) | ((ARGB)(g) << 8) | (ARGB)(b)))
#define WHITE(a) COLOR(a, 255, 255, 255)
#define C_TEXT WHITE(255)
#define C_MUTED WHITE(165)
// PlayStation blue on deep navy, with white for whatever has focus, like the console's own menus
#define C_ACCENT COLOR(255, 8, 108, 220) // the blue of the icon
#define C_ICE COLOR(255, 169, 216, 255) // the lower half of its S
#define C_GREEN COLOR(255, 74, 222, 128)
#define C_AMBER COLOR(255, 251, 191, 36)
#define C_DARK COLOR(255, 24, 26, 31)
#define C_FIELD COLOR(255, 20, 32, 58)
#define C_FIELD_RGB RGB(20, 32, 58)
#define C_GLASS COLOR(112, 12, 28, 64) // panels and tiles, letting the background show through
#define C_BAR COLOR(214, 7, 17, 40)
#define C_NAVY_TOP RGB(4, 20, 58)

#define ICON_AUDIO L""
#define ICON_VIDEO L""
#define ICON_GEAR L""
#define ICON_CHECK L"\uE73E"
#define ICON_SYNC L"\uE895"
#define ICON_INFO L"\uE946"
#define ICON_VOLUME L"\uE995"
#define ICON_MUTED L"\uE74F"
#define ICON_GAMEPAD L"\uE7FC"
#define ICON_STEP_FIND L"\uE721"
#define ICON_STEP_ACCOUNT L"\uE77B"
#define ICON_STEP_CODE L"\uE8D7"

#define GRAPH_SECONDS 120

enum { UI_NONE, UI_NAV0, UI_NAV1, UI_NAV2, UI_NAV3, UI_AUDIO, UI_VIDEO, UI_MUTE, UI_LOWER, UI_HK_MUTE, UI_DETAILS, UI_ADVANCED, UI_SIMPLE, UI_APPLY, UI_FIND, UI_LOGIN, UI_ACCOUNT_CLEAR, UI_PAIR, UI_REPAIR,
	UI_DEVICE, UI_HK_AUDIO, UI_HK_VIDEO, UI_HW, UI_RECONNECT, UI_WIFI, UI_AUTOSTART, UI_AUTOWAKE, UI_GAMEPAD, UI_WINSTART, UI_TRAY, UI_QUICK_VOLUME, UI_WAKE, UI_SWIPE, UI_UPDATE_NOW, UI_OPEN_LOGS, UI_OPEN_REPO, UI_BITRATE, UI_AO_BITRATE, UI_VOLUME, UI_BUFFER, UI_LOSS, UI_AUDIO_ONLY, UI_TOUR_SKIP, UI_TOUR_BACK, UI_TOUR_NEXT, UI_TOUR_AGAIN, UI_PAD_ON, UI_FRAMEGEN, UI_UPSCALE, UI_UPSCALE0, UI_UPSCALE1, UI_UPSCALE2, UI_UPSCALE3, UI_SHARPEN, UI_VIVID, UI_AUTO_QUALITY, UI_PAD_RUMBLE, UI_PAD_DEAD, UI_PAD_TRIGGERS, UI_PAD_SHAKE, UI_PAD_STIFF, UI_DRIFT, UI_DRIFT_CLEAR, UI_FIX, UI_FIX_GO, UI_FIX_NO, UI_FIX_OLD, UI_MINI, UI_HK_MINI, UI_IDS,
	UI_PRESET0 = 84, UI_RES0 = 92, UI_FPS0 = 98, UI_CODEC0 = 102, UI_LANG0 = 106, UI_FG0 = 112, UI_MAX = 120 };
// Two widgets with one number pull the same animation both ways, and both stop halfway
_Static_assert(UI_IDS <= UI_PRESET0, "the widget numbers run into the presets");

static struct {
	GpGraphics *gx;
	GpFont *small, *body, *semi, *title, *big, *icon, *icon_big, *icon_large, *icon_huge;
	ARGB slider_fill;
	GpStringFormat *fmt;
	HDC back_dc, bg_dc;
	HBITMAP back_bmp;
	HWND edits[3];
	float anim_values[UI_MAX * 2], anim_step;
	bool anim_set[UI_MAX * 2], animating;
	double anim_last;
	int timer_ticks;
	short graph_fps[GRAPH_SECONDS], graph_lost[GRAPH_SECONDS]; // the last two minutes, oldest first
	int graph_n, graph_lost_seen;
	bool graph_odd, sharpen_unsaved, vivid_unsaved;
	bool pad_unsaved;
	bool details, advanced, was_live, weak, volume_unsaved;
	int weak_lost, weak_drops, weak_streak;
	unsigned loop_gaps_seen, loop_gaps3_seen; // frame gap counts at the last warning window
	int loop_windows; // warning windows in a row that were a frame loss loop
	DWORD loop_restart_at; // when a loop last got a new connection
	bool loop; // the last warning was the 3-frame loop, so its button raises the quality
	double loss_peak; // highest packet loss seen in the current window, for the log
	ULONG64 wifi_in, wifi_out; // bytes the PC's Wi-Fi had moved at the last window, for the log
	DWORD wifi_at;
	DWORD weak_checked_at, weak_shown_at;
	bool pad_seen; // a gamepad is plugged in while the gamepad setting is off
	DWORD pad_checked_at, pad_offer_at;
	HICON logo;
	UINT taskbar_created;
	bool in_tray, note_icon; // the icon is there for good, or only for a note
	DWORD note_icon_at;
	HBRUSH field_brush;

	int page;
	Settings draft;
	float mx, my;
	bool press, release;
	int active, released_id, capturing;
	bool again, open_device_menu, in_frame, logging_in, repairing;
	const wchar_t *tip;
	RectF rects[UI_MAX];
	bool rect_set[UI_MAX];
	int hot_id;
	int focus, key_click, key_step; // the widget Tab chose, one pressed with a key, and a slider moved with one
	int tour; // step of the first-run tour plus one, 0 when it isn't showing
	bool tour_pending;
	RectF card_rects[2]; // audio and video cards, for the tour's spotlight
	char **devices;
	int device_count;
} ui;

static float F(float v) { return v * g.dpi / 96.0f; }
static void tour_start(void);

// ---------- drawing ----------

static GpPath *path_round(float x, float y, float w, float h, float r)
{
	GpPath *p;
	GdipCreatePath(FillModeAlternate, &p);
	float d = r * 2;
	GdipAddPathArc(p, x, y, d, d, 180, 90);
	GdipAddPathArc(p, x + w - d, y, d, d, 270, 90);
	GdipAddPathArc(p, x + w - d, y + h - d, d, d, 0, 90);
	GdipAddPathArc(p, x, y + h - d, d, d, 90, 90);
	GdipClosePathFigure(p);
	return p;
}

static void fill_round(float x, float y, float w, float h, float r, ARGB color)
{
	x = F(x); y = F(y); w = F(w); h = F(h); r = F(r);
	GpPath *p = path_round(x, y, w, h, r);
	GpSolidFill *b;
	GdipCreateSolidFill(color, &b);
	GdipFillPath(ui.gx, (GpBrush *)b, p);
	GdipDeleteBrush((GpBrush *)b);
	GdipDeletePath(p);
}

static void stroke_round(float x, float y, float w, float h, float r, float width, ARGB color)
{
	x = F(x); y = F(y); w = F(w); h = F(h); r = F(r);
	GpPath *p = path_round(x, y, w, h, r);
	GpPen *pen;
	GdipCreatePen1(color, F(width), UnitPixel, &pen);
	GdipDrawPath(ui.gx, pen, p);
	GdipDeletePen(pen);
	GdipDeletePath(p);
}

static void text(const wchar_t *s, GpFont *font, float x, float y, float w, float h, ARGB color, int halign, int valign)
{
	s = tr(s);
	RectF r = { F(x), F(y), F(w), F(h) };
	GpSolidFill *b;
	GdipCreateSolidFill(color, &b);
	GdipSetStringFormatAlign(ui.fmt, (StringAlignment)halign);
	GdipSetStringFormatLineAlign(ui.fmt, (StringAlignment)valign);
	GdipDrawString(ui.gx, s, -1, font, &r, ui.fmt, (GpBrush *)b);
	GdipDeleteBrush((GpBrush *)b);
}

static void dot(float x, float y, float d, ARGB color)
{
	fill_round(x, y, d, d, d / 2, color);
}

// A soft wave rising from the bottom of the given area, in device pixels.
static void wave(GpGraphics *gx, float x, float y, float w, float h, float start, float c1, float c2, float end, ARGB color)
{
	GpPath *p;
	GdipCreatePath(FillModeAlternate, &p);
	GdipAddPathBezier(p, x, y + h * start, x + w * 0.33f, y + h * c1, x + w * 0.66f, y + h * c2, x + w, y + h * end);
	GdipAddPathLine(p, x + w, y + h * end, x + w, y + h);
	GdipAddPathLine(p, x + w, y + h, x, y + h);
	GdipClosePathFigure(p);
	GpSolidFill *b;
	GdipCreateSolidFill(color, &b);
	GdipFillPath(gx, (GpBrush *)b, p);
	GdipDeleteBrush((GpBrush *)b);
	GdipDeletePath(p);
}

static void glow(GpGraphics *gx, float cx, float cy, float radius, ARGB color)
{
	GpPath *p;
	GdipCreatePath(FillModeAlternate, &p);
	GdipAddPathEllipse(p, cx - radius, cy - radius, radius * 2, radius * 2);
	GpPathGradient *b;
	GdipCreatePathGradientFromPath(p, &b);
	GdipSetPathGradientCenterColor(b, color);
	ARGB edge = color & 0x00ffffff;
	INT count = 1;
	GdipSetPathGradientSurroundColorsWithCount(b, &edge, &count);
	GdipFillPath(gx, (GpBrush *)b, p);
	GdipDeleteBrush((GpBrush *)b);
	GdipDeletePath(p);
}

// The icon's S as two halves, in device pixels. The numbers are those of docs/icon.svg, on its 100 by
// 100 square, which lands at x, y with the given size.
static void mark_draw(GpGraphics *gx, float x, float y, float size, ARGB top, ARGB bottom)
{
	GpPath *p;
	GdipCreatePath(FillModeAlternate, &p);
	GdipAddPathLine(p, 79, 15, 41, 15);
	GdipAddPathArc(p, 20, 15, 42, 42, 270, -180);
	GdipAddPathLine(p, 42.9f, 57, 52.7f, 43);
	GdipAddPathArc(p, 34, 29, 14, 14, 90, 180);
	GdipAddPathLine(p, 41, 29, 69.2f, 29);
	GdipClosePathFigure(p);
	GdipTranslateWorldTransform(gx, x, y, MatrixOrderPrepend);
	GdipScaleWorldTransform(gx, size / 100, size / 100, MatrixOrderPrepend);
	for(int half = 0; half < 2; half++)
	{
		GpSolidFill *b;
		GdipCreateSolidFill(half ? bottom : top, &b);
		GdipFillPath(gx, (GpBrush *)b, p);
		GdipDeleteBrush((GpBrush *)b);
		// The lower half is the upper one turned around the middle
		GdipTranslateWorldTransform(gx, 100, 100, MatrixOrderPrepend);
		GdipRotateWorldTransform(gx, 180, MatrixOrderPrepend);
	}
	GdipResetWorldTransform(gx);
	GdipDeletePath(p);
}

static void background_paint(GpGraphics *gx)
{
	float w = F(UI_W), h = F(UI_H);
	GpPointF a = { 0, 0 }, b = { 0, h };
	GpLineGradient *grad;
	GdipCreateLineBrush(&a, &b, COLOR(255, 4, 20, 58), COLOR(255, 1, 5, 18), WrapModeTile, &grad);
	GdipFillRectangle(gx, (GpBrush *)grad, 0, 0, w, h);
	GdipDeleteBrush((GpBrush *)grad);
	glow(gx, w * 0.92f, h * 0.04f, w * 0.58f, COLOR(100, 10, 123, 234));
	glow(gx, w * 0.04f, h * 0.98f, w * 0.46f, COLOR(70, 0, 60, 190));
	glow(gx, w * 0.45f, h * 0.55f, w * 0.40f, COLOR(26, 0, 140, 255));
	wave(gx, 0, 0, w, h, 0.62f, 0.86f, 0.30f, 0.58f, COLOR(8, 140, 190, 255));
	wave(gx, 0, 0, w, h, 0.84f, 0.62f, 0.98f, 0.70f, COLOR(10, 140, 190, 255));
	// The icon's S, large and faint, reaching out of the lower right corner
	GdipSetSmoothingMode(gx, SmoothingModeAntiAlias);
	mark_draw(gx, w * 0.46f, h * 0.20f, w * 0.62f, WHITE(9), COLOR(16, 169, 216, 255));
}

// ---------- widgets ----------

typedef struct { bool hot, click, held; } Hit;

// Eases a value toward its target; frames keep coming until it gets there. A widget's second
// value (its on/off state, beside its hover) lives at id + UI_MAX.
static float anim(int slot, float target)
{
	float *v = &ui.anim_values[slot];
	if(!ui.anim_set[slot])
	{
		ui.anim_set[slot] = true;
		*v = target;
		return target;
	}
	*v += (target - *v) * ui.anim_step;
	if(fabsf(target - *v) < 0.004f)
		*v = target;
	else
		ui.animating = true;
	return *v;
}

static ARGB mix(ARGB a, ARGB b, float t)
{
	ARGB out = 0;
	for(int shift = 0; shift < 32; shift += 8)
	{
		float ca = (float)((a >> shift) & 255), cb = (float)((b >> shift) & 255);
		out |= (ARGB)(ca + (cb - ca) * t + 0.5f) << shift;
	}
	return out;
}

static bool mouse_in(float x, float y, float w, float h)
{
	return ui.mx >= F(x) && ui.mx < F(x + w) && ui.my >= F(y) && ui.my < F(y + h);
}

static Hit hit(int id, float x, float y, float w, float h)
{
	RectF r = { x, y, w, h };
	ui.rects[id] = r;
	ui.rect_set[id] = true;
	Hit out;
	out.hot = mouse_in(x, y, w, h);
	if(ui.press && out.hot)
	{
		ui.active = id;
		ui.press = false;
	}
	out.held = ui.active == id;
	out.click = (ui.release && ui.released_id == id && out.hot) || ui.key_click == id;
	return out;
}

static bool pill_button(int id, const wchar_t *label, float x, float y, float w, float h, bool primary, bool enabled)
{
	Hit b = hit(id, x, y, w, h);
	ARGB bg, fg;
	if(!enabled)
	{
		bg = WHITE(30);
		fg = WHITE(110);
	}
	else if(primary)
	{
		bg = mix(WHITE(255), WHITE(200), anim(id, b.held ? 1.0f : b.hot ? 0.5f : 0));
		fg = C_DARK;
	}
	else
	{
		bg = mix(WHITE(32), WHITE(72), anim(id, b.held ? 1.0f : b.hot ? 0.55f : 0));
		fg = C_TEXT;
	}
	fill_round(x, y, w, h, h / 2, bg);
	text(label, ui.semi, x, y, w, h, fg, 1, 1);
	return enabled && b.click;
}

static bool chip(int id, const wchar_t *label, float x, float y, float w, float h, bool selected)
{
	Hit b = hit(id, x, y, w, h);
	float on = anim(id + UI_MAX, selected ? 1.0f : 0);
	fill_round(x, y, w, h, 10, mix(mix(WHITE(22), WHITE(46), anim(id, b.hot ? 1.0f : 0)), C_ACCENT, on));
	if(on > 0)
		stroke_round(x + 0.5f, y + 0.5f, w - 1, h - 1, 10, 1.5f, WHITE((int)(150 * on)));
	text(label, ui.semi, x, y, w, h, mix(WHITE(215), C_TEXT, on), 1, 1);
	return b.click;
}

static bool switch_toggle(int id, float x, float y, bool on)
{
	Hit b = hit(id, x, y, 46, 26);
	float t = anim(id + UI_MAX, on ? 1.0f : 0);
	fill_round(x, y, 46, 26, 13, mix(mix(WHITE(45), WHITE(70), anim(id, b.hot ? 1.0f : 0)), C_ACCENT, t));
	dot(x + 3 + 20 * t, y + 3, 20, WHITE(255));
	return b.click;
}

static bool slider(int id, float x, float y, float w, int *value, int min, int max)
{
	Hit b = hit(id, x - 8, y, w + 16, 28);
	int old = *value;
	if(b.held)
	{
		float t = (ui.mx - F(x)) / F(w);
		t = t < 0 ? 0 : t > 1 ? 1 : t;
		*value = min + (int)(t * (max - min) + 0.5f);
	}
	else if(ui.key_step && ui.focus == id)
	{
		int step = (max - min) / 20 > 1 ? (max - min) / 20 : 1;
		*value += ui.key_step * step;
		*value = *value < min ? min : *value > max ? max : *value;
	}
	float t = (float)(*value - min) / (max - min);
	fill_round(x, y + 12, w, 4, 2, WHITE(45));
	fill_round(x, y + 12, w * t, 4, 2, ui.slider_fill);
	float grow = anim(id, b.held || b.hot ? 1.0f : 0) * 2;
	dot(x + w * t - 8 - grow / 2, y + 6 - grow / 2, 16 + grow, mix(WHITE(230), WHITE(255), grow / 2));
	return *value != old;
}

// Large soft shapes are the slowest thing to paint and hardly ever change, so each is kept as a
// finished picture. Only something of the same size and kind can reuse one.
#define LAYER_COUNT 16
#define LAYER_MARGIN 14
typedef struct { GpBitmap *image; float x, y, w, h; int kind, left, top, width, height; } Layer;
static Layer layers[LAYER_COUNT];
static int layer_next;
static Layer *layer_current;
static GpGraphics *layer_saved_gx;

static bool layer_begin(float x, float y, float w, float h, int kind)
{
	for(int i = 0; i < LAYER_COUNT; i++)
	{
		Layer *l = &layers[i];
		if(l->image && l->x == x && l->y == y && l->w == w && l->h == h && l->kind == kind)
		{
			layer_current = l;
			return false;
		}
	}
	Layer *l = &layers[layer_next];
	layer_next = (layer_next + 1) % LAYER_COUNT;
	if(l->image)
		GdipDisposeImage((GpImage *)l->image);
	l->x = x;
	l->y = y;
	l->w = w;
	l->h = h;
	l->kind = kind;
	l->left = (int)F(x - LAYER_MARGIN);
	l->top = (int)F(y - LAYER_MARGIN);
	l->width = (int)F(w + LAYER_MARGIN * 2) + 2;
	l->height = (int)F(h + LAYER_MARGIN * 2) + 2;
	GdipCreateBitmapFromScan0(l->width, l->height, 0, PixelFormat32bppPARGB, NULL, &l->image);
	layer_saved_gx = ui.gx;
	GdipGetImageGraphicsContext((GpImage *)l->image, &ui.gx);
	GdipSetSmoothingMode(ui.gx, SmoothingModeAntiAlias);
	GdipTranslateWorldTransform(ui.gx, (float)-l->left, (float)-l->top, MatrixOrderPrepend);
	layer_current = l;
	return true;
}

static void layer_end(void)
{
	GdipDeleteGraphics(ui.gx);
	ui.gx = layer_saved_gx;
}

static void layer_draw(void)
{
	Layer *l = layer_current;
	GdipSetInterpolationMode(ui.gx, InterpolationModeNearestNeighbor);
	GdipSetPixelOffsetMode(ui.gx, PixelOffsetModeHalf);
	GdipDrawImageRectI(ui.gx, (GpImage *)l->image, l->left, l->top, l->width, l->height);
	GdipSetPixelOffsetMode(ui.gx, PixelOffsetModeDefault);
}

static void shadow(float x, float y, float w, float h, float r)
{
	for(int i = 7; i >= 1; i -= 2)
		fill_round(x - i, y - i + 5, w + i * 2, h + i * 2, r + i, COLOR(13, 0, 0, 0));
}

static void panel(float x, float y, float w, float h)
{
	if(layer_begin(x, y, w, h, 0))
	{
		shadow(x, y, w, h, 22);
		fill_round(x, y, w, h, 22, C_GLASS);
		stroke_round(x, y, w, h, 22, 1, WHITE(22));
		layer_end();
	}
	layer_draw();
}

static void heading(const wchar_t *s, float x, float y)
{
	fill_round(x, y + 6, 3, 11, 1.5f, C_ACCENT);
	text(s, ui.semi, x + 10, y, 300, 22, C_MUTED, 0, 1);
}

static void row_label(const wchar_t *s, const wchar_t *tip, float x, float y, float w)
{
	text(s, ui.body, x, y, 130, 30, C_TEXT, 0, 1);
	if(mouse_in(x, y, w, 34))
		ui.tip = tip;
}

// ---------- behaviour ----------

static void settings_commit(const Settings *s)
{
	bool device_changed = strcmp(s->device, g.settings.device) != 0;
	EnterCriticalSection(&g.lock);
	g.settings = *s;
	LeaveCriticalSection(&g.lock);
	ui.draft = *s;
	if(device_changed)
		g.audio_reopen = 1;
#ifndef PSSTREAM_TEST
	win_start_set(s->win_start != 0);
#else
	if(!g.test_hidden || GetEnvironmentVariableW(L"PSSTREAM_TEST_WINSTART", NULL, 0))
		win_start_set(s->win_start != 0);
#endif
	config_save_settings(s);
	SetEvent(g.wake);
}

static UINT hotkey_mods(int hotkey)
{
	int f = HIBYTE(hotkey);
	return MOD_NOREPEAT | (f & HOTKEYF_CONTROL ? MOD_CONTROL : 0) | (f & HOTKEYF_ALT ? MOD_ALT : 0) | (f & HOTKEYF_SHIFT ? MOD_SHIFT : 0);
}

static bool hotkeys_register(const Settings *s)
{
	UnregisterHotKey(g.hwnd, HOTKEY_AUDIO);
	UnregisterHotKey(g.hwnd, HOTKEY_VIDEO);
	UnregisterHotKey(g.hwnd, HOTKEY_MUTE);
	UnregisterHotKey(g.hwnd, HOTKEY_MINI);
	bool ok = true;
	if(LOBYTE(s->hotkey_audio))
		ok = RegisterHotKey(g.hwnd, HOTKEY_AUDIO, hotkey_mods(s->hotkey_audio), LOBYTE(s->hotkey_audio)) && ok;
	if(LOBYTE(s->hotkey_video))
		ok = RegisterHotKey(g.hwnd, HOTKEY_VIDEO, hotkey_mods(s->hotkey_video), LOBYTE(s->hotkey_video)) && ok;
	if(LOBYTE(s->hotkey_mute))
		ok = RegisterHotKey(g.hwnd, HOTKEY_MUTE, hotkey_mods(s->hotkey_mute), LOBYTE(s->hotkey_mute)) && ok;
	if(LOBYTE(s->hotkey_mini))
		ok = RegisterHotKey(g.hwnd, HOTKEY_MINI, hotkey_mods(s->hotkey_mini), LOBYTE(s->hotkey_mini)) && ok;
	return ok;
}

static void hotkey_name(int hotkey, wchar_t *out, size_t n)
{
	int f = HIBYTE(hotkey), vk = LOBYTE(hotkey);
	if(!vk)
	{
		swprintf(out, n, L"Yok");
		return;
	}
	wchar_t key[32];
	LONG scan = (LONG)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16;
	if(vk >= VK_PRIOR && vk <= VK_DELETE)
		scan |= 1 << 24; // Home, arrows and friends are extended keys
	if(!GetKeyNameTextW(scan, key, 32))
		swprintf(key, 32, L"%d", vk);
	swprintf(out, n, L"%ls%ls%ls%ls", f & HOTKEYF_CONTROL ? L"Ctrl+" : L"", f & HOTKEYF_ALT ? L"Alt+" : L"", f & HOTKEYF_SHIFT ? L"Shift+" : L"", key);
}

static void show_page(int page)
{
	if((page == PAGE_SETTINGS || page == PAGE_PAD) && ui.page != page)
		ui.draft = settings_get();
	ui.page = page;
	ui.capturing = 0;
	ui.again = true;
	for(int i = 0; i < 3; i++)
		ShowWindow(ui.edits[i], page == PAGE_PAIR ? SW_SHOW : SW_HIDE);
	SetFocus(g.hwnd);
}

static void volume_set(int volume)
{
	EnterCriticalSection(&g.lock);
	g.settings.volume = volume;
	LeaveCriticalSection(&g.lock);
	ui.draft.volume = volume;
	ui.volume_unsaved = true; // Dragging changes it many times a second, so it's saved on release
}

static void toggle(int which)
{
	if(!g.paired)
	{
		show_page(PAGE_PAIR);
		set_status(L"Önce PS5'i eşleştir");
		return;
	}
	char host[256];
	get_text(ID_HOST, host, sizeof(host));
	host_set(host);
	if(!host[0])
	{
		show_page(PAGE_PAIR);
		set_status(L"PS5 IP adresini gir veya Otomatik bul'a bas");
		return;
	}
	if(which == UI_AUDIO)
		g.want_audio = !g.want_audio;
	else
	{
		g.want_video = !g.want_video;
		config_set_int("autostart_video", g.want_video);
	}
	SetEvent(g.wake);
}

static void audio_only_select(void)
{
	if(!g.want_audio)
		toggle(UI_AUDIO);
	if(g.want_audio && g.want_video)
	{
		g.want_video = 0;
		config_set_int("autostart_video", 0);
		SetEvent(g.wake);
	}
}

static void mute_toggle(void)
{
	g.muted = !g.muted;
	set_status(g.muted ? L"Ses kısıldı. Bağlantı açık, açınca hemen geri gelir" : L"Ses geri açıldı");
}

// The small picture in a corner. Without video there's nothing to make small, so it turns that on too.
static void mini_toggle(void)
{
	if(!g.want_video)
	{
		toggle(UI_VIDEO);
		if(!g.want_video)
			return; // not paired yet
		g.mini = 1;
	}
	else
		g.mini = !g.mini;
	if(g.mini && g.connected)
		set_status(L"Mini pencere açık. Sürükleyip taşı, çift tıklayınca eski haline döner");
	else if(g.connected)
		set_status(L"Bağlandı. Görüntü açık");
}

#define PAD_CHECK_MS 2000
#define PAD_OFFER_MS 60000

// With the gamepad setting off nothing listens for pads, so one plugged in simply did nothing and
// nothing said why. Windows' own device list answers without starting SDL's gamepad support.
static bool pad_plugged_in(void)
{
	RAWINPUTDEVICELIST list[64];
	UINT count = 64;
	UINT n = GetRawInputDeviceList(list, &count, sizeof(list[0]));
	if(n == (UINT)-1)
		return false;
	for(UINT i = 0; i < n; i++)
	{
		RID_DEVICE_INFO info;
		UINT size = sizeof(info);
		info.cbSize = sizeof(info);
		// Usage page 1 is "generic desktop"; 4 is a joystick and 5 a gamepad
		if(list[i].dwType == RIM_TYPEHID && GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size) != (UINT)-1
				&& info.hid.usUsagePage == 1 && (info.hid.usUsage == 4 || info.hid.usUsage == 5))
			return true;
	}
	return false;
}

// The next step down for someone whose Wi-Fi can't keep up. Returns -1 at the bottom.
static int preset_lower(const Settings *s)
{
	int best = -1;
	for(int i = 0; i < PRESET_COUNT; i++)
		if(preset_at(i)->kbps < s->kbps)
			best = i;
	return best;
}

static void edit_cues(void)
{
	SendMessageW(ui.edits[0], EM_SETCUEBANNER, TRUE, (LPARAM)tr(L"Örnek: 192.168.1.20"));
	SendMessageW(ui.edits[1], EM_SETCUEBANNER, TRUE, (LPARAM)tr(L"Giriş yapınca kendiliğinden gelir"));
	SendMessageW(ui.edits[2], EM_SETCUEBANNER, TRUE, (LPARAM)tr(L"8 haneli kod"));
}

static void data_folder_open(void)
{
	ShellExecuteW(NULL, L"open", g.data_dir, NULL, NULL, SW_SHOWNORMAL);
}

static const wchar_t *const preset_names[] = { L"En düşük", L"Düşük", L"Dengeli", L"Yüksek", L"En yüksek" };

// During audio only, picking a video quality means the person wants to see the game
static void preset_select(int i)
{
	bool audio_only = g.want_audio && !g.want_video;
	Settings s = settings_get();
	s.res = preset_at(i)->res;
	s.fps = preset_at(i)->fps;
	s.kbps = preset_at(i)->kbps;
	s.h265 = preset_at(i)->h265;
	settings_commit(&s);
	if(audio_only)
		toggle(UI_VIDEO);
}

static int preset_match(const Settings *s)
{
	for(int i = 0; i < PRESET_COUNT; i++)
		if(preset_at(i)->res == s->res && preset_at(i)->fps == s->fps && preset_at(i)->kbps == s->kbps && preset_at(i)->h265 == s->h265)
			return i;
	return PRESET_COUNT; // "custom"
}

static void bitrate_text(wchar_t *out, size_t n, int kbps)
{
	swprintf(out, n, tr(L"%d,%d Mbps"), kbps / 1000, kbps % 1000 / 100);
}

// ---------- pages ----------

static void card(int id, float x, float y, float w, float h, ARGB c1, ARGB c2, const wchar_t *icon,
		const wchar_t *title, bool on)
{
	float dx = F(x), dy = F(y), dw = F(w), dh = F(h);
	float lit = anim(id + UI_MAX, on ? 1.0f : 0);
	// A settled card is one finished picture. Only the fade in between paints the dimming live.
	if(layer_begin(x, y, w, h, id * 2 + (lit == 0)))
	{
		shadow(x, y, w, h, 26);
		GpPath *p = path_round(dx, dy, dw, dh, F(26));
		GpPointF a = { dx, dy }, b = { dx + dw, dy + dh };
		GpLineGradient *grad;
		GdipCreateLineBrush(&a, &b, c1, c2, WrapModeTile, &grad);
		GdipFillPath(ui.gx, (GpBrush *)grad, p);
		GdipDeleteBrush((GpBrush *)grad);

		GdipSetClipPath(ui.gx, p, CombineModeReplace);
		wave(ui.gx, dx, dy, dw, dh, 0.38f, 0.12f, 0.70f, 0.30f, WHITE(18));
		wave(ui.gx, dx, dy, dw, dh, 0.60f, 0.84f, 0.32f, 0.52f, WHITE(20));
		text(icon, ui.icon_huge, x + w - 210, y + h / 2 - 70, 190, 190, WHITE(22), 1, 1);
		if(lit == 0)
		{
			GpSolidFill *dim;
			GdipCreateSolidFill(COLOR(140, 2, 8, 24), &dim);
			GdipFillPath(ui.gx, (GpBrush *)dim, p);
			GdipDeleteBrush((GpBrush *)dim);
		}
		GdipResetClip(ui.gx);
		GdipDeletePath(p);
		layer_end();
	}
	layer_draw();
	if(lit > 0 && lit < 1)
		fill_round(x, y, w, h, 26, COLOR((int)(140 * (1 - lit)), 2, 8, 24));
	// Switched on, the card gets the console's focus look: a white ring with a soft halo
	if(lit > 0)
		stroke_round(x - 3, y - 3, w + 6, h + 6, 29, 4, WHITE((int)(34 * lit)));
	stroke_round(x + 1, y + 1, w - 2, h - 2, 25, 1 + 1.5f * lit, mix(WHITE(26), WHITE(240), lit));

	dot(x + 22, y + 20, 54, on ? WHITE(42) : WHITE(20));
	text(icon, ui.icon_big, x + 22, y + 20, 54, 54, C_TEXT, 1, 1);
	text(title, ui.big, x + 90, y + 14, w - 230, 38, C_TEXT, 0, 1);
	bool connecting = on && !g.connected;
	bool blink = connecting && (GetTickCount() / 500) % 2;
	dot(x + 92, y + 60, 10, !on ? WHITE(110) : connecting ? (blink ? COLOR(110, 251, 191, 36) : C_AMBER) : C_GREEN);
	text(!on ? L"Kapalı" : connecting ? L"Bağlanıyor" : L"Açık", ui.semi, x + 110, y + 52, 130, 26, !on ? WHITE(210) : connecting ? C_AMBER : C_GREEN, 0, 1);
	// The button to start stands out; the one to stop doesn't need to
	if(pill_button(id, on ? L"Kapat" : L"Aç", x + w - 134, y + 24, 112, 46, !on, true))
		toggle(id);
}

static void card_info(float x, float y, float w, const wchar_t *label, ARGB fill)
{
	fill_round(x, y, w, 30, 15, fill);
	text(label, ui.small, x + 14, y, w - 28, 30, WHITE(235), 0, 1);
}

static void metric(float x, float y, float w, const wchar_t *label, const wchar_t *value, ARGB color)
{
	text(label, ui.small, x, y, w, 18, C_MUTED, 0, 1);
	text(value, ui.semi, x, y + 18, w, 24, color, 0, 1);
}

// A box for one thing the PC does to the picture. Lit when it's on.
static void feature(int id, float x, float y, float w, float h, const wchar_t *icon, const wchar_t *title, const wchar_t *sub, bool on)
{
	float lit = anim(id + UI_MAX, on ? 1.0f : 0);
	fill_round(x, y, w, h, 18, mix(C_GLASS, COLOR(78, 10, 123, 234), lit));
	stroke_round(x + 0.5f, y + 0.5f, w - 1, h - 1, 18, 1, mix(WHITE(20), COLOR(170, 169, 216, 255), lit));
	text(icon, ui.icon, x + 14, y + 10, 30, 30, mix(WHITE(170), C_ICE, lit), 1, 1);
	text(title, ui.semi, x + 18, y + h - 54, w - 30, 24, C_TEXT, 0, 1);
	if(sub)
		text(sub, ui.small, x + 18, y + h - 31, w - 30, 20, C_MUTED, 0, 1);
}

// Frames a second over the last two minutes as a line, and lost frames as bars from the bottom
static void graph_draw(float x, float y, float w, float h)
{
	fill_round(x, y, w, h, 10, COLOR(70, 0, 0, 0));
	if(ui.graph_n < 2)
	{
		text(L"Görüntü açılınca bağlantının son 2 dakikası burada görünür", ui.small, x, y, w, h, C_MUTED, 1, 1);
		return;
	}
	int top = 30;
	for(int i = 0; i < ui.graph_n; i++)
		top = ui.graph_fps[i] > top ? ui.graph_fps[i] : top;
	float step = w / (GRAPH_SECONDS - 1), x0 = x + w - step * (ui.graph_n - 1), room = h - 8;
	for(int i = 0; i < ui.graph_n; i++)
		if(ui.graph_lost[i] > 0)
		{
			float bar = room * (ui.graph_lost[i] > 30 ? 1 : 0.12f + 0.88f * ui.graph_lost[i] / 30);
			float bx = x0 + step * i - 2 < x ? x : x0 + step * i - 2;
			fill_round(bx, y + h - bar, 4, bar, 1.5f, COLOR(150, 251, 146, 60));
		}
	GpPointF line[GRAPH_SECONDS + 2];
	for(int i = 0; i < ui.graph_n; i++)
		line[i] = (GpPointF){ F(x0 + step * i), F(y + h - 2 - room * ui.graph_fps[i] / top) };
	line[ui.graph_n] = (GpPointF){ F(x + w), F(y + h) };
	line[ui.graph_n + 1] = (GpPointF){ F(x0), F(y + h) };
	GpSolidFill *area;
	GdipCreateSolidFill(COLOR(46, 80, 170, 255), &area);
	GdipFillPolygon(ui.gx, (GpBrush *)area, line, ui.graph_n + 2, FillModeAlternate);
	GdipDeleteBrush((GpBrush *)area);
	GpPen *pen;
	GdipCreatePen1(C_ICE, F(1.8f), UnitPixel, &pen);
	GdipSetPenLineJoin(pen, LineJoinRound);
	GdipDrawLines(ui.gx, pen, line, ui.graph_n);
	GdipDeletePen(pen);
}

// Once a second while video is on
static void graph_sample(void)
{
	bool live = g.want_video && g.connected;
	if(!live || g.video_lost_total < ui.graph_lost_seen)
		ui.graph_lost_seen = g.video_lost_total;
	if(!live)
		return;
	if(ui.graph_n == GRAPH_SECONDS)
	{
		memmove(ui.graph_fps, ui.graph_fps + 1, sizeof(ui.graph_fps) - sizeof(ui.graph_fps[0]));
		memmove(ui.graph_lost, ui.graph_lost + 1, sizeof(ui.graph_lost) - sizeof(ui.graph_lost[0]));
		ui.graph_n--;
	}
	int lost = g.video_lost_total - ui.graph_lost_seen;
	ui.graph_lost_seen = g.video_lost_total;
	ui.graph_fps[ui.graph_n] = (short)((g.video_fps10 + g.video_made_fps10 + 5) / 10);
	ui.graph_lost[ui.graph_n++] = (short)(lost > 999 ? 999 : lost);
}

static void page_play(void)
{
	Settings s = settings_get();
	// The output device can also be chosen from this page, where there's no Apply to press
	if(strcmp(ui.draft.device, s.device) != 0)
	{
		snprintf(s.device, sizeof(s.device), "%s", ui.draft.device);
		settings_commit(&s);
	}

	// Without the live numbers, everything else takes their room
	float open = anim(UI_NONE + UI_MAX, ui.details ? 0 : 1);
	float cw = (UI_W - 48 - 16) / 2.0f, cy = 78, ch = 178 + 56 * open;
	ui.card_rects[0] = (RectF){ 24, cy, cw, ch };
	ui.card_rects[1] = (RectF){ 24 + cw + 16, cy, cw, ch };
	float row1 = cy + 90 + 16 * open, row2 = cy + 137 + 38 * open;
	card(UI_AUDIO, 24, cy, cw, ch, COLOR(255, 40, 142, 196), COLOR(255, 6, 40, 92), ICON_AUDIO, L"Ses", g.want_audio != 0);

	wchar_t info[128], device_w[64];
	wcscpy(device_w, tr(L"Windows varsayılanı"));
	if(s.device[0])
		MultiByteToWideChar(CP_UTF8, 0, s.device, -1, device_w, 63);
	device_w[63] = 0;
	swprintf(info, 128, tr(L"Çıkış: %ls"), device_w);
	Hit output = hit(UI_DEVICE, 46, row1, cw - 44, 32);
	card_info(46, row1, cw - 44, info, COLOR((int)(95 + 45 * anim(UI_DEVICE, output.hot ? 1.0f : 0)), 0, 0, 0));
	if(output.click)
		ui.open_device_menu = true;
	if(mouse_in(46, row1, cw - 44, 32))
		ui.tip = L"Oyun sesinin çıkacağı aygıtı seç";

	// Volume right on the card, since it's the control people reach for most
	float vy = row2;
	Hit mute = hit(UI_MUTE, 40, vy - 2, 32, 32);
	dot(40, vy - 2, 32, COLOR((int)(60 * anim(UI_MUTE, mute.hot ? 1.0f : 0)), 255, 255, 255));
	text(g.muted ? ICON_MUTED : ICON_VOLUME, ui.icon, 42, vy, 28, 28, g.muted ? C_AMBER : WHITE(220), 1, 1);
	if(mute.click)
		mute_toggle();
	if(mouse_in(40, vy - 2, 32, 32))
		ui.tip = L"Sesi kısar, bağlantı açık kalır. Kısayol: Gelişmiş ayarlar";
	int volume = s.volume;
	ui.slider_fill = WHITE(240); // Blue would vanish into the card
	if(slider(UI_QUICK_VOLUME, 80, vy, cw - 150, &volume, 0, 200))
		volume_set(volume);
	ui.slider_fill = C_ACCENT;
	wchar_t pct[16];
	swprintf(pct, 16, tr(L"%%%d"), volume);
	text(g.muted ? L"Kısık" : pct, ui.semi, cw - 50, vy, 58, 28, g.muted ? C_AMBER : C_TEXT, 2, 1);
	if(mouse_in(80, vy, cw - 70, 28))
		ui.tip = L"Oyun sesinin seviyesi. %100 üstü sesi yükseltir.";

	float vx = 24 + cw + 16;
	card(UI_VIDEO, vx, cy, cw, ch, COLOR(255, 10, 123, 234), COLOR(255, 0, 34, 122), ICON_VIDEO, L"Görüntü", g.want_video != 0);
	if(mouse_in(vx, cy, cw, ch))
		ui.tip = L"Görüntü penceresinde F11 tam ekran yapar.";
	wchar_t rate[32];
	bitrate_text(rate, 32, s.kbps);
	swprintf(info, 128, L"%dp  ·  %d FPS  ·  %ls  ·  %ls", resolutions[s.res].height, s.fps, rate, s.h265 ? L"H.265" : L"H.264");
	card_info(vx + 22, row1, cw - 44, info, COLOR(95, 0, 0, 0));
	text(L"Discord'da \"Steadcast - Görüntü\" penceresini seç", ui.small, vx + 36, row2, cw - 60 - (g.want_video ? 134 : 0), 28, WHITE(185), 0, 1);
	if(g.want_video)
	{
		if(chip(UI_MINI, L"Mini pencere", vx + cw - 152, row2 - 1, 130, 30, g.mini != 0))
			mini_toggle();
		if(mouse_in(vx + cw - 152, row2 - 1, 130, 30))
			ui.tip = L"Görüntü köşede küçük durur ve diğer pencerelerin üstünde kalır. Discord'da yayınlıyorsan orada da küçülür.";
	}

	// None of these reconnect, as they only change what this PC does with the picture
	bool rtx = g.gpu_vendor == VENDOR_NVIDIA, look_changed = false;
	float fy = cy + ch + 12, fh = 96 + 40 * open, fw = (UI_W - 48 - 48) / 5.0f, fx = 24;
	wchar_t sub[64];
	swprintf(sub, 64, L"%d → %d FPS", s.fps, s.fps * (s.framegen + 1));
	wchar_t fg_name[32];
	swprintf(fg_name, 32, tr(L"%dx kare"), (s.framegen ? s.framegen : s.framegen_last) + 1);
	feature(UI_FRAMEGEN, fx, fy, fw, fh, L"\uEC4A", fg_name, s.framegen ? sub : L"Hareket daha akıcı olur", s.framegen != 0);
	if(mouse_in(fx, fy, fw, fh))
		ui.tip = L"Ekran kartı kareler arasına yenilerini üretir, hareket akıcı olur. 3x ve 4x için: Gelişmiş ayarlar.";
	if(switch_toggle(UI_FRAMEGEN, fx + fw - 62, fy + 13, s.framegen != 0))
	{
		if(s.framegen)
			s.framegen_last = s.framegen;
		s.framegen = s.framegen ? 0 : s.framegen_last;
		look_changed = true;
	}
	fx += fw + 12;
	feature(UI_UPSCALE, fx, fy, fw, fh, L"\uE740", s.upscale != UPSCALE_FSR ? L"AI büyütme" : L"FSR büyütme",
			s.upscale == UPSCALE_PLAIN ? L"Büyüyünce net kalır" : s.upscale == UPSCALE_RTX ? L"RTX yapay zekâsı" : s.upscale == UPSCALE_AI ? L"Steadcast yapay zekâsı" : L"AMD FSR", s.upscale != UPSCALE_PLAIN);
	if(mouse_in(fx, fy, fw, fh))
		ui.tip = rtx ? L"NVIDIA RTX yapay zekâsı görüntüyü pencereye büyütürken netleştirir. FSR için: Gelişmiş ayarlar."
			: L"Uygulamanın kendi yapay zekâsı görüntüyü pencereye büyütürken netleştirir. FSR için: Gelişmiş ayarlar.";
	if(switch_toggle(UI_UPSCALE, fx + fw - 62, fy + 13, s.upscale != UPSCALE_PLAIN))
	{
		s.upscale = s.upscale != UPSCALE_PLAIN ? UPSCALE_PLAIN : rtx ? UPSCALE_RTX : UPSCALE_AI;
		look_changed = true;
	}
	fx += fw + 12;
	feature(UI_SHARPEN, fx, fy, fw, fh, L"\uE7B3", L"Keskinlik", NULL, s.sharpen > 0);
	swprintf(sub, 64, tr(L"%%%d"), s.sharpen);
	text(sub, ui.semi, fx + fw - 74, fy + 10, 58, 30, s.sharpen ? C_TEXT : C_MUTED, 2, 1);
	if(mouse_in(fx, fy, fw, fh))
		ui.tip = L"Görüntünün kenarlarını belirginleştirir. %20 doğala en yakını, çoğu fazla sert durur.";
	int sharpen = s.sharpen;
	if(slider(UI_SHARPEN, fx + 22, fy + fh - 32, fw - 44, &sharpen, 0, 100))
	{
		// Seen at once while dragging, and written to disk when let go
		EnterCriticalSection(&g.lock);
		g.settings.sharpen = sharpen;
		LeaveCriticalSection(&g.lock);
		ui.draft.sharpen = s.sharpen = sharpen;
		ui.sharpen_unsaved = true;
	}
	if(ui.sharpen_unsaved && ui.active != UI_SHARPEN)
	{
		ui.sharpen_unsaved = false;
		config_set_int("sharpen", s.sharpen);
	}
	fx += fw + 12;
	feature(UI_VIVID, fx, fy, fw, fh, L"\uE706", L"Canlı görüntü", NULL, s.vivid > 0);
	swprintf(sub, 64, tr(L"%%%d"), s.vivid);
	text(s.vivid ? sub : L"Kapalı", ui.semi, fx + fw - 84, fy + 10, 68, 30, s.vivid ? C_TEXT : C_MUTED, 2, 1);
	if(mouse_in(fx, fy, fw, fh))
		ui.tip = L"Işığa, dokuya ve soluk renklere derinlik verir. Oyunun kendi görüntüsünü değiştirir, %50 iyi bir başlangıç.";
	int vivid = s.vivid;
	if(slider(UI_VIVID, fx + 22, fy + fh - 32, fw - 44, &vivid, 0, 100))
	{
		EnterCriticalSection(&g.lock);
		g.settings.vivid = vivid;
		LeaveCriticalSection(&g.lock);
		ui.draft.vivid = s.vivid = vivid;
		ui.vivid_unsaved = true;
	}
	if(ui.vivid_unsaved && ui.active != UI_VIVID)
	{
		ui.vivid_unsaved = false;
		config_set_int("vivid", s.vivid);
	}
	fx += fw + 12;
	feature(UI_AUTO_QUALITY, fx, fy, fw, fh, L"\uE9D9", L"Otomatik kalite", s.auto_quality ? L"Wi-Fi'a göre ayarlanır" : L"Kaliteyi sen seçersin", s.auto_quality != 0);
	if(mouse_in(fx, fy, fw, fh))
		ui.tip = L"Son bağlantı kötüyse sıradaki bir kademe düşük, sorunsuzsa bir kademe yüksek başlar. Oyun ortasında değişmez.";
	if(switch_toggle(UI_AUTO_QUALITY, fx + fw - 62, fy + 13, s.auto_quality != 0))
	{
		s.auto_quality = !s.auto_quality;
		look_changed = true;
	}
	if(look_changed)
		settings_commit(&s);

	// Built from the presets, which depend on whether this PC decodes H.265
	wchar_t subs[PRESET_COUNT][40];
	for(int i = 0; i < PRESET_COUNT; i++)
	{
		wchar_t r[32];
		if(preset_at(i)->kbps % 1000)
			bitrate_text(r, 32, preset_at(i)->kbps);
		else
			swprintf(r, 32, L"%d Mbps", preset_at(i)->kbps / 1000);
		swprintf(subs[i], 40, L"%dp%ls, %ls", resolutions[preset_at(i)->res].height, preset_at(i)->fps == 60 ? L" 60" : L"", r);
	}
	bool audio_only = g.want_audio && !g.want_video;
	int current = audio_only ? -1 : preset_match(&s);
	float gap = 8, w = (UI_W - 48 - gap * 6) / 7, y = fy + fh + 12, h = 74 + 26 * open, in = 13 * open;
	for(int i = -1; i <= PRESET_COUNT; i++) // -1 is audio only, which sits below every video quality
	{
		float x = 24 + (i + 1) * (w + gap);
		bool selected = i == current, is_preset = i >= 0 && i < PRESET_COUNT;
		int id = i < 0 ? UI_AUDIO_ONLY : UI_PRESET0 + i;
		Hit b = hit(id, x, y, w, h);
		float on = anim(id + UI_MAX, selected ? 1.0f : 0);
		fill_round(x, y, w, h, 16, mix(mix(C_GLASS, WHITE(40), anim(id, b.hot ? 1.0f : 0)), C_ACCENT, on));
		stroke_round(x + 0.5f, y + 0.5f, w - 1, h - 1, 16, 1 + on, mix(WHITE(20), WHITE(235), on));
		// Five rising bars show the level at a glance
		float bars_x = x + w / 2 - 19;
		for(int bar = 0; bar < 5 && is_preset; bar++)
		{
			float bh = 3 + bar * 2.5f;
			fill_round(bars_x + bar * 8, y + in + 19 - bh, 5, bh, 1.5f, bar <= i ? (selected ? WHITE(255) : WHITE(190)) : WHITE(selected ? 70 : 34));
		}
		if(!is_preset)
			text(i < 0 ? ICON_VOLUME : ICON_GEAR, ui.icon, x, y + in + 2, w, 20, selected ? C_TEXT : C_MUTED, 1, 1);
		text(is_preset ? preset_names[i] : i < 0 ? L"Sadece ses" : L"Özel", ui.semi, x, y + in + 22, w, 24, C_TEXT, 1, 1);
		text(is_preset ? subs[i] : i < 0 ? L"Görüntü yok" : L"Ayarlardan seç", ui.small, x, y + in + 46, w, 20, selected ? WHITE(225) : C_MUTED, 1, 1);
		if(mouse_in(x, y, w, h))
			ui.tip = i < 0 ? L"Görüntüyü kapatır, sadece oyunun sesi gelir." : is_preset ? L"Görüntü kalitesi. Sadece ses açıkken basarsan görüntü de açılır." : L"Görüntü kalitesini kendin seç.";
		if(b.click)
		{
			if(i < 0)
				audio_only_select();
			else if(i == PRESET_COUNT)
			{
				ui.advanced = true;
				show_page(PAGE_SETTINGS);
			}
			else
				preset_select(i);
		}
	}
	if(open > 0.02f)
		return;

	// Live connection numbers, for anyone who wants to see what the Wi-Fi is doing
	bool live = (g.want_audio || g.want_video) && g.connected;
	wchar_t uptime[32] = L"-", ping[32] = L"-", audio[64] = L"-", video[64] = L"-", wifi[48] = L"-";
	LONG signal = g.wifi_signal, channel = g.wifi_channel;
	int ping_ms = -1;
	if(live)
	{
		DWORD seconds = (GetTickCount() - g.connected_at) / 1000;
		swprintf(uptime, 32, L"%02lu:%02lu:%02lu", seconds / 3600, seconds / 60 % 60, seconds % 60);
		// Live from the PS5. Before its first answer, what the library measured when connecting, where 1 ms
		// exactly means it couldn't.
		ping_ms = g.ps5_answers > 0 && g.ps5_ping_ms >= 0 ? (int)g.ps5_ping_ms : g.session.rtt_us != 1000 ? (int)(g.session.rtt_us / 1000) : -1;
		if(ping_ms >= 0)
			swprintf(ping, 32, L"%d ms", ping_ms);
		if(g.want_audio)
			swprintf(audio, 64, tr(L"%d ms tampon, %ld kesinti"), g.audio_target_ms, (long)g.audio_dropouts);
		if(g.want_video && g.video_fps10)
			swprintf(video, 64, tr(L"%ld FPS, %ld kayıp"), (long)((g.video_fps10 + g.video_made_fps10 + 5) / 10), (long)g.video_lost_total);
		if(signal >= 0)
			swprintf(wifi, 48, tr(L"%%%ld, %ls GHz"), (long)signal, channel >= 1 && channel <= 14 ? L"2.4" : L"5");
		else if(signal == WIFI_NONE)
			wcscpy(wifi, tr(L"Kablolu"));
	}
	// Weak or 2.4 GHz is the usual story behind dropouts, so it shows in amber
	ARGB wifi_color = !live || signal == WIFI_UNKNOWN ? WHITE(120) : signal >= 0 && (signal < WEAK_SIGNAL || (channel >= 1 && channel <= 14)) ? C_AMBER : signal >= 0 ? C_GREEN : C_TEXT;
	ARGB idle = WHITE(120);
	float px = 24, py = 462, pw = UI_W - 48, ph = 122;
	fill_round(px, py, pw, ph, 18, C_GLASS);
	stroke_round(px + 0.5f, py + 0.5f, pw - 1, ph - 1, 18, 1, WHITE(20));
	float mx = px + 20, my = py + 9;
	metric(mx, my, 120, L"BAĞLANTI SÜRESİ", uptime, live ? C_TEXT : idle);
	metric(mx + 142, my, 90, L"PING", ping, ping_ms < 0 ? idle : ping_ms < 30 ? C_GREEN : ping_ms < 80 ? C_TEXT : C_AMBER);
	metric(mx + 242, my, 130, L"WI-FI", wifi, wifi_color);
	metric(mx + 392, my, 230, L"SES", audio, live && g.want_audio ? (g.audio_dropouts ? C_AMBER : C_TEXT) : idle);
	metric(mx + 638, my, 200, L"GÖRÜNTÜ", video, live && g.want_video && g.video_fps10 ? (g.video_lost_total ? C_AMBER : C_TEXT) : idle);
	graph_draw(px + 14, py + 58, pw - 28, ph - 70);
	if(mouse_in(px, py, pw, ph))
		ui.tip = L"Mavi çizgi saniyedeki kare, turuncu çubuklar kaybolan kareler. Son 2 dakika.";
}

static void chips_row(int id0, const wchar_t *const *labels, int count, int *value, float x, float y, float w)
{
	float gap = 6, cw = (w - gap * (count - 1)) / count;
	for(int i = 0; i < count; i++)
		if(chip(id0 + i, labels[i], x + i * (cw + gap), y, cw, 30, *value == i))
			*value = i;
}

static void switch_row(int id, const wchar_t *label, const wchar_t *tip, float x, float y, float w, int *value)
{
	text(label, ui.body, x, y, w - 50, 30, C_TEXT, 0, 1);
	if(mouse_in(x, y, w, 34))
		ui.tip = tip;
	if(switch_toggle(id, x + w - 46, y + 2, *value != 0))
		*value = !*value;
}

static bool settings_dirty(const Settings *a, const Settings *b)
{
	return a->res != b->res || a->fps != b->fps || a->kbps != b->kbps || a->h265 != b->h265 || a->hw != b->hw
		|| a->framegen != b->framegen || a->upscale != b->upscale || a->ao_kbps != b->ao_kbps || a->loss_pct != b->loss_pct
		|| a->wifi_opt != b->wifi_opt || a->autostart_audio != b->autostart_audio
		|| a->win_start != b->win_start || a->tray != b->tray || a->auto_wake != b->auto_wake || a->gamepad != b->gamepad || a->touch_swipe != b->touch_swipe || a->pad_triggers != b->pad_triggers
		|| a->reconnect != b->reconnect || a->hotkey_audio != b->hotkey_audio || a->hotkey_video != b->hotkey_video || a->hotkey_mute != b->hotkey_mute || a->hotkey_mini != b->hotkey_mini
		|| strcmp(a->device, b->device) != 0;
}

static void plain_switch(int id, const wchar_t *label, const wchar_t *hint, float x, float y, float w, int *value)
{
	text(label, ui.semi, x, y, w - 60, 26, C_TEXT, 0, 1);
	text(hint, ui.small, x, y + 26, w - 60, 22, C_MUTED, 0, 1);
	if(switch_toggle(id, x + w - 46, y + 10, *value != 0))
		*value = !*value;
}

static void device_picker(float x, float y, float w)
{
	wchar_t device_w[64];
	wcscpy(device_w, tr(L"Windows varsayılanı"));
	if(ui.draft.device[0])
		MultiByteToWideChar(CP_UTF8, 0, ui.draft.device, -1, device_w, 63);
	device_w[63] = 0;
	Hit dev = hit(UI_DEVICE, x, y, w, 40);
	fill_round(x, y, w, 40, 12, mix(WHITE(24), WHITE(48), anim(UI_DEVICE, dev.hot ? 1.0f : 0)));
	text(device_w, ui.body, x + 14, y, w - 28, 40, C_TEXT, 0, 1);
	if(dev.click)
		ui.open_device_menu = true;
}

static void advanced_set(bool on)
{
	ui.advanced = on;
	config_set_int("advanced", on);
}

static void page_settings_simple(void)
{
	Settings *d = &ui.draft;
	wchar_t t[64];
	float lx = 24, rx = 468, pw = 428, py = 78, ph = 506;
	panel(lx, py, pw, ph);
	panel(rx, py, pw, ph);

	float x = lx + 24, w = pw - 48, y = py + 20;
	heading(L"SES", x, y);
	y += 36;
	text(L"Ses nereden çıksın?", ui.semi, x, y, w, 26, C_TEXT, 0, 1);
	device_picker(x, y + 30, w);
	y += 92;
	text(L"Ses seviyesi", ui.semi, x, y, w, 26, C_TEXT, 0, 1);
	if(slider(UI_VOLUME, x + 8, y + 32, w - 80, &d->volume, 0, 200))
		volume_set(d->volume);
	swprintf(t, 64, tr(L"%%%d"), d->volume);
	text(t, ui.semi, x + w - 64, y + 32, 64, 28, C_TEXT, 2, 1);
	y += 86;
	plain_switch(UI_AUTOSTART, L"Açılışta ses", L"Uygulama açılınca ses başlasın", x, y, w, &d->autostart_audio);
	y += 66;
	wchar_t pad_hint[96];
	EnterCriticalSection(&g.lock);
	if(!d->gamepad)
		wcscpy(pad_hint, tr(L"Xbox veya başka bir kolla PS5'i oyna"));
	else if(g.pad_name[0])
		swprintf(pad_hint, 96, tr(L"Bağlı: %ls"), g.pad_name);
	else
		wcscpy(pad_hint, tr(L"Kol bulunamadı, kolu bilgisayara tak"));
	LeaveCriticalSection(&g.lock);
	plain_switch(UI_GAMEPAD, L"PC'deki gamepad", pad_hint, x, y, w, &d->gamepad);
	if(mouse_in(x, y, w, 50))
		ui.tip = L"PS5'e kol olarak bağlanır. Xbox kolunda Back+Start PS tuşu, Back+Y dokunmatik yüzeydir. DualSense'te hepsi kendi tuşunda";
	y += 66;
	plain_switch(UI_AUTOWAKE, L"PS5'i uyandır", L"Bağlanırken PS5 uykudaysa açılsın", x, y, w, &d->auto_wake);

	x = rx + 24;
	y = py + 20;
	heading(L"UYGULAMA", x, y);
	y += 40;
	plain_switch(UI_WINSTART, L"Windows ile başlat", L"Bilgisayar açılınca uygulama da açılsın", x, y, w, &d->win_start);
	y += 66;
	plain_switch(UI_TRAY, L"Tepsiye küçült", L"Küçültünce saatin yanında dursun", x, y, w, &d->tray);
	y += 66;
	plain_switch(UI_SWIPE, L"Dokunmatikte kaydırma", L"DualSense'te basmadan parmakla kaydır", x, y, w, &d->touch_swipe);
	if(mouse_in(x, y, w, 50))
		ui.tip = L"Haritayı veya menüyü parmakla kaydırmak için. Açıkken elin değince harita kendiliğinden açılabilir.";
	y += 76;

	heading(L"YARDIM", x, y);
	y += 40;
	float bw = (w - 20) / 3;
	if(pill_button(UI_TOUR_AGAIN, L"Turu göster", x, y, bw, 40, false, true))
		tour_start();
	if(pill_button(UI_OPEN_LOGS, L"Kayıtları aç", x + bw + 10, y, bw, 40, false, true))
		data_folder_open();
	if(pill_button(UI_OPEN_REPO, L"GitHub", x + (bw + 10) * 2, y, bw, 40, false, true))
		ShellExecuteW(NULL, L"open", REPO_URL, NULL, NULL, SW_SHOWNORMAL);

	y = py + ph - 112;
	if(pill_button(UI_ADVANCED, L"Gelişmiş ayarlar", x, y, w, 46, false, true))
	{
		advanced_set(true);
		ui.again = true;
	}
	swprintf(t, 64, L"Steadcast v%hs", APP_VERSION);
	text(t, ui.small, x, y + 56, w, 30, C_MUTED, 1, 1);

	// Nothing here reconnects the stream, so there's no reason to ask for an Apply press
	Settings current = settings_get();
	if(settings_dirty(d, &current))
		settings_commit(d);
}

static void page_settings(void)
{
	if(!ui.advanced)
	{
		page_settings_simple();
		return;
	}
	Settings *d = &ui.draft;
	wchar_t t[64];
	float lx = 24, rx = 468, pw = 428, py = 78, ph = 506;
	panel(lx, py, pw, ph);
	panel(rx, py, pw, ph);

	static const wchar_t *const res_names[] = { L"360p", L"540p", L"720p", L"1080p" };
	static const wchar_t *const fps_names[] = { L"30 FPS", L"60 FPS" };
	static const wchar_t *const codec_names[] = { L"H.264", L"H.265" };

	float x = lx + 20, cx = lx + 150, cw = pw - 170, y = py + 14;
	heading(L"GÖRÜNTÜ MODU", x, y);
	y += 30;
	row_label(L"Çözünürlük", L"Yüksek çözünürlük daha fazla veri ister. PS5 360p'nin altını kabul etmez.", x, y, pw - 40);
	int res_i = d->res - RES_MIN;
	chips_row(UI_RES0, res_names, RES_COUNT - RES_MIN, &res_i, cx, y, cw);
	d->res = res_i + RES_MIN;
	y += 36;
	row_label(L"Kare hızı", L"60 FPS daha akıcıdır ama daha fazla veri ister.", x, y, pw - 40);
	int fps_i = d->fps == 60;
	chips_row(UI_FPS0, fps_names, 2, &fps_i, cx, y, cw);
	d->fps = fps_i ? 60 : 30;
	y += 36;
	row_label(L"Bitrate", L"Yüksek bitrate daha temiz görüntü verir, Wi-Fi zayıfsa takılma yapar.", x, y, pw - 40);
	int steps = d->kbps / 500;
	slider(UI_BITRATE, cx + 8, y, cw - 94, &steps, 1, 200);
	d->kbps = steps * 500;
	bitrate_text(t, 64, d->kbps);
	text(t, ui.body, cx + cw - 80, y, 80, 30, C_TEXT, 2, 1);
	y += 36;
	row_label(L"Codec", L"H.265 aynı bitrate'te daha temizdir. H.264 daha uyumludur.", x, y, pw - 40);
	chips_row(UI_CODEC0, codec_names, 2, &d->h265, cx, y, cw);
	y += 36;
	static const wchar_t *const fg_names[] = { L"Kapalı", L"2x", L"3x", L"4x" };
	row_label(L"Kare üretme", L"Kareler arasına yenilerini üretir: 30 FPS'i 60, 90 veya 120 gibi akıtır. Ekranın o kadar Hz olmalı. 17-25 ms geciktirir.", x, y, pw - 40);
	chips_row(UI_FG0, fg_names, 4, &d->framegen, cx, y, cw);
	y += 36;
	// RTX sits between the others in the settings, and only NVIDIA cards have it
	static const wchar_t *const upscale_names[] = { L"Kapalı", L"FSR", L"AI", L"RTX AI" };
	static const int upscale_at[] = { UPSCALE_PLAIN, UPSCALE_FSR, UPSCALE_AI, UPSCALE_RTX };
	int upscale_now = d->upscale == UPSCALE_AI ? 2 : d->upscale == UPSCALE_RTX ? 3 : d->upscale;
	row_label(L"Büyütme", L"Görüntü pencereye büyütülürken netleşir. AI her ekran kartında çalışır, RTX AI yalnızca NVIDIA RTX'te. FSR en hafifi.", x, y, pw - 40);
	chips_row(UI_UPSCALE0, upscale_names, g.gpu_vendor == VENDOR_NVIDIA ? 4 : 3, &upscale_now, cx, y, cw);
	d->upscale = upscale_at[upscale_now];
	y += 42;
	heading(L"SADECE SES MODU", x, y);
	y += 28;
	row_label(L"İstenen veri", L"PS5 görüntüyü yine 360p gönderir ama çözülmez. Wi-Fi'ın kötüyse en düşükte bırak. PS5 kabul etmezse 2 Mbps'ye döner.", x, y, pw - 40);
	steps = d->ao_kbps / 100;
	slider(UI_AO_BITRATE, cx + 8, y, cw - 94, &steps, 1, 20);
	d->ao_kbps = steps * 100;
	bitrate_text(t, 64, d->ao_kbps);
	text(t, ui.body, cx + cw - 80, y, 80, 30, C_TEXT, 2, 1);
	y += 40;
	heading(L"GENEL", x, y);
	y += 28;
	float col = (pw - 40 - 20) / 2, x2 = x + col + 20;
	switch_row(UI_WIFI, L"Düşük gecikme", L"Bağlıyken Windows'un Wi-Fi taramalarını durdurur, bilgisayarı uyanık tutar. Bağlantı kapanınca eski hâline döner.", x, y, col, &d->wifi_opt);
	switch_row(UI_AUTOSTART, L"Açılışta ses", L"Uygulama açılınca ses kendiliğinden başlar. PS5 kapalıysa açılana kadar dener.", x2, y, col, &d->autostart_audio);
	y += 34;
	switch_row(UI_WINSTART, L"Windows ile başlat", L"Bilgisayar açılınca uygulama saatin yanında küçük olarak başlar.", x, y, col, &d->win_start);
	switch_row(UI_TRAY, L"Tepsiye küçült", L"Küçültünce görev çubuğunda yer kaplamaz, saatin yanındaki simgede durur.", x2, y, col, &d->tray);
	y += 34;
	switch_row(UI_GAMEPAD, L"PC'deki gamepad", L"PS5'e kol olarak bağlanır. Xbox kolunda Back+Start PS tuşu, Back+Y dokunmatik yüzeydir. DualSense'te hepsi kendi tuşunda", x, y, col, &d->gamepad);
	switch_row(UI_AUTOWAKE, L"PS5'i uyandır", L"Bağlanırken PS5 uykudaysa açılsın", x2, y, col, &d->auto_wake);
	y += 34;
	switch_row(UI_SWIPE, L"Dokunmatikte kaydırma", L"Haritayı veya menüyü parmakla kaydırmak için. Açıkken elin değince harita kendiliğinden açılabilir.", x, y, col + 28, &d->touch_swipe);
	if(pill_button(UI_TOUR_AGAIN, L"Turu göster", x2 + 44, y, col - 44, 30, false, true))
		tour_start();

	x = rx + 20;
	cx = rx + 150;
	y = py + 14;
	heading(L"SES", x, y);
	y += 30;
	row_label(L"Çıkış aygıtı", L"Oyun sesi bu aygıttan çıkar. Discord'dan ayrı kulaklığa verebilirsin.", x, y, pw - 40);
	wchar_t device_w[64];
	wcscpy(device_w, tr(L"Windows varsayılanı"));
	if(d->device[0])
		MultiByteToWideChar(CP_UTF8, 0, d->device, -1, device_w, 63);
	device_w[63] = 0;
	Hit dev = hit(UI_DEVICE, cx, y, cw, 30);
	fill_round(cx, y, cw, 30, 10, dev.hot ? WHITE(48) : WHITE(24));
	text(device_w, ui.body, cx + 12, y, cw - 24, 30, C_TEXT, 0, 1);
	if(dev.click)
		ui.open_device_menu = true;
	y += 42;
	row_label(L"Ses seviyesi", L"Hemen uygulanır. %100 üstü sesi yükseltir.", x, y, pw - 40);
	if(slider(UI_VOLUME, cx + 8, y, cw - 94, &d->volume, 0, 200))
		volume_set(d->volume);
	swprintf(t, 64, tr(L"%%%d"), d->volume);
	text(t, ui.body, cx + cw - 80, y, 80, 30, C_TEXT, 2, 1);
	y += 42;
	row_label(L"En fazla gecikme", L"Ses bu kadar geride kalırsa birikmiş kısım atılır. Düşük değer daha senkron, yüksek değer daha az kesinti.", x, y, pw - 40);
	if(slider(UI_BUFFER, cx + 8, y, cw - 94, &d->buffer_ms, 40, 500))
	{
		EnterCriticalSection(&g.lock);
		g.settings.buffer_ms = d->buffer_ms;
		LeaveCriticalSection(&g.lock);
		config_set_int("buffer_ms", d->buffer_ms);
	}
	swprintf(t, 64, L"%d ms", d->buffer_ms);
	text(t, ui.body, cx + cw - 80, y, 80, 30, C_TEXT, 2, 1);
	y += 50;
	heading(L"BAĞLANTI", x, y);
	y += 30;
	row_label(L"Kayıp bildirimi", L"PS5'e bildirilen en yüksek paket kaybı. Düşük değer PS5'in kaliteyi düşürmesini azaltır.", x, y, pw - 40);
	slider(UI_LOSS, cx + 8, y, cw - 94, &d->loss_pct, 1, 20);
	swprintf(t, 64, tr(L"%%%d"), d->loss_pct);
	text(t, ui.body, cx + cw - 80, y, 80, 30, C_TEXT, 2, 1);
	y += 40;
	switch_row(UI_RECONNECT, L"Yeniden bağlan", L"Bağlantı koparsa veya PS5 kapanırsa, PS5 dönene kadar tekrar dener.", x, y, col, &d->reconnect);
	switch_row(UI_HW, L"Donanımla çöz", L"Görüntüyü ekran kartı çözer, işlemci rahatlar. Açık kalması önerilir.", x + col + 20, y, col, &d->hw);
	y += 46;
	heading(L"KISAYOLLAR", x, y);
	y += 28;
	for(int i = 0; i < 4; i++)
	{
		static const int ids[] = { UI_HK_AUDIO, UI_HK_VIDEO, UI_HK_MUTE, UI_HK_MINI };
		static const wchar_t *const labels[] = { L"Ses", L"Görüntü", L"Sesi kıs", L"Mini pencere" };
		int id = ids[i];
		row_label(labels[i], L"Tıkla, sonra tuş kombinasyonuna bas. Esc iptal eder, Delete kaldırır.", x, y, pw - 40);
		hotkey_name(i == 0 ? d->hotkey_audio : i == 1 ? d->hotkey_video : i == 2 ? d->hotkey_mute : d->hotkey_mini, t, 64);
		if(chip(id, ui.capturing == id ? L"Tuşa bas..." : t, cx, y, cw, 28, ui.capturing == id))
		{
			ui.capturing = id;
			SetFocus(g.hwnd);
		}
		y += 32;
	}
	y += 4;
	swprintf(t, 64, L"Steadcast v%hs", APP_VERSION);
	text(t, ui.semi, x, y, 150, 34, C_MUTED, 0, 1);
	if(pill_button(UI_OPEN_LOGS, L"Kayıtları aç", cx + 12, y, 114, 34, false, true))
		data_folder_open();
	if(pill_button(UI_SIMPLE, L"Basit görünüm", cx + 134, y, 114, 34, false, true))
	{
		advanced_set(false);
		ui.again = true;
	}
}

// One button of the drawn gamepad: lit while it's held
static void pad_key(float x, float y, float w, float h, float r, const wchar_t *label, bool down)
{
	fill_round(x, y, w, h, r, down ? C_ICE : WHITE(26));
	if(!down)
		stroke_round(x + 0.5f, y + 0.5f, w - 1, h - 1, r, 1, WHITE(40));
	if(label)
		text(label, ui.small, x - 10, y, w + 20, h, down ? C_DARK : WHITE(200), 1, 1);
}

static void pad_draw(float x, float y, const ChiakiControllerState *s, bool playstation)
{
	#define DOWN(b) ((s->buttons & CHIAKI_CONTROLLER_BUTTON_##b) != 0)
	fill_round(x, y + 58, 380, 214, 90, WHITE(12));
	stroke_round(x, y + 58, 380, 214, 90, 1, WHITE(30));
	for(int side = 0; side < 2; side++)
	{
		float tx = side ? x + 246 : x + 34, pull = (side ? s->r2_state : s->l2_state) / 255.0f;
		fill_round(tx, y, 100, 18, 9, WHITE(26));
		if(pull > 0.02f)
			fill_round(tx, y, 100 * pull < 18 ? 18 : 100 * pull, 18, 9, C_ICE);
		text(side ? (playstation ? L"R2" : L"RT") : (playstation ? L"L2" : L"LT"), ui.small, tx, y, 100, 18, pull > 0.5f ? C_DARK : WHITE(200), 1, 1);
	}
	pad_key(x + 34, y + 26, 100, 20, 8, playstation ? L"L1" : L"LB", DOWN(L1));
	pad_key(x + 246, y + 26, 100, 20, 8, playstation ? L"R1" : L"RB", DOWN(R1));
	// The touchpad, with the fingers the game would see
	pad_key(x + 134, y + 74, 112, 58, 10, NULL, DOWN(TOUCHPAD));
	for(int i = 0; i < CHIAKI_CONTROLLER_TOUCHES_MAX; i++)
		if(s->touches[i].id >= 0)
			dot(x + 134 + 100.0f * s->touches[i].x / 1920, y + 74 + 46.0f * s->touches[i].y / 1079, 12, C_ACCENT);
	pad_key(x + 112, y + 74, 14, 26, 7, NULL, DOWN(SHARE));
	pad_key(x + 254, y + 74, 14, 26, 7, NULL, DOWN(OPTIONS));
	pad_key(x + 176, y + 146, 28, 28, 14, L"PS", DOWN(PS));
	float cx = x + 66, cy = y + 128;
	pad_key(cx - 13, cy - 39, 26, 26, 6, NULL, DOWN(DPAD_UP));
	pad_key(cx - 13, cy + 13, 26, 26, 6, NULL, DOWN(DPAD_DOWN));
	pad_key(cx - 39, cy - 13, 26, 26, 6, NULL, DOWN(DPAD_LEFT));
	pad_key(cx + 13, cy - 13, 26, 26, 6, NULL, DOWN(DPAD_RIGHT));
	cx = x + 314;
	pad_key(cx - 14, cy - 44, 28, 28, 14, playstation ? L"\u25B3" : L"Y", DOWN(PYRAMID));
	pad_key(cx - 14, cy + 16, 28, 28, 14, playstation ? L"\u2715" : L"A", DOWN(CROSS));
	pad_key(cx - 44, cy - 14, 28, 28, 14, playstation ? L"\u25A1" : L"X", DOWN(BOX));
	pad_key(cx + 16, cy - 14, 28, 28, 14, playstation ? L"\u25CB" : L"B", DOWN(MOON));
	for(int side = 0; side < 2; side++)
	{
		float sx = (side ? x + 250 : x + 130) , sy = y + 216;
		int16_t ax = side ? s->right_x : s->left_x, ay = side ? s->right_y : s->left_y;
		bool down = side ? DOWN(R3) : DOWN(L3);
		dot(sx - 36, sy - 36, 72, WHITE(20));
		stroke_round(sx - 36, sy - 36, 72, 72, 36, 1, WHITE(44));
		dot(sx - 17 + 19.0f * ax / 32767, sy - 17 + 19.0f * ay / 32767, 34, down ? C_ICE : ax || ay ? C_ACCENT : WHITE(120));
	}
	#undef DOWN
}

static void page_pad(void)
{
	Settings *d = &ui.draft;
	float lx = 24, rx = 468, pw = 428, py = 78, ph = 506;
	panel(lx, py, pw, ph);
	panel(rx, py, pw, ph);

	wchar_t name[64];
	EnterCriticalSection(&g.lock);
	wcscpy(name, g.pad_name);
	ChiakiControllerState state = g.pad_now.state;
	bool playstation = g.pad_now.playstation, ds5 = g.pad_now.ds5;
	SDL_JoystickPowerLevel power = g.pad_now.power;
	LeaveCriticalSection(&g.lock);
	bool here = d->gamepad && name[0], live = g.session_live && g.connected;
	if(!here)
		chiaki_controller_state_set_idle(&state);

	float x = lx + 24, w = pw - 48, y = py + 20;
	heading(L"KOLUN", x, y);
	y += 30;
	text(!d->gamepad ? L"Gamepad kapalı" : here ? name : L"Kol bulunamadı", ui.title, x, y, w - 96, 30, C_TEXT, 0, 1);
	const wchar_t *battery = !here ? NULL : power == SDL_JOYSTICK_POWER_WIRED ? L"Kabloyla bağlı" : power == SDL_JOYSTICK_POWER_FULL ? L"Pil dolu"
		: power == SDL_JOYSTICK_POWER_MEDIUM ? L"Pil orta" : power == SDL_JOYSTICK_POWER_LOW || power == SDL_JOYSTICK_POWER_EMPTY ? L"Pil az" : NULL;
	if(battery)
		text(battery, ui.semi, x + w - 130, y, 130, 30, power == SDL_JOYSTICK_POWER_LOW || power == SDL_JOYSTICK_POWER_EMPTY ? C_AMBER : C_GREEN, 2, 1);
	y += 30;
	text(!d->gamepad ? L"Sağdaki anahtarı aç, sonra kolunu bilgisayara bağla" : here ? L"Bir tuşa bas, burada yanar. PS5'in de gördüğü bu"
		: L"Kabloyla tak veya Bluetooth'tan eşleştir, kendiliğinden görünür", ui.small, x, y, w, 24, C_MUTED, 0, 1);
	pad_draw(x, y + 38, &state, playstation || !here);
	if(here && !playstation)
		text(L"Back + Start: PS tuşu   ·   Back + Y: dokunmatik yüzey", ui.small, x, y + 318, w, 22, C_MUTED, 1, 1);
	float by = py + ph - 66, bw = (w - 12) / 2;
	if(pill_button(UI_PAD_SHAKE, L"Titreşimi dene", x, by, bw, 44, false, here && !live))
		InterlockedExchange(&g.pad_try, PAD_TRY_RUMBLE);
	if(pill_button(UI_PAD_STIFF, L"Tetikleri dene", x + bw + 12, by, bw, 44, false, here && ds5 && !live && d->pad_triggers))
		InterlockedExchange(&g.pad_try, PAD_TRY_TRIGGERS);
	if(mouse_in(x, by, bw, 44))
		ui.tip = live ? L"Oyun bağlıyken titreşimi oyun yönetir." : L"Kol kısa bir süre titrer. Gücünü sağdan ayarla.";
	else if(mouse_in(x + bw + 12, by, bw, 44))
		ui.tip = live ? L"Oyun bağlıyken tetikleri oyun yönetir." : L"DualSense'in L2 ve R2 tuşları 4 saniye sertleşir. Bas ve hisset.";

	x = rx + 24;
	y = py + 20;
	heading(L"KOL AYARLARI", x, y);
	y += 36;
	plain_switch(UI_GAMEPAD, L"PC'deki gamepad", L"Xbox veya başka bir kolla PS5'i oyna", x, y, w, &d->gamepad);
	y += 60;
	plain_switch(UI_PAD_TRIGGERS, L"Uyarlanır tetikler", L"DualSense'in tetikleri oyuna göre sertleşir", x, y, w, &d->pad_triggers);
	y += 60;
	plain_switch(UI_SWIPE, L"Dokunmatikte kaydırma", L"DualSense'te basmadan parmakla kaydır", x, y, w, &d->touch_swipe);
	if(mouse_in(x, y, w, 50))
		ui.tip = L"Haritayı veya menüyü parmakla kaydırmak için. Açıkken elin değince harita kendiliğinden açılabilir.";
	y += 62;
	wchar_t t[32];
	text(L"Titreşim gücü", ui.semi, x, y, w - 70, 26, C_TEXT, 0, 1);
	swprintf(t, 32, tr(L"%%%d"), d->pad_rumble);
	text(t, ui.semi, x + w - 70, y, 70, 26, C_TEXT, 2, 1);
	bool moved = slider(UI_PAD_RUMBLE, x + 8, y + 26, w - 16, &d->pad_rumble, 0, 200);
	if(mouse_in(x, y, w, 54))
		ui.tip = L"Oyunun titreşimini güçlendirir veya hafifletir. %0 kapatır.";
	y += 62;
	text(L"Analog ölü bölgesi", ui.semi, x, y, w - 70, 26, C_TEXT, 0, 1);
	swprintf(t, 32, tr(L"%%%d"), d->pad_dead);
	text(t, ui.semi, x + w - 70, y, 70, 26, C_TEXT, 2, 1);
	moved = slider(UI_PAD_DEAD, x + 8, y + 26, w - 16, &d->pad_dead, 0, 30) || moved;
	if(mouse_in(x, y, w, 54))
		ui.tip = L"Kamera kendiliğinden dönüyorsa artır. Soldaki analoglar bırakınca ortada gri durmalı.";
	y += 60;
	heading(L"DRIFT DÜZELTME", x, y);
	bool measuring = g.drift == DRIFT_ASKED || g.drift == DRIFT_MEASURING;
	wchar_t drift[96];
	if(g.drift_left || g.drift_right)
		swprintf(drift, 96, tr(L"Düzeltiliyor: sol %%%ld, sağ %%%ld"), (long)g.drift_left, (long)g.drift_right);
	else
		wcscpy(drift, tr(L"Düzeltme yok"));
	text(measuring ? L"Ölçülüyor, analoglara dokunma..." : drift, ui.small, x + 150, y, w - 150, 22, measuring ? C_AMBER : C_MUTED, 2, 1);
	y += 28;
	float dw2 = (w - 12) / 2;
	if(pill_button(UI_DRIFT, L"Ölç ve düzelt", x, y, dw2, 36, false, here && !measuring))
	{
		InterlockedExchange(&g.drift, DRIFT_ASKED);
		set_status(L"Kolu masaya koy ve analoglara dokunma. 3 saniye sürer");
	}
	if(mouse_in(x, y, dw2, 36))
		ui.tip = L"Risksiz: kaymayı ölçer ve uygulama içinde düzeltir. Kolda bir şey değişmez, PS5'e doğrudan bağlıyken işlemez.";
	if(pill_button(UI_DRIFT_CLEAR, L"Düzeltmeyi kaldır", x + dw2 + 12, y, dw2, 36, false, here && !measuring && (g.drift_left || g.drift_right)))
		InterlockedExchange(&g.drift, DRIFT_CLEAR);
	y += 44;
	if(pill_button(UI_FIX, L"Kolun içine kalıcı yaz (riskli)", x, y, w, 36, false, here && ds5 && !live && !measuring && !g.fix_running))
		fix_say(FIX_WARN);
	if(mouse_in(x, y, w, 36))
		ui.tip = L"Yalnızca kabloyla bağlı DualSense'te. Kolun kendi orta ayarını değiştirir, PS5'te de geçerli olur. Önce uyarıyı oku.";

	if(moved)
	{
		// Felt at once while dragging, and written to disk when let go
		EnterCriticalSection(&g.lock);
		g.settings.pad_rumble = d->pad_rumble;
		g.settings.pad_dead = d->pad_dead;
		LeaveCriticalSection(&g.lock);
		ui.pad_unsaved = true;
	}
	if(ui.pad_unsaved && ui.active != UI_PAD_RUMBLE && ui.active != UI_PAD_DEAD)
	{
		ui.pad_unsaved = false;
		config_set_int("pad_rumble", d->pad_rumble);
		config_set_int("pad_dead", d->pad_dead);
	}
	Settings current = settings_get();
	if(settings_dirty(d, &current))
		settings_commit(d);
}

static void page_pair(void)
{
	float w = (UI_W - 48 - 32) / 3.0f, y = 78, h = 506;
	static const wchar_t *const titles[] = { L"PS5'i bul", L"Hesabını bağla", L"Kodu gir" };
	static const wchar_t *const bodies[] = {
		L"PS5'ini aç.\n\nOtomatik bul'a bas, uygulama PS5'i bulur.\n\nBulamazsa IP adresini kutuya yaz.\nPS5'te: Ayarlar > Sistem > Sistem Yazılımı > Konsol Bilgisi",
		L"PSN ile giriş yap'a bas.\n\nAçılan sayfada giriş yap. Gerisi kendiliğinden olur.\n\nOlmazsa adres çubuğundaki adresi kopyala.\nŞifren sadece Sony'ye gider.",
		L"PS5'te şuraya git:\nAyarlar > Sistem > Uzaktan Oynatma > Cihazı Bağla\n\nEkranda çıkan 8 haneli kodu kutuya yaz. Hepsi bu, bir kere yapman yeterli."
	};
	static const wchar_t *const nums[] = { L"1", L"2", L"3" };
	bool paired_view = g.paired && !ui.repairing;
	// A paired PS5 has done step two even if the account field was cleared afterwards
	bool steps_done[3] = { GetWindowTextLengthW(ui.edits[0]) > 0, GetWindowTextLengthW(ui.edits[1]) > 0 || paired_view, paired_view };
	float field_y = y + 372;
	int next_step = !steps_done[0] ? 0 : !steps_done[1] ? 1 : !steps_done[2] ? 2 : 3;
	for(int i = 0; i < 3; i++)
	{
		float x = 24 + i * (w + 16);
		panel(x, y, w, h);
		stroke_round(x, y, w, h, 22, 2, COLOR((int)(255 * anim(UI_MAX + UI_FIND + i, next_step == i ? 1.0f : 0)), 255, 255, 255));
		dot(x + 20, y + 20, 36, steps_done[i] ? COLOR(255, 34, 160, 90) : C_ACCENT);
		if(steps_done[i])
			text(ICON_CHECK, ui.icon, x + 20, y + 20, 36, 36, C_TEXT, 1, 1);
		else
			text(nums[i], ui.title, x + 20, y + 20, 36, 36, C_TEXT, 1, 1);
		text(titles[i], ui.title, x + 66, y + 20, w - 80, 36, C_TEXT, 0, 1);
		bool done = i == 2 && paired_view;
		static const wchar_t *const step_icons[] = { ICON_STEP_FIND, ICON_STEP_ACCOUNT, ICON_STEP_CODE };
		// The third step's space holds the Cancel button while pairing again
		if(i != 2 || !g.paired || paired_view)
			text(done ? ICON_CHECK : step_icons[i], ui.icon_large, x, y + 262, w, 100, steps_done[i] ? COLOR(46, 74, 222, 128) : WHITE(next_step == i ? 46 : 22), 1, 1);
		text(done ? L"PS5 eşleşti. Bir daha kod girmen gerekmez.\n\nOynat sayfasından Ses veya Görüntü'yü aç, yeterli.\n\nKodu sadece başka bir hesap bağlamak istersen girersin." : bodies[i], ui.body, x + 20, y + 74, w - 40, 284, WHITE(205), 0, 0);
		if(!done)
		{
			fill_round(x + 20, field_y, w - 40, 44, 14, C_FIELD);
			if(GetFocus() == ui.edits[i])
				stroke_round(x + 20, field_y, w - 40, 44, 14, 2, C_ACCENT);
		}
	}
	ShowWindow(ui.edits[2], paired_view ? SW_HIDE : SW_SHOW);
	float x0 = 24, x1 = 24 + w + 16, x2 = 24 + 2 * (w + 16), by = y + 432, bw = w - 40;
	if(pill_button(UI_FIND, finding ? L"Aranıyor..." : L"Otomatik bul", x0 + 20, by, bw, 46, next_step == 0, !finding))
		find_ps5();
	if(pill_button(UI_LOGIN, ui.logging_in ? L"Giriş bekleniyor (iptal)" : L"PSN ile giriş yap", x1 + 20, by, bw - 58, 46, next_step == 1, true))
	{
		if(ui.logging_in)
			login_cancel = 1;
		else
		{
			ui.logging_in = true;
			CloseHandle(CreateThread(NULL, 0, login_main, NULL, 0, NULL));
			set_status(L"Tarayıcında açılan Sony sayfasından giriş yap");
		}
	}
	if(pill_button(UI_ACCOUNT_CLEAR, L"Sil", x1 + 20 + bw - 50, by, 50, 46, false, true))
	{
		SetDlgItemTextW(g.hwnd, ID_ACCOUNT, L"");
		ui.repairing = true;
		ui.again = true;
		set_status(L"Hesap kimliği silindi. Yeni hesapla giriş yapıp eşleştirebilirsin");
	}
	if(mouse_in(x1 + 20 + bw - 50, by, 50, 46))
		ui.tip = L"Kayıtlı hesap kimliğini siler. Eski eşleştirme, yenisini yapana kadar çalışır.";
	if(paired_view)
	{
		if(pill_button(UI_REPAIR, L"Başka hesapla eşleştir", x2 + 20, by - 56, bw, 46, false, true))
		{
			ui.repairing = true;
			ui.again = true;
		}
		if(pill_button(UI_PAIR, L"Oynat'a dön", x2 + 20, by, bw, 46, true, true))
			show_page(PAGE_PLAY);
	}
	else
	{
		// The old pairing keeps working until a new one replaces it, so this can always be undone
		if(g.paired && pill_button(UI_REPAIR, L"Vazgeç", x2 + 20, field_y - 56, bw, 46, false, true))
		{
			ui.repairing = false;
			ui.again = true;
			set_status(L"Eski eşleştirme kullanılmaya devam ediyor");
		}
		if(pill_button(UI_PAIR, g.pairing ? L"Eşleştiriliyor..." : L"Eşleştir", x2 + 20, by, bw, 46, next_step == 2, !g.pairing))
			pair_start();
	}
}

static void top_bar(void)
{
	GdipFlush(ui.gx, FlushIntentionSync);
	DrawIconEx(ui.back_dc, S(24), S(18), ui.logo, S(44), S(44), 0, NULL, DI_NORMAL);
	text(L"Steadcast", ui.title, 76, 18, 104, 44, C_TEXT, 0, 1);

	static const wchar_t *const names[] = { L"Oynat", L"Ayarlar", L"Eşleştirme", L"Gamepad" };
	float x = 178, y = 20, h = 40, w = 100;
	float slide = anim(UI_NAV0 + UI_MAX, (float)ui.page);
	for(int i = 0; i < PAGE_COUNT; i++)
	{
		float bx = x + 4 + i * w;
		Hit b = hit(UI_NAV0 + i, bx, y + 4, w, h - 8);
		float hover = anim(UI_NAV0 + i, b.hot && ui.page != i ? 1.0f : 0);
		if(hover > 0)
			fill_round(bx, y + 4, w, h - 8, (h - 8) / 2, COLOR((int)(20 * hover), 255, 255, 255));
	}
	// The page you're on is white with a bar under it, the others step back. The bar's ends have the
	// slant of the cut in the icon's S.
	float bar = x + 4 + slide * w + w / 2 - 19;
	GpPointF slanted[4] = { { F(bar + 3), F(y + h - 4) }, { F(bar + 40), F(y + h - 4) }, { F(bar + 37), F(y + h) }, { F(bar), F(y + h) } };
	GpSolidFill *ice;
	GdipCreateSolidFill(C_ICE, &ice);
	GdipFillPolygon(ui.gx, (GpBrush *)ice, slanted, 4, FillModeAlternate);
	GdipDeleteBrush((GpBrush *)ice);
	for(int i = 0; i < PAGE_COUNT; i++)
	{
		float bx = x + 4 + i * w;
		Hit b = hit(UI_NAV0 + i, bx, y + 4, w, h - 8);
		text(names[i], ui.page == i ? ui.title : ui.semi, bx, y + 4, w, h - 8, ui.page == i ? C_TEXT : b.hot ? WHITE(225) : C_MUTED, 1, 1);
		if(b.click)
			show_page(i);
	}

	if(chip(UI_LANG0, L"TR", 590, y + 4, 42, h - 8, !lang_english) && lang_english)
	{
		lang_english = false;
		config_set("lang", "tr");
		edit_cues();
	}
	if(chip(UI_LANG0 + 1, L"EN", 636, y + 4, 42, h - 8, lang_english) && !lang_english)
	{
		lang_english = true;
		config_set("lang", "en");
		edit_cues();
	}

	wchar_t host[300];
	char host_text[256];
	host_get(host_text, sizeof(host_text));
	bool live = (g.want_audio || g.want_video) && g.connected;
	wcscpy(host, !g.paired ? L"PS5 eşleşmedi" : live ? L"PS5 bağlı" : L"PS5 bağlı değil");
	float pw = 210, px = UI_W - 24 - pw;
	fill_round(px, y, pw, h, h / 2, C_GLASS);
	stroke_round(px, y, pw, h, h / 2, 1, WHITE(20));
	dot(px + 16, y + 15, 10, live ? C_GREEN : g.paired ? WHITE(120) : C_AMBER);
	if(g.paired && mouse_in(px, y, pw, h))
	{
		static wchar_t address_tip[300];
		swprintf(address_tip, 300, tr(L"PS5 adresi: %hs"), host_text);
		ui.tip = address_tip;
	}
	text(host, ui.body, px + 34, y, pw - 44, h, C_TEXT, 0, 1);
	bool pad_on;
	EnterCriticalSection(&g.lock);
	pad_on = g.pad_name[0] != 0;
	LeaveCriticalSection(&g.lock);
	if(pad_on)
	{
		text(ICON_GAMEPAD, ui.icon, px + pw - 40, y, 28, h, C_GREEN, 1, 1);
		if(mouse_in(px + pw - 40, y, 28, h))
			ui.tip = L"Gamepad bağlı";
	}
}

static void status_bar(void)
{
	float x = 24, y = UI_H - 64, w = UI_W - 48, h = 48;
	fill_round(x, y, w, h, 16, C_BAR);
	stroke_round(x, y, w, h, 16, 1, WHITE(20));
	bool on = g.want_audio || g.want_video;
	bool live = on && g.connected;
	text(live ? ICON_CHECK : on ? ICON_SYNC : ICON_INFO, ui.icon, x + 8, y, 36, h, live ? C_GREEN : on ? C_AMBER : C_MUTED, 1, 1);

	wchar_t status[256];
	EnterCriticalSection(&g.lock);
	wcscpy(status, g.status);
	LeaveCriticalSection(&g.lock);

	Settings current = settings_get();
	float tw = w - 56;
	if(ui.page == PAGE_SETTINGS && settings_dirty(&ui.draft, &current))
	{
		tw -= 130;
		if(pill_button(UI_APPLY, L"Uygula", x + w - 124, y + 7, 114, 34, true, true))
		{
			settings_commit(&ui.draft);
			set_status(hotkeys_register(&ui.draft) ? L"Ayarlar uygulandı" : L"Ayarlar uygulandı ama bir kısayol başka programda kullanılıyor");
		}
	}
	else if(g.ps5_standby)
	{
		tw -= 170;
		if(pill_button(UI_WAKE, L"PS5'i uyandır", x + w - 164, y + 7, 154, 34, true, true))
			CloseHandle(CreateThread(NULL, 0, ps5_wake_thread, NULL, 0, NULL));
	}
	else if(ui.pad_offer_at && !current.gamepad && GetTickCount() - ui.pad_offer_at < PAD_OFFER_MS)
	{
		tw -= 170;
		if(pill_button(UI_PAD_ON, L"Gamepad'i aç", x + w - 164, y + 7, 154, 34, true, true))
		{
			ui.pad_offer_at = 0;
			current.gamepad = 1;
			settings_commit(&current);
			CHIAKI_LOGI(&g.log, "Gamepad setting turned on from the offer");
			set_status(L"Gamepad açıldı. Kol aranıyor...");
		}
	}
	else if(ui.weak && g.want_video)
	{
		tw -= 170;
		int lower = preset_lower(&current); // Below the lowest quality, only dropping the video is left
		if(pill_button(UI_LOWER, ui.loop ? L"Kaliteyi yükselt" : lower >= 0 ? L"Kaliteyi düşür" : L"Sadece ses", x + w - 164, y + 7, 154, 34, true, true))
		{
			ui.weak = false;
			if(ui.loop)
			{
				CHIAKI_LOGI(&g.log, "Quality raised from the frame loss loop warning, %d kbps to Balanced", current.kbps);
				ui.loop = false;
				preset_select(PRESET_DEFAULT);
			}
			else if(lower < 0)
				audio_only_select();
			else
				preset_select(lower);
		}
	}
	else if(g.update_ready)
	{
		bool one_click = update_available_here();
		wchar_t label[64];
		swprintf(label, 64, tr(one_click ? L"Güncelle: %hs" : L"Yeni sürüm: %hs"), g.update_tag);
		tw -= 190;
		if(pill_button(UI_UPDATE_NOW, g.update_busy ? L"Güncelleniyor..." : label, x + w - 184, y + 7, 174, 34, true, !g.update_busy))
		{
			if(one_click)
				update_begin();
			else
				ShellExecuteW(NULL, L"open", RELEASES_URL, NULL, NULL, SW_SHOWNORMAL);
		}
	}
	else if(ui.page == PAGE_PLAY)
	{
		tw -= 120;
		if(pill_button(UI_DETAILS, ui.details ? L"Detayları gizle" : L"Detaylar", x + w - 134, y + 7, 124, 34, false, true))
		{
			ui.details = !ui.details;
			config_set_int("details", ui.details);
		}
	}
	const wchar_t *shown = status;
	if(g.update_note && GetTickCount() - g.update_note_at < 8000 && !g.update_busy)
		shown = g.update_note;
	text(ui.tip ? ui.tip : shown, ui.body, x + 46, y, tw, h, C_TEXT, 0, 1);
}

static void devices_load(void)
{
	ui.device_count = SDL_GetNumAudioDevices(0);
	if(ui.device_count <= 0)
	{
		ui.device_count = 0;
		return;
	}
	ui.devices = calloc(ui.device_count, sizeof(char *));
	for(int i = 0; i < ui.device_count; i++)
	{
		const char *name = SDL_GetAudioDeviceName(i, 0);
		ui.devices[i] = strdup(name ? name : "");
	}
}

// ---------- first-run tour ----------

// Raise this to show the tour again to everyone after a big change
#define TOUR_VERSION 1
#define TOUR_W 420
#define TOUR_H 222

enum { TOUR_WELCOME, TOUR_PAIR, TOUR_AUDIO, TOUR_VIDEO, TOUR_QUALITY, TOUR_SETTINGS, TOUR_DONE, TOUR_STEPS };

static void tour_start(void)
{
	ui.tour_pending = false;
	ui.tour = 1;
	show_page(PAGE_PLAY); // the pairing page's text boxes are windows the overlay can't cover
}

static void tour_end(void)
{
	ui.tour = 0;
	config_set_int("tour_seen", TOUR_VERSION);
	if(!g.paired)
		show_page(PAGE_PAIR);
	ui.again = true;
}

static void ui_frame(void);

static void tour_step(int delta)
{
	int step = ui.tour - 1 + delta;
	if(step >= TOUR_STEPS)
		tour_end();
	else if(step >= 0)
		ui.tour = step + 1;
	ui.again = true;
}

// What each step points at, in layout units. False for the steps with nothing to point at.
static bool tour_spot(int step, RectF *out)
{
	RectF r;
	if(step == TOUR_PAIR || step == TOUR_SETTINGS)
		r = ui.rects[UI_NAV0 + (step == TOUR_PAIR ? PAGE_PAIR : PAGE_SETTINGS)];
	else if(step == TOUR_AUDIO || step == TOUR_VIDEO)
		r = ui.card_rects[step == TOUR_VIDEO];
	else if(step == TOUR_QUALITY)
	{
		RectF a = ui.rects[UI_AUDIO_ONLY], b = ui.rects[UI_PRESET0 + PRESET_COUNT];
		r = (RectF){ a.X, a.Y, b.X + b.Width - a.X, a.Height };
	}
	else
		return false;
	*out = (RectF){ r.X - 6, r.Y - 6, r.Width + 12, r.Height + 12 };
	return r.Width > 0;
}

// Darkens the whole window except an optional spotlight, for the tour and the update screen
static void overlay_dim(const RectF *spot)
{
	GpPath *dark;
	GdipCreatePath(FillModeAlternate, &dark);
	GdipAddPathRectangle(dark, 0, 0, F(UI_W), F(UI_H));
	if(spot)
	{
		GpPath *hole = path_round(F(spot->X), F(spot->Y), F(spot->Width), F(spot->Height), F(18));
		GdipAddPathPath(dark, hole, FALSE);
		GdipDeletePath(hole);
	}
	GpSolidFill *shade;
	GdipCreateSolidFill(COLOR(190, 1, 5, 16), &shade);
	GdipFillPath(ui.gx, (GpBrush *)shade, dark);
	GdipDeleteBrush((GpBrush *)shade);
	GdipDeletePath(dark);
	if(spot)
		stroke_round(spot->X, spot->Y, spot->Width, spot->Height, 18, 2.5f, WHITE(240));
}

static void overlay_card(float x, float y, float w, float h)
{
	shadow(x, y, w, h, 22);
	fill_round(x, y, w, h, 22, COLOR(255, 10, 22, 52));
	stroke_round(x, y, w, h, 22, 1, WHITE(34));
}

// Shown for the whole download, so nobody wonders why the app is about to close
static void update_screen_draw(void)
{
	overlay_dim(NULL);
	float w = 460, h = 222, x = (UI_W - w) / 2, y = (UI_H - h) / 2;
	overlay_card(x, y, w, h);
	dot(x + 26, y + 26, 48, C_ACCENT);
	text(ICON_SYNC, ui.icon, x + 26, y + 26, 48, 48, C_TEXT, 1, 1);
	text(L"Yeni sürüm geldi!", ui.title, x + 90, y + 26, w - 116, 48, C_TEXT, 0, 1);
	wchar_t body[256];
	swprintf(body, 256, tr(L"Steadcast %hs yükleniyor. Bitince uygulama kendiliğinden yeniden açılır, eşleştirmen ve ayarların aynen kalır."), g.update_tag);
	text(body, ui.body, x + 26, y + 88, w - 52, 60, WHITE(215), 0, 0);
	int percent = g.update_percent < 0 ? 0 : g.update_percent > 100 ? 100 : (int)g.update_percent;
	float bx = x + 26, by = y + h - 40, bw = w - 52;
	text(percent >= 100 ? L"Hazırlanıyor" : L"İndiriliyor", ui.semi, bx, by - 32, bw - 60, 26, C_MUTED, 0, 1);
	if(percent < 100)
	{
		wchar_t pct[32];
		swprintf(pct, 32, tr(L"%%%d"), percent);
		text(pct, ui.semi, bx + bw - 60, by - 32, 60, 26, C_TEXT, 2, 1);
	}
	fill_round(bx, by, bw, 10, 5, WHITE(30));
	if(percent > 0)
		fill_round(bx, by, bw * percent / 100 < 10 ? 10 : bw * percent / 100, 10, 5, C_ACCENT);
}

// Everything about writing into the pad happens here, step by step, with a way out at each one
static void fix_draw(LONG state)
{
	overlay_dim(NULL);
	bool warn = state == FIX_WARN;
	float w = 560, h = warn ? 392 : 250, x = (UI_W - w) / 2, y = (UI_H - h) / 2;
	overlay_card(x, y, w, h);
	const wchar_t *title = warn ? L"Dikkat: kolun içine yazılacak" : state == FIX_CORNER ? L"Analogları köşeye it ve bırak" : state == FIX_TRY ? L"Şimdi dene, henüz kaydedilmedi"
		: state == FIX_SAVED ? L"Kola yazıldı" : state == FIX_RESTORED ? L"Kol eski ayarına döndü" : state == FIX_FAILED ? L"Olmadı" : L"Kolla konuşuluyor...";
	dot(x + 26, y + 24, 44, warn || state == FIX_FAILED ? COLOR(255, 190, 110, 10) : C_ACCENT);
	text(state == FIX_SAVED || state == FIX_RESTORED ? ICON_CHECK : warn || state == FIX_FAILED ? L"\uE7BA" : ICON_GAMEPAD, ui.icon, x + 26, y + 24, 44, 44, C_TEXT, 1, 1);
	text(title, ui.title, x + 84, y + 24, w - 110, 44, C_TEXT, 0, 1);
	static const wchar_t *const corners[FIX_CORNERS] = { L"sol üst", L"sağ üst", L"sol alt", L"sağ alt" };
	wchar_t body[512];
	const wchar_t *error = g.fix_error;
	if(warn)
		wcscpy(body, tr(L"Bu işlem DualSense'in kendi orta ayarını kalıcı değiştirir. PS5'te de geçerli olur.\n\n•  Drift aşınmadan olur. Bu ayar onu bir süre gizler, aşınmayı onarmaz.\n•  Analogları daha kötü yapabilir veya kolu bozabilir.\n•  Gerçek bir kolda henüz denemedik. Sorumluluk sende.\n•  Eski ayar saklanır, \"Eski ayara dön\" ile geri yazılabilir. Yine de garanti değil.\n\nBitene kadar kabloyu çıkarma. Önce risksiz olan \"Ölç ve düzelt\"i dene."));
	else if(state == FIX_CORNER)
		swprintf(body, 512, tr(L"%ld / 4: İki analoğu birlikte %ls köşeye sonuna kadar it, sonra ikisini de bırak. Kendi kendilerine ortaya dönsünler. Dokunmadan Devam'a bas."), (long)g.fix_corner + 1, tr(corners[g.fix_corner & 3]));
	else if(state == FIX_TRY)
		wcscpy(body, tr(L"Yeni ayar şu an yalnızca geçici. Analogları birkaç kez çevirip bırak. Ortaya iyi dönüyorsa kaydet. Kötüyse vazgeç, kol eski ayarıyla açılır."));
	else if(state == FIX_SAVED)
		wcscpy(body, tr(L"Yeni orta ayarı kolda saklandı, PS5'te de geçerli. Beğenmezsen aynı yerden eski ayara dönebilirsin."));
	else if(state == FIX_RESTORED)
		wcscpy(body, tr(L"İlk yazmadan önceki ayar kola geri yazıldı."));
	else if(state == FIX_FAILED)
		wcscpy(body, tr(error ? error : L"Kol cevap vermiyor"));
	else
		wcscpy(body, tr(L"Kabloyu çıkarma, analoglara dokunma."));
	text(body, ui.body, x + 28, y + 84, w - 56, h - 160, WHITE(215), 0, 0);
	if(warn)
		text(L"Yöntem: DualShock Calibration GUI, the_al ve katkıda bulunanlar (MIT)", ui.small, x + 28, y + h - 96, w - 56, 20, C_MUTED, 0, 1);

	float by = y + h - 62, bw = 158;
	bool over = state == FIX_SAVED || state == FIX_RESTORED || state == FIX_FAILED;
	if(state == FIX_WORKING)
		return;
	if(pill_button(UI_FIX_NO, over ? L"Tamam" : L"Vazgeç", x + w - 26 - bw - (over ? 0 : bw + 12), by, bw, 42, over || warn, true))
	{
		if(warn || over)
			fix_say(FIX_NONE);
		else
			InterlockedExchange(&g.fix_answer, FIX_ANSWER_CANCEL);
	}
	if(!over && pill_button(UI_FIX_GO, warn ? L"Riski alıyorum" : state == FIX_TRY ? L"Kalıcı kaydet" : L"Devam", x + w - 26 - bw, by, bw, 42, !warn, true))
	{
		if(warn)
			fix_start(false);
		else
			InterlockedExchange(&g.fix_answer, FIX_ANSWER_GO);
	}
	if((warn || state == FIX_FAILED) && pill_button(UI_FIX_OLD, L"Eski ayara dön", x + 26, by, bw, 42, false, true))
		fix_start(true);
}

#ifdef PSSTREAM_TEST
static int test_stepless; // the tour was drawn while it wasn't showing
#endif

static void tour_draw(void)
{
	if(!ui.tour)
	{
#ifdef PSSTREAM_TEST
		test_stepless++;
#endif
		return;
	}
	int step = ui.tour - 1;
	RectF spot;
	bool has_spot = tour_spot(step, &spot);
	// Everything but the spotlight goes dark, so it's clear where to look
	overlay_dim(has_spot ? &spot : NULL);

	// The card sits beside the spotlight: below, above, right or left, whichever fits first
	float x = (UI_W - TOUR_W) / 2.0f, y = (UI_H - TOUR_H) / 2.0f;
	if(has_spot)
	{
		float cx = spot.X + spot.Width / 2 - TOUR_W / 2.0f, cy = spot.Y;
		cx = cx < 12 ? 12 : cx > UI_W - TOUR_W - 12 ? UI_W - TOUR_W - 12 : cx;
		cy = cy < 12 ? 12 : cy > UI_H - TOUR_H - 12 ? UI_H - TOUR_H - 12 : cy;
		if(spot.Y + spot.Height + 12 + TOUR_H <= UI_H - 8)
			x = cx, y = spot.Y + spot.Height + 12;
		else if(spot.Y - 12 - TOUR_H >= 8)
			x = cx, y = spot.Y - 12 - TOUR_H;
		else if(spot.X + spot.Width + 12 + TOUR_W <= UI_W - 8)
			x = spot.X + spot.Width + 12, y = cy;
		else if(spot.X - 12 - TOUR_W >= 8)
			x = spot.X - 12 - TOUR_W, y = cy;
	}
	overlay_card(x, y, TOUR_W, TOUR_H);

	static const wchar_t *const titles[TOUR_STEPS] = {
		L"Steadcast'e hoş geldin!", L"Önce PS5'i bir kez tanıt", L"Oyunun sesi bilgisayarda", L"Görüntü ve Discord",
		L"İnternetin zayıfsa", L"Ayarlar ve gamepad", L"Hazırsın!",
	};
	static const wchar_t *const bodies[TOUR_STEPS] = {
		L"PS5'indeki oyunun sesini ve görüntüsünü bu bilgisayara getirir. Nasıl kullanılacağını birkaç kısa adımda göstereyim. İstemezsen turu geçebilirsin.",
		NULL,
		L"Ses'teki Aç'a bas, oyunun sesi bilgisayardan gelir. PS5 dinlenme modundaysa uygulama onu kendisi uyandırır. Hoparlör simgesi sesi anında kısar.",
		L"Görüntü'deki Aç'a bas, oyun ayrı bir pencerede açılır. Discord'da yayın yaparken \"Steadcast - Görüntü\" penceresini seç. F11 tam ekran yapar.",
		L"Wi-Fi zayıfsa Sadece ses'i ya da En düşük'ü seç. Bağlantı bozulunca uygulama altta seni uyarır ve kaliteyi tek tuşla düşürmeyi önerir.",
		L"Buradan Xbox kolunla oynamayı, kısayolları ve Windows açılınca başlamayı ayarlarsın. Pencereyi küçültünce uygulama saatin yanına iner.",
		L"Bu turu istediğin zaman Ayarlar'dan tekrar açabilirsin. İyi oyunlar!",
	};
	const wchar_t *body = bodies[step];
	if(step == TOUR_PAIR)
		body = g.paired ? L"PS5'in zaten eşleşmiş, bu adımı geçebilirsin. Başka bir PS5 kullanırsan buradan yeniden eşleştirirsin."
			: L"Eşleştirme'de PSN ile giriş yap, sonra PS5'te Ayarlar > Sistem > Uzaktan Oynatma > Cihazı Bağla'daki 8 haneli kodu yaz. Bunu bir kere yaparsın.";

	// Progress dots, so it's clear how short this is
	for(int i = 0; i < TOUR_STEPS; i++)
		fill_round(x + 28 + i * 14 + (i > step ? 14 : 0), y + 26, i == step ? 22 : 8, 8, 4, i == step ? C_ACCENT : i < step ? WHITE(120) : WHITE(45));
	text(titles[step], ui.title, x + 26, y + 46, TOUR_W - 52, 36, C_TEXT, 0, 1);
	text(body, ui.body, x + 26, y + 88, TOUR_W - 52, 86, WHITE(215), 0, 0);

	float by = y + TOUR_H - 58;
	bool last = step == TOUR_DONE;
	if(!last && pill_button(UI_TOUR_SKIP, L"Turu geç", x + 20, by, 110, 38, false, true))
	{
		tour_end();
		return;
	}
	if(step > 0 && pill_button(UI_TOUR_BACK, L"Geri", x + TOUR_W - 236, by, 92, 38, false, true))
	{
		tour_step(-1);
		return;
	}
	const wchar_t *next = step == TOUR_WELCOME ? L"Başla" : last ? (g.paired ? L"Başlayalım" : L"Eşleştirmeye geç") : L"İleri";
	if(pill_button(UI_TOUR_NEXT, next, x + TOUR_W - 136, by, 116, 38, true, true))
		tour_step(1);
}

// Tab goes through the widgets as one reads, row by row, and Shift+Tab goes back
#define FOCUS_ORDER(i) (floorf(ui.rects[i].Y / 24) * 10000 + ui.rects[i].X)
static void focus_move(bool back)
{
	int best = UI_NONE, edge = UI_NONE;
	for(int i = 1; i < UI_MAX; i++)
	{
		if(!ui.rect_set[i] || i == ui.focus)
			continue;
		float at = FOCUS_ORDER(i);
		if(edge == UI_NONE || (back ? at > FOCUS_ORDER(edge) : at < FOCUS_ORDER(edge)))
			edge = i;
		if(ui.focus && (back ? at < FOCUS_ORDER(ui.focus) : at > FOCUS_ORDER(ui.focus))
			&& (best == UI_NONE || (back ? at > FOCUS_ORDER(best) : at < FOCUS_ORDER(best))))
			best = i;
	}
	ui.focus = best ? best : edge;
}

// The text fields on the pairing page are windows of their own. They come after the drawn widgets.
static bool field_next(int from, int step)
{
	for(int i = from; i >= 0 && i < 3; i += step)
		if(IsWindowVisible(ui.edits[i]))
		{
			SetFocus(ui.edits[i]);
			SendMessageW(ui.edits[i], EM_SETSEL, 0, -1);
			return true;
		}
	return false;
}

static bool focus_key(int vk)
{
	if(vk == VK_TAB)
	{
		bool back = GetKeyState(VK_SHIFT) < 0;
		int field = -1, was = ui.focus;
		HWND at = GetFocus();
		for(int i = 0; i < 3; i++)
			field = ui.edits[i] == at ? i : field;
		if(field >= 0)
		{
			if(field_next(field + (back ? -1 : 1), back ? -1 : 1))
				return true;
			SetFocus(g.hwnd);
			ui.focus = UI_NONE;
		}
		focus_move(back);
		// Past the end, or back from the start: the fields' turn
		bool wrapped = was && (back ? FOCUS_ORDER(ui.focus) >= FOCUS_ORDER(was) : FOCUS_ORDER(ui.focus) <= FOCUS_ORDER(was));
		if(field < 0 && (wrapped || (!was && back)) && field_next(back ? 2 : 0, back ? -1 : 1))
			ui.focus = UI_NONE;
	}
	else if(ui.focus && (vk == VK_RETURN || vk == VK_SPACE))
		ui.key_click = ui.focus;
	else if(ui.focus && (vk == VK_LEFT || vk == VK_RIGHT))
		ui.key_step = vk == VK_RIGHT ? 1 : -1;
	else if(ui.focus && vk == VK_ESCAPE)
		ui.focus = UI_NONE;
	else
		return false;
	ui_frame();
	if(ui.volume_unsaved)
	{
		ui.volume_unsaved = false;
		config_set_int("volume", settings_get().volume);
	}
	return true;
}

static bool tour_key(int vk)
{
	if(!ui.tour)
		return false;
	if(vk == VK_ESCAPE)
		tour_end();
	else if(vk == VK_RIGHT || vk == VK_RETURN || vk == VK_SPACE)
		tour_step(1);
	else if(vk == VK_LEFT)
		tour_step(-1);
	ui_frame();
	return true;
}

static void ui_frame(void)
{
	if(ui.in_frame)
		return;
	ui.in_frame = true;
	double frame_at = now_ms();
	double frame_ms = frame_at - ui.anim_last;
	ui.anim_last = frame_at;
	ui.anim_step = 1 - (float)exp(-(frame_ms > 33 ? 33 : frame_ms) / 45.0);
	ui.animating = false;
	BitBlt(ui.back_dc, 0, 0, S(UI_W), S(UI_H), ui.bg_dc, 0, 0, SRCCOPY);
	if(ui.tour_pending && IsWindowVisible(g.hwnd) && !IsIconic(g.hwnd))
		tour_start();
	int passes = 0;
	g.pad_view = ui.page == PAGE_PAD && IsWindowVisible(g.hwnd) && !IsIconic(g.hwnd);
#ifdef PSSTREAM_TEST
	g.pad_view = ui.page == PAGE_PAD;
#endif
	do
	{
		if(passes)
			BitBlt(ui.back_dc, 0, 0, S(UI_W), S(UI_H), ui.bg_dc, 0, 0, SRCCOPY);
		ui.again = false;
		ui.tip = NULL;
		memset(ui.rect_set, 0, sizeof(ui.rect_set));
		// Under the tour or the update screen, the page is only a picture: it sees no mouse
		// Looked at once: other threads end the update and the writing. When one did between here and the
		// drawing, the tour was drawn in its place without a step to show, and the app crashed.
		bool updating = g.update_busy != 0;
		LONG fixing = g.fix_state;
		bool modal = ui.tour || updating || fixing;
		int key_click = ui.key_click;
		float mx = ui.mx, my = ui.my;
		bool press = ui.press, release = ui.release;
		if(modal)
		{
			ui.mx = ui.my = -10000;
			ui.press = ui.release = false;
			ui.key_click = ui.key_step = 0;
		}
		top_bar();
		if(ui.page == PAGE_PLAY)
			page_play();
		else if(ui.page == PAGE_SETTINGS)
			page_settings();
		else if(ui.page == PAGE_PAD)
			page_pad();
		else
			page_pair();
		status_bar();
		if(modal)
		{
			ui.mx = mx;
			ui.my = my;
			ui.press = press;
			ui.release = release;
			ui.tip = NULL;
			if(updating)
				update_screen_draw();
			else if(fixing)
			{
				memset(ui.rect_set, 0, sizeof(ui.rect_set)); // Tab stays inside
				ui.key_click = key_click;
				fix_draw(fixing);
			}
			else
				tour_draw();
		}
		ui.release = false;
		ui.press = false;
		ui.key_click = ui.key_step = 0;
	} while(ui.again && ++passes < 3);

	if(ui.focus && !ui.rect_set[ui.focus])
		ui.focus = UI_NONE; // it was on another page
	if(ui.focus && !ui.tour && !g.update_busy)
	{
		RectF r = ui.rects[ui.focus];
		stroke_round(r.X - 4, r.Y - 4, r.Width + 8, r.Height + 8, 14, 2, C_ICE);
	}

	ui.hot_id = UI_NONE;
	for(int i = 1; i < UI_MAX; i++)
		if(ui.rect_set[i] && mouse_in(ui.rects[i].X, ui.rects[i].Y, ui.rects[i].Width, ui.rects[i].Height))
			ui.hot_id = i;
#ifdef PSSTREAM_TEST
	{
		static int frames;
		static double spent, window_start;
		frames++;
		spent += now_ms() - frame_at;
		if(frame_at - window_start > 5000)
		{
			CHIAKI_LOGI(&g.log, "UI frames: %d in 5 s, %.1f ms each, animating=%d", frames, spent / frames, ui.animating);
			frames = 0;
			spent = 0;
			window_start = frame_at;
		}
	}
#endif
	// Fast frames only while something moves, so the audio-only mode stays cheap
	if(ui.animating)
		SetTimer(g.hwnd, 2, 15, NULL);
	else
		KillTimer(g.hwnd, 2);
	ui.in_frame = false;
	InvalidateRect(g.hwnd, NULL, FALSE);

	if(ui.open_device_menu)
	{
		ui.open_device_menu = false;
		for(int i = 0; i < ui.device_count; i++)
			free(ui.devices[i]);
		free(ui.devices);
		ui.devices = NULL;
		devices_load();
		HMENU menu = CreatePopupMenu();
		AppendMenuW(menu, ui.draft.device[0] ? MF_STRING : MF_STRING | MF_CHECKED, 1, tr(L"Windows varsayılanı"));
		for(int i = 0; i < ui.device_count; i++)
		{
			wchar_t name[256];
			MultiByteToWideChar(CP_UTF8, 0, ui.devices[i], -1, name, 256);
			AppendMenuW(menu, strcmp(ui.devices[i], ui.draft.device) == 0 ? MF_STRING | MF_CHECKED : MF_STRING, i + 2, name);
		}
		POINT pt;
		GetCursorPos(&pt);
		int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, g.hwnd, NULL);
		DestroyMenu(menu);
		if(cmd == 1)
			ui.draft.device[0] = 0;
		else if(cmd >= 2)
			snprintf(ui.draft.device, sizeof(ui.draft.device), "%s", ui.devices[cmd - 2]);
		ui_frame();
	}
}

// ---------- window ----------

static void capture_hotkey(int vk)
{
	if(vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN)
		return;
	int *target = ui.capturing == UI_HK_AUDIO ? &ui.draft.hotkey_audio : ui.capturing == UI_HK_VIDEO ? &ui.draft.hotkey_video : ui.capturing == UI_HK_MINI ? &ui.draft.hotkey_mini : &ui.draft.hotkey_mute;
	if(vk == VK_DELETE)
		*target = 0;
	else if(vk != VK_ESCAPE)
	{
		int f = (GetKeyState(VK_CONTROL) < 0 ? HOTKEYF_CONTROL : 0) | (GetKeyState(VK_MENU) < 0 ? HOTKEYF_ALT : 0) | (GetKeyState(VK_SHIFT) < 0 ? HOTKEYF_SHIFT : 0);
		// A bare ordinary key would be taken away from every other program
		if(!(f & (HOTKEYF_CONTROL | HOTKEYF_ALT)) && !(vk >= VK_F1 && vk <= VK_F24))
		{
			set_status(L"Ctrl veya Alt ile birlikte bas, ya da bir F tuşu seç");
			return;
		}
		*target = MAKEWORD(vk, f);
	}
	ui.capturing = 0;
	ui_frame();
}

static bool tray_icon(DWORD action)
{
	NOTIFYICONDATAW data = { 0 };
	data.cbSize = sizeof(data);
	data.hWnd = g.hwnd;
	data.uID = 1;
	data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
	data.uCallbackMessage = WM_APP_TRAY;
	data.hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
	bool on = g.want_audio || g.want_video;
	swprintf(data.szTip, 128, L"Steadcast: %ls", tr(!on ? L"Kapalı" : g.connected ? L"PS5 bağlı" : L"Bağlanıyor"));
	return Shell_NotifyIconW(action, &data) != 0;
}

// Someone with the window tucked away still needs to know the sound is gone, and why. Windows only shows a
// note from an icon next to the clock. A window that was only minimized has none, and up to 1.6.2 its notes
// were lost, so it gets one for a while. A click on it opens the window.
#define TRAY_NOTE_ICON_MS 20000
static void tray_note(const wchar_t *text)
{
	if(!ui.in_tray)
	{
		ui.note_icon = tray_icon(NIM_ADD) || ui.note_icon;
		ui.note_icon_at = GetTickCount();
	}
	NOTIFYICONDATAW data = { 0 };
	data.cbSize = sizeof(data);
	data.hWnd = g.hwnd;
	data.uID = 1;
	data.uFlags = NIF_INFO;
	data.dwInfoFlags = NIIF_NONE | NIIF_NOSOUND;
	wcsncpy(data.szInfo, tr(text), 255);
	wcscpy(data.szInfoTitle, L"Steadcast");
	bool shown = Shell_NotifyIconW(NIM_MODIFY, &data) != 0;
	CHIAKI_LOGI(&g.log, "Tray note: %s", shown ? "shown" : "failed");
}

// What the PC's Wi-Fi carried in all, both ways, since the last window. The stream is only part of
// the download, so a much bigger download or any big upload (a Discord stream, a game update) tells
// that the PC itself is taking the Wi-Fi time the PS5 stream needs.
static void wifi_traffic(char *out, size_t size, DWORD now, double *down_mbps, double *up_mbps)
{
	*down_mbps = *up_mbps = -1;
	MIB_IF_TABLE2 *table = NULL;
	if(GetIfTable2(&table) != NO_ERROR)
		return;
	ULONG64 in = 0, out_bytes = 0;
	bool found = false;
	for(ULONG i = 0; i < table->NumEntries; i++)
	{
		MIB_IF_ROW2 *row = &table->Table[i];
		if(row->Type != IF_TYPE_IEEE80211 || row->OperStatus != IfOperStatusUp || !row->InterfaceAndOperStatusFlags.HardwareInterface)
			continue;
		in += row->InOctets;
		out_bytes += row->OutOctets;
		found = true;
	}
	FreeMibTable(table);
	if(!found)
		return;
	ULONG64 old_in = ui.wifi_in, old_out = ui.wifi_out;
	DWORD elapsed = now - ui.wifi_at;
	ui.wifi_in = in;
	ui.wifi_out = out_bytes;
	ui.wifi_at = now;
	// Only over about one window: the first one has nothing to compare with, and an adapter that
	// reconnected starts counting again
	if(!old_in || elapsed < WEAK_WINDOW_MS / 2 || elapsed > WEAK_WINDOW_MS * 2 || in < old_in || out_bytes < old_out)
		return;
	ULONG64 din = in - old_in, dout = out_bytes - old_out;
	double secs = elapsed / 1000.0;
	*down_mbps = din * 8 / secs / 1e6;
	*up_mbps = dout * 8 / secs / 1e6;
	snprintf(out, size, ", PC Wi-Fi down %.1f Mbps, up %.1f Mbps", *down_mbps, *up_mbps);
}

// Runs from the half-second timer, whether the window is showing or not.
static void connection_watch(void)
{
	bool live = (g.want_audio || g.want_video) && g.connected;
	if(live != ui.was_live)
	{
		ui.was_live = live;
		if(ui.in_tray)
		{
			tray_icon(NIM_MODIFY);
			if(live)
				tray_note(L"PS5'e bağlandı");
			else if(g.want_audio || g.want_video)
				tray_note(L"PS5 bağlantısı koptu, yeniden deneniyor");
		}
		ui.weak = false;
		ui.loop_windows = 0;
		ui.loss_peak = 0;
		ui.weak_lost = g.video_lost_total;
		ui.weak_drops = g.audio_dropouts;
		ui.weak_checked_at = GetTickCount();
		InterlockedExchange(&g.modem_sent, 0);
		InterlockedExchange(&g.modem_lost, 0);
		InterlockedExchange(&g.modem_max_ms, 0);
		InterlockedExchange(&g.ps5_sent, 0);
		InterlockedExchange(&g.ps5_lost, 0);
		InterlockedExchange(&g.ps5_max_ms, 0);
		// A new connection may be at a quality the Wi-Fi can't carry, and has to be able to say so
		// even when the last one warned a minute ago
		if(live)
			ui.weak_shown_at = 0;
	}
	update_auto();
	DWORD now = GetTickCount();
	if(now - ui.pad_checked_at >= PAD_CHECK_MS)
	{
		ui.pad_checked_at = now;
		bool seen = !settings_get().gamepad && pad_plugged_in();
		if(seen && !ui.pad_seen)
		{
			CHIAKI_LOGI(&g.log, "A gamepad is plugged in while the gamepad setting is off, offering to turn it on");
			ui.pad_offer_at = now ? now : 1;
			set_status(L"Gamepad algılandı. PS5'i onunla oynamak için \"Gamepad'i aç\"a bas");
		}
		else if(!seen && ui.pad_offer_at)
		{
			ui.pad_offer_at = 0;
			ui_frame();
		}
		ui.pad_seen = seen;
	}
	if(ui.pad_offer_at && now - ui.pad_offer_at >= PAD_OFFER_MS)
	{
		ui.pad_offer_at = 0;
		ui_frame();
	}
	if(!live)
		return;
	// Sampled here too, since in audio only there are no video stats to carry it
	double loss = g.session.stream_connection.congestion_control.packet_loss;
	if(loss > ui.loss_peak)
		ui.loss_peak = loss;
	if(now - ui.weak_checked_at < WEAK_WINDOW_MS)
		return;
	char traffic[64] = "";
	double down_mbps, up_mbps;
	wifi_traffic(traffic, sizeof(traffic), now, &down_mbps, &up_mbps);
	// What the stream itself brings, so the rest is the PC's own downloads. With video off the PS5 still
	// sends the small picture that isn't shown.
	double stream_mbps = g.want_video ? (g.sess_mbps_n ? g.sess_mbps_sum / g.sess_mbps_n : 0.0) : settings_get().ao_kbps / 1000.0 + 0.5;
#ifdef PSSTREAM_TEST
	// No real Wi-Fi traffic to count in a test, so it says how much the PC downloads
	char fake_download[16];
	if(GetEnvironmentVariableA("PSSTREAM_TEST_PC_DOWNLOAD", fake_download, sizeof(fake_download)))
		down_mbps = atof(fake_download);
	if(GetEnvironmentVariableA("PSSTREAM_TEST_PC_UPLOAD", fake_download, sizeof(fake_download)))
		up_mbps = atof(fake_download);
#endif
	double pc_download = down_mbps - stream_mbps;
	int lost = g.video_lost_total - ui.weak_lost, drops = g.audio_dropouts - ui.weak_drops;
	LONG gap = InterlockedExchange(&g.audio_gap_max, 0), drained = InterlockedExchange(&g.audio_drained, 0);
	LONG presses = InterlockedExchange(&g.pad_presses, 0);
	LONG signal = g.wifi_signal, channel = g.wifi_channel;
	char wifi[48] = "";
	if(signal >= 0)
		snprintf(wifi, sizeof(wifi), ", Wi-Fi signal %ld%% on channel %ld", (long)signal, (long)channel);
	char caught_up[48] = "";
	if(drained)
		snprintf(caught_up, sizeof(caught_up), ", sound caught up by %ld ms", (long)drained * 10);
	LONG evened = InterlockedExchange(&g.audio_evened, 0);
	char level[56] = "";
	if(evened)
		snprintf(level, sizeof(level), ", sound sped up or slowed by %ld ms", (long)evened);
	char pad[32] = "";
	if(presses)
		snprintf(pad, sizeof(pad), ", %ld gamepad presses", (long)presses);
	LONG modem_sent = InterlockedExchange(&g.modem_sent, 0), modem_lost = InterlockedExchange(&g.modem_lost, 0);
	LONG modem_max = InterlockedExchange(&g.modem_max_ms, 0);
	if(gap > g.sess_gap_max)
		g.sess_gap_max = gap;
	g.sess_modem_sent += modem_sent;
	g.sess_modem_lost += modem_lost;
	bool modem_known = modem_sent >= 10 && g.modem_answers > 0;
	bool pc_leg_ok = modem_known && modem_lost <= MODEM_OK_LOST && modem_max <= MODEM_OK_MS;
	char modem[64] = "";
	if(modem_known)
		snprintf(modem, sizeof(modem), ", modem ping lost %ld of %ld, slowest %ld ms", (long)modem_lost, (long)modem_sent, (long)modem_max);
	LONG ps5_sent = InterlockedExchange(&g.ps5_sent, 0), ps5_lost = InterlockedExchange(&g.ps5_lost, 0), ps5_max = InterlockedExchange(&g.ps5_max_ms, 0);
	char ps5[64] = "";
	if(ps5_sent >= 10 && g.ps5_answers > 0)
		snprintf(ps5, sizeof(ps5), ", PS5 ping lost %ld of %ld, slowest %ld ms", (long)ps5_lost, (long)ps5_sent, (long)ps5_max);
	// The longest wait between sounds tells Wi-Fi bursts apart from a PC that was too busy, and the
	// signal tells a fading link apart from a crowded one
	if(lost || drops || ui.loss_peak > 0 || presses)
		CHIAKI_LOGI(&g.log, "Connection in the last %d s: %d lost frames, %d audio dropouts, packet loss peak %.0f%%, longest sound gap %ld ms%s%s%s%s%s%s%s%s",
				WEAK_WINDOW_MS / 1000, lost, drops, ui.loss_peak * 100, (long)gap, caught_up, level, pad, wifi, modem, ps5, traffic, IsWindowVisible(g.hwnd) && !IsIconic(g.hwnd) ? "" : ", window hidden");
	// A new session starts its counts at 0
	unsigned gaps_all = g.session.stream_connection.frame_gaps, gaps3_all = g.session.stream_connection.frame_gaps3;
	if(gaps_all < ui.loop_gaps_seen || gaps3_all < ui.loop_gaps3_seen)
		ui.loop_gaps_seen = ui.loop_gaps3_seen = 0;
	unsigned gaps = gaps_all - ui.loop_gaps_seen, gaps3 = gaps3_all - ui.loop_gaps3_seen;
	ui.loop_gaps_seen = gaps_all;
	ui.loop_gaps3_seen = gaps3_all;
	Settings loop_settings = settings_get();
	bool loop_now = g.want_video && gaps3 >= LOOP_GAPS3 && gaps3 * 2 >= gaps && loop_settings.kbps < LOOP_RAISE_BELOW_KBPS
		&& preset_at(PRESET_DEFAULT)->kbps > loop_settings.kbps;
	if(gaps3 >= LOOP_GAPS3)
	{
		// Most gaps being exactly 3 is the loop, not Wi-Fi loss, and the PS5 skips those frames itself: none
		// of the packets were lost on 2026-12-05. Restarting the app ended it, so ask for the fresh picture
		// a new connection starts with. The stream's own thread sends it.
		bool fresh = g.want_video && gaps3 * 2 >= gaps;
		CHIAKI_LOGI(&g.log, "Frame loss loop: 3 frames missing %u times of %u in the last %d s at %d kbps%s", gaps3, gaps,
				WEAK_WINDOW_MS / 1000, loop_settings.kbps, fresh ? ", asking the PS5 for a fresh picture" : "");
		if(fresh)
			g.session.stream_connection.idr_wanted = 1;
		ui.loop_windows = fresh ? ui.loop_windows + 1 : 0;
		if(ui.loop_windows >= LOOP_RESTART_WINDOWS && (!ui.loop_restart_at || now - ui.loop_restart_at >= LOOP_RESTART_REST_MS))
		{
			CHIAKI_LOGI(&g.log, "Frame loss loop for %d s although fresh pictures were asked for, connecting again",
					ui.loop_windows * WEAK_WINDOW_MS / 1000);
			ui.loop_windows = 0;
			ui.loop_restart_at = now ? now : 1;
			InterlockedExchange(&g.restart_wanted, 1);
			SetEvent(g.wake);
		}
	}
	else
		ui.loop_windows = 0;
	ui.loss_peak = 0;
	ui.weak_lost = g.video_lost_total;
	ui.weak_drops = g.audio_dropouts;
	ui.weak_checked_at = now;
	bool was_weak = ui.weak;
	ui.weak = false;
	bool weak_now = lost >= WEAK_LOST_FRAMES || drops >= WEAK_DROPOUTS;
	ui.weak_streak = weak_now ? ui.weak_streak + 1 : 0;
	// Two minutes of it is no passing burst. The 2.4 GHz modems this is for slow down after hours and a
	// restart brings them back, while a lower quality didn't; the user saw exactly that.
	bool long_bad = ui.weak_streak == WEAK_STREAK_MODEM;
	if(weak_now && (long_bad || !ui.weak_shown_at || now - ui.weak_shown_at > WEAK_REPEAT_MS))
	{
		// 3 breaks in the sound with next to no frame lost said "the video is stuttering" on 2026-12-23
		bool picture = g.want_video && lost >= WEAK_LOST_FRAMES;
		// Gameplay sends next to nothing, so this is a Discord stream or an upload sharing the Wi-Fi
		bool pc_sends = up_mbps >= PC_UPLOAD_BUSY_MBPS;
		bool pc_busy = modem_known && !pc_leg_ok && pc_download >= PC_DOWNLOAD_BUSY_MBPS;
		CHIAKI_LOGI(&g.log, "Weak connection warning shown%s%s%s", long_bad ? ", 2 minutes in a row" : "",
				!modem_known ? "" : pc_leg_ok ? ", PC to modem fine" : ", PC to modem weak too", pc_busy ? ", the PC is downloading" : pc_sends ? ", the PC is sending" : "");
		ui.weak = true;
		ui.weak_shown_at = now;
		ui.loop = loop_now;
		// Channels 1 to 14 are 2.4 GHz, where neighbours and microwaves cause most of the loss
		bool slow_band = g.wifi_channel >= 1 && g.wifi_channel <= 14;
		Settings now_settings = settings_get();
		// The video is often full screen with this window away in the tray
		if(!long_bad && !loop_now && picture && (!IsWindowVisible(g.hwnd) || IsIconic(g.hwnd)))
			tray_note(L"Görüntü takılıyor. Kaliteyi düşürmek için Steadcast'i aç");
		LONG moved_at = g.wifi_moved_at;
		if(long_bad)
		{
			if(g.want_video && (!IsWindowVisible(g.hwnd) || IsIconic(g.hwnd)))
				tray_note(L"Bağlantı 2 dakikadır kötü. Modemi kapatıp açmak genelde düzeltir");
			set_status(pc_leg_ok ? L"Bağlantı 2 dakikadır kötü. Bilgisayarın Wi-Fi'ı sağlam, sorun PS5 ile modem arasında. Modemi kapatıp açmak genelde düzeltir"
					: L"Bağlantı 2 dakikadır kötü. Modemi kapatıp açmak genelde düzeltir");
		}
		else if(pc_busy)
		{
			wchar_t text[256];
			swprintf(text, 256, tr(picture ? L"Görüntü takılıyor: bu bilgisayar şu an internetten bir şey indiriyor (%.0f Mbps) ve Wi-Fi'ı oyunla paylaşıyor. İndirmeyi veya güncellemeyi durdurmak düzeltir"
					: L"Ses kesiliyor: bu bilgisayar şu an internetten bir şey indiriyor (%.0f Mbps) ve Wi-Fi'ı oyunla paylaşıyor. İndirmeyi veya güncellemeyi durdurmak düzeltir"), pc_download);
			set_status(text);
			if(!IsWindowVisible(g.hwnd) || IsIconic(g.hwnd))
				tray_note(L"Bilgisayar internetten bir şey indiriyor, oyun takılıyor");
		}
		else if(loop_now)
		{
			if(!IsWindowVisible(g.hwnd) || IsIconic(g.hwnd))
				tray_note(L"Görüntü kare kaybediyor. Kaliteyi yükseltmek için Steadcast'i aç");
			set_status(L"Görüntü takılıyor: bu kalite PS5'e kayıp kareyi onaracak yer bırakmıyor. \"Kaliteyi yükselt\" daha akıcı yapar");
		}
		else if(pc_sends)
		{
			wchar_t text[256];
			swprintf(text, 256, tr(picture ? L"Görüntü takılıyor. Bu bilgisayar aynı anda internete %.0f Mbps gönderiyor (Discord yayını gibi). Onun kalitesini düşürmek yardımcı olabilir"
					: L"Ses kesiliyor. Bu bilgisayar aynı anda internete %.0f Mbps gönderiyor (Discord yayını gibi). Onun kalitesini düşürmek yardımcı olabilir"), up_mbps);
			set_status(text);
		}
		else if(pc_leg_ok && picture && preset_lower(&now_settings) >= 0)
			set_status(L"Görüntü takılıyor. Bilgisayarın Wi-Fi'ı sağlam, sorun PS5 ile modem arasında. \"Kaliteyi düşür\" yardımcı olur");
		else if(pc_leg_ok)
			set_status(picture ? L"Görüntü takılıyor. Bilgisayarın Wi-Fi'ı sağlam, sorun PS5 ile modem arasında. PS5'i modeme yaklaştırmak iyi gelir"
					: L"Ses kesiliyor. Bilgisayarın Wi-Fi'ı sağlam, sorun PS5 ile modem arasında. PS5'i modeme yaklaştırmak iyi gelir");
		else if(moved_at && GetTickCount() - (DWORD)moved_at < WIFI_MOVED_RECENT_MS)
		{
			// Neither distance nor band helps here: the router cut everyone off to change channel
			set_status(slow_band ? L"Modem Wi-Fi kanalını değiştirdi, bu an tüm cihazlarda internet kesilir. Modem ayarından kanalı 1, 6 veya 11'e sabitle"
					: L"Modem Wi-Fi kanalını değiştirdi, bu an tüm cihazlarda internet kesilir. Modem ayarından kanalı sabitle");
		}
		else if(signal >= 0 && signal < WEAK_SIGNAL)
		{
			// A fading signal is fixed by distance, whatever the band
			wchar_t text[256];
			swprintf(text, 256, tr(picture ? L"Görüntü takılıyor. Wi-Fi sinyali zayıf (%%%ld); bilgisayarı modeme yaklaştırmak çok iyi gelir"
					: L"Ses kesiliyor. Wi-Fi sinyali zayıf (%%%ld); bilgisayarı modeme yaklaştırmak çok iyi gelir"), (long)signal);
			set_status(text);
		}
		else if(picture && preset_lower(&now_settings) >= 0)
			// What helps right away on any Wi-Fi, and the button for it is next to this text
			set_status(L"Görüntü takılıyor. Wi-Fi bu kaliteyi taşıyamıyor; \"Kaliteyi düşür\" görüntüyü akıcı yapar");
		else if(picture)
			set_status(L"Bağlantı zayıf, görüntü kare kaybediyor");
		else
			set_status(L"Wi-Fi zayıf, ses kesiliyor. Modeme yaklaşmak iyi gelir");
	}
	if(was_weak != ui.weak)
		ui_frame();
}

static void note_icon_remove(void)
{
	if(ui.note_icon && !ui.in_tray)
		tray_icon(NIM_DELETE);
	ui.note_icon = false;
}

static void tray_enter(void)
{
	note_icon_remove();
	ui.in_tray = tray_icon(NIM_ADD);
	if(ui.in_tray)
		ShowWindow(g.hwnd, SW_HIDE);
	CHIAKI_LOGI(&g.log, "Tray icon: %s", ui.in_tray ? "on" : "failed");
}

static void tray_leave(void)
{
	note_icon_remove();
	if(ui.in_tray)
		tray_icon(NIM_DELETE);
	ui.in_tray = false;
	ShowWindow(g.hwnd, SW_RESTORE);
	SetForegroundWindow(g.hwnd);
	ui_frame();
}

static void tray_menu(void)
{
	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING, 1, tr(L"Pencereyi göster"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING | (g.want_audio ? MF_CHECKED : 0), 2, tr(L"Ses"));
	AppendMenuW(menu, MF_STRING | (g.want_video ? MF_CHECKED : 0), 3, tr(L"Görüntü"));
	AppendMenuW(menu, MF_STRING | (g.want_video && g.mini ? MF_CHECKED : 0), 6, tr(L"Mini pencere"));
	AppendMenuW(menu, MF_STRING | (g.muted ? MF_CHECKED : 0), 5, tr(L"Sesi kıs"));
	// The same choices as the row on the Play page, for someone who keeps the window in the tray
	HMENU quality = CreatePopupMenu();
	Settings s = settings_get();
	int current = g.want_audio && !g.want_video ? -1 : preset_match(&s);
	AppendMenuW(quality, MF_STRING | (current < 0 ? MF_CHECKED : 0), 10, tr(L"Sadece ses"));
	AppendMenuW(quality, MF_SEPARATOR, 0, NULL);
	for(int i = 0; i < PRESET_COUNT; i++)
		AppendMenuW(quality, MF_STRING | (current == i ? MF_CHECKED : 0), 11 + i, tr(preset_names[i]));
	AppendMenuW(menu, MF_POPUP, (UINT_PTR)quality, tr(L"Kalite"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING, 4, tr(L"Çıkış"));
	POINT pt;
	GetCursorPos(&pt);
	SetForegroundWindow(g.hwnd);
	int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, g.hwnd, NULL);
	DestroyMenu(menu);
	if(cmd == 1)
		tray_leave();
	else if(cmd == 2 || cmd == 3)
		toggle(cmd == 2 ? UI_AUDIO : UI_VIDEO);
	else if(cmd == 5)
		mute_toggle();
	else if(cmd == 6)
		mini_toggle();
	else if(cmd == 10)
		audio_only_select();
	else if(cmd >= 11 && cmd < 11 + PRESET_COUNT)
		preset_select(cmd - 11);
	else if(cmd == 4)
		DestroyWindow(g.hwnd);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	if(ui.taskbar_created && msg == ui.taskbar_created && ui.in_tray)
		tray_icon(NIM_ADD); // Explorer restarted and forgot the icon
	switch(msg)
	{
		case WM_POWERBROADCAST:
			// Back from sleep: whatever was being waited for may be there now
			if(wp == PBT_APMRESUMEAUTOMATIC)
			{
				g.network_changed = 1;
				SetEvent(g.wake);
			}
			return TRUE;
		case WM_ENDSESSION:
			// Windows is closing and WM_DESTROY never comes. Without a goodbye the PS5 holds on to the
			// connection for a while and turns the next one away.
			if(wp)
			{
				g.want_audio = g.want_video = 0;
				SetEvent(g.wake);
				for(int i = 0; i < 60 && g.connected; i++)
					Sleep(50);
			}
			return 0;
		case WM_SIZE:
			if(wp == SIZE_MINIMIZED && settings_get().tray && !ui.in_tray)
				tray_enter();
			break;
		case WM_APP_TRAY:
			if(lp == WM_LBUTTONUP)
				tray_leave();
			else if(lp == WM_RBUTTONUP)
				tray_menu();
			return 0;
		case WM_TIMER:
			if(wp == TIMER_UPDATE_RECHECK)
			{
#ifndef PSSTREAM_TEST
				if(!g.update_ready)
					CloseHandle(CreateThread(NULL, 0, update_check_main, NULL, 0, NULL));
#endif
				return 0;
			}
			if(wp == 1)
			{
				connection_watch();
				if(ui.note_icon && GetTickCount() - ui.note_icon_at >= TRAY_NOTE_ICON_MS)
					note_icon_remove();
				if((ui.graph_odd = !ui.graph_odd))
					graph_sample();
				// Automatic quality picked another preset when the connection ended
				if(InterlockedExchange(&g.settings_moved, 0))
				{
					ui.draft = settings_get();
					ui_frame();
				}
			}
			if(wp == 2)
			{
				ui_frame();
				return 0;
			}
			if(wp == TIMER_REGIST_RETRY)
			{
				KillTimer(hwnd, TIMER_REGIST_RETRY);
				g.pairing = false;
				pair_start();
				ui_frame();
				return 0;
			}
			// The blinking dot and the live numbers. Nothing else changes by itself, so an open
			// window costs no CPU while connected with the details hidden.
			if(IsWindowVisible(hwnd) && !IsIconic(hwnd) && ui.page == PAGE_PLAY && (g.want_audio || g.want_video) && (!g.connected || (ui.details && ++ui.timer_ticks % 2 == 0)))
				ui_frame();
			return 0;
		case WM_SETCURSOR:
			if((HWND)wp == hwnd && LOWORD(lp) == HTCLIENT && ui.hot_id != UI_NONE)
			{
				SetCursor(LoadCursorW(NULL, IDC_HAND));
				return TRUE;
			}
			break;
		case WM_APP_HOST_CHANGED:
		{
			char host[256];
			host_get(host, sizeof(host));
			SetDlgItemTextA(hwnd, ID_HOST, host);
			config_set("host", host);
			ui_frame();
			return 0;
		}
		case WM_COMMAND:
			if(HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)
				ui_frame();
			if(LOWORD(wp) == ID_PIN && HIWORD(wp) == EN_CHANGE && GetWindowTextLengthW(ui.edits[2]) == 8 && !g.pairing)
			{
				pair_start();
				ui_frame();
			}
			if(LOWORD(wp) == ID_HOST && HIWORD(wp) == EN_CHANGE)
			{
				char host[256];
				get_text(ID_HOST, host, sizeof(host));
				config_set("host", host);
			}
			if(LOWORD(wp) == ID_ACCOUNT && HIWORD(wp) == EN_CHANGE)
			{
				get_text(ID_ACCOUNT, pasted_redirect, sizeof(pasted_redirect));
				if(!strstr(pasted_redirect, "code="))
					config_set("account", pasted_redirect);
				else if(!ui.logging_in)
				{
					ui.logging_in = true;
					set_status(L"Hesap bilgisi alınıyor...");
					CloseHandle(CreateThread(NULL, 0, redirect_exchange_main, NULL, 0, NULL));
				}
			}
			return 0;
		case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC dc = BeginPaint(hwnd, &ps);
			BitBlt(dc, 0, 0, S(UI_W), S(UI_H), ui.back_dc, 0, 0, SRCCOPY);
			EndPaint(hwnd, &ps);
			return 0;
		}
		case WM_ERASEBKGND:
			return 1;
		case WM_MOUSEMOVE:
		{
			ui.mx = (float)(short)LOWORD(lp);
			ui.my = (float)(short)HIWORD(lp);
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd, 0 };
			TrackMouseEvent(&track);
			int hot = UI_NONE;
			for(int i = 1; i < UI_MAX; i++)
				if(ui.rect_set[i] && mouse_in(ui.rects[i].X, ui.rects[i].Y, ui.rects[i].Width, ui.rects[i].Height))
					hot = i;
			// Settings tips follow the mouse between rows, so that page always redraws
			static DWORD last_tip_frame;
			bool tip_due = ui.page == PAGE_SETTINGS && GetTickCount() - last_tip_frame >= 33;
			if(tip_due)
				last_tip_frame = GetTickCount();
			if(hot != ui.hot_id || ui.active || tip_due)
				ui_frame();
			return 0;
		}
		case WM_MOUSELEAVE:
			if(ui.active)
				return 0;
			ui.mx = ui.my = -1;
			ui_frame();
			return 0;
		case WM_LBUTTONDOWN:
			ui.mx = (float)(short)LOWORD(lp);
			ui.my = (float)(short)HIWORD(lp);
			ui.press = true;
			ui.focus = UI_NONE;
			ui.capturing = 0;
			SetFocus(hwnd);
			SetCapture(hwnd);
			ui_frame();
			return 0;
		case WM_LBUTTONUP:
			if(ui.volume_unsaved)
			{
				ui.volume_unsaved = false;
				config_set_int("volume", settings_get().volume);
			}
			ui.mx = (float)(short)LOWORD(lp);
			ui.my = (float)(short)HIWORD(lp);
			ReleaseCapture();
			ui.released_id = ui.active;
			ui.active = 0;
			ui.release = true;
			ui_frame();
			return 0;
		case WM_KEYDOWN:
		case WM_SYSKEYDOWN:
			if(ui.capturing)
			{
				capture_hotkey((int)wp);
				return 0;
			}
			if(g.update_busy || (msg == WM_KEYDOWN && (tour_key((int)wp) || focus_key((int)wp))))
				return 0;
			break;
		case WM_CTLCOLOREDIT:
			SetTextColor((HDC)wp, RGB(255, 255, 255));
			SetBkColor((HDC)wp, C_FIELD_RGB);
			return (LRESULT)ui.field_brush;
		case WM_HOTKEY:
			if(wp == HOTKEY_MUTE)
				mute_toggle();
			else if(wp == HOTKEY_MINI)
				mini_toggle();
			else
				toggle(wp == HOTKEY_AUDIO ? UI_AUDIO : UI_VIDEO);
			ui_frame();
			return 0;
		case WM_APP_STATUS:
			ui_frame();
			return 0;
		case WM_APP_VIDEO_CLOSED:
			// Turns video off without changing how the app opens next time: people close the video
			// window on their way out, and the next launch then started with sound only
			if(g.want_video)
			{
				g.want_video = 0;
				SetEvent(g.wake);
			}
			ui_frame();
			return 0;
		case WM_APP_ALL_OFF:
			g.want_audio = 0;
			g.want_video = 0;
			SetEvent(g.wake);
			ui_frame();
			return 0;
		case WM_APP_PAIRED:
			pair_finished();
			ui.repairing = !g.regist_ok && ui.repairing;
			ui_frame();
			return 0;
		case WM_APP_LOGIN:
			ui.logging_in = false;
			if(wp == 1)
			{
				SetDlgItemTextA(hwnd, ID_ACCOUNT, login_account_id);
				// The browser has focus after signing in, and the code goes in here next
				if(ui.in_tray)
					tray_leave();
				SetForegroundWindow(hwnd);
				ui.repairing = true;
				ui.again = true;
				ShowWindow(ui.edits[2], SW_SHOW);
				SetFocus(ui.edits[2]);
				set_status(L"Hesap bağlandı. Şimdi PS5'teki 8 haneli kodu yaz");
				if(GetWindowTextLengthW(ui.edits[2]) == 8 && !g.pairing)
					pair_start();
			}
			else if(wp == 3)
				set_status(L"Giriş iptal edildi veya süresi doldu");
			else
				set_status(L"Sony'den hesap bilgisi alınamadı, tekrar dene");
			ui_frame();
			return 0;
#ifdef PSSTREAM_TEST
		case WM_APP_TEST_SHOT:
		{
			ui_frame();
			// GDI+ cannot read a bitmap that is selected into a DC
			HDC copy_dc = CreateCompatibleDC(ui.back_dc);
			HBITMAP copy = CreateCompatibleBitmap(ui.back_dc, S(UI_W), S(UI_H));
			HGDIOBJ old = SelectObject(copy_dc, copy);
			BitBlt(copy_dc, 0, 0, S(UI_W), S(UI_H), ui.back_dc, 0, 0, SRCCOPY);
			SelectObject(copy_dc, old);
			DeleteDC(copy_dc);
			GpBitmap *bmp;
			GdipCreateBitmapFromHBITMAP(copy, NULL, &bmp);
			static const CLSID png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
			GdipSaveImageToFile(bmp, (const wchar_t *)lp, &png, NULL);
			GdipDisposeImage((GpImage *)bmp);
			DeleteObject(copy);
			SetEvent((HANDLE)wp);
			return 0;
		}
#endif
		case WM_DESTROY:
		{
			WINDOWPLACEMENT place = { .length = sizeof(place) };
			if(GetWindowPlacement(hwnd, &place))
			{
				config_set_int("win_x", place.rcNormalPosition.left);
				config_set_int("win_y", place.rcNormalPosition.top);
			}
			note_icon_remove();
			if(ui.in_tray)
				tray_icon(NIM_DELETE);
			PostQuitMessage(0);
			return 0;
		}
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND add_edit(int id, const wchar_t *value, DWORD style, float x, float y, float w)
{
	HFONT font = CreateFontW(-S(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
	HWND e = CreateWindowExW(0, L"EDIT", value, WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL | style, S((int)x), S((int)y), S((int)w), S(24),
			g.hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
	SendMessageW(e, WM_SETFONT, (WPARAM)font, TRUE);
	return e;
}

static GpFont *font_make(const wchar_t *family, float size)
{
	GpFontFamily *f;
	GpFont *font;
	if(GdipCreateFontFamilyFromName(family, NULL, &f) != Ok)
		GdipGetGenericFontFamilySansSerif(&f);
	GdipCreateFont(f, F(size), FontStyleRegular, UnitPixel, &font);
	return font;
}

static HBITMAP surface_create(HDC dc, GpGraphics **gx)
{
	BITMAPINFO info = { 0 };
	info.bmiHeader.biSize = sizeof(info.bmiHeader);
	info.bmiHeader.biWidth = S(UI_W);
	info.bmiHeader.biHeight = -S(UI_H);
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	info.bmiHeader.biCompression = BI_RGB;
	void *bits;
	HBITMAP bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
	SelectObject(dc, bmp);
	GpBitmap *image;
	GdipCreateBitmapFromScan0(S(UI_W), S(UI_H), S(UI_W) * 4, PixelFormat32bppPARGB, bits, &image);
	GdipGetImageGraphicsContext((GpImage *)image, gx);
	GdipSetSmoothingMode(*gx, SmoothingModeAntiAlias);
	return bmp;
}

static void ui_create(HINSTANCE inst)
{
	ULONG_PTR gdiplus_token;
	GdiplusStartupInput startup = { 1, NULL, FALSE, FALSE };
	GdiplusStartup(&gdiplus_token, &startup, NULL);

	ui.logo = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, S(44), S(44), LR_DEFAULTCOLOR);
	ui.taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
	ui.small = font_make(L"Segoe UI", 12);
	ui.body = font_make(L"Segoe UI", 14);
	ui.semi = font_make(L"Segoe UI Semibold", 14);
	ui.title = font_make(L"Segoe UI Semibold", 18);
	ui.big = font_make(L"Segoe UI Semibold", 28);
	ui.icon = font_make(L"Segoe MDL2 Assets", 18);
	ui.icon_big = font_make(L"Segoe MDL2 Assets", 30);
	ui.icon_large = font_make(L"Segoe MDL2 Assets", 64);
	ui.icon_huge = font_make(L"Segoe MDL2 Assets", 120);
	ui.slider_fill = C_ACCENT;
	GdipCreateStringFormat(0, LANG_NEUTRAL, &ui.fmt);
	ui.field_brush = CreateSolidBrush(C_FIELD_RGB);

	WNDCLASSW wc = { 0 };
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
	wc.lpszClassName = WINDOW_CLASS;
	RegisterClassW(&wc);

	DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
	RECT rect = { 0, 0, S(UI_W), S(UI_H) };
	AdjustWindowRect(&rect, style, FALSE);
	g.hwnd = CreateWindowW(wc.lpszClassName, L"Steadcast", style, CW_USEDEFAULT, CW_USEDEFAULT,
			rect.right - rect.left, rect.bottom - rect.top, NULL, NULL, inst, NULL);
	BOOL dark = TRUE;
	DwmSetWindowAttribute(g.hwnd, 20, &dark, sizeof(dark));
	// Windows 11 colours the title bar to match the top of the window; older versions skip this
	COLORREF caption = C_NAVY_TOP, caption_text = RGB(255, 255, 255);
	DwmSetWindowAttribute(g.hwnd, 35, &caption, sizeof(caption));
	DwmSetWindowAttribute(g.hwnd, 36, &caption_text, sizeof(caption_text));
	POINT saved = { config_int("win_x", 99999, -32768, 32767), config_int("win_y", 99999, -32768, 32767) };
	POINT corner = { saved.x + 40, saved.y + 40 };
	if(saved.x != 99999 && saved.y != 99999 && MonitorFromPoint(corner, MONITOR_DEFAULTTONULL))
		SetWindowPos(g.hwnd, NULL, saved.x, saved.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

	// GDI+ blends in plain memory many times faster than on a bitmap owned by the display driver
	HDC screen = GetDC(g.hwnd);
	ui.back_dc = CreateCompatibleDC(screen);
	ui.bg_dc = CreateCompatibleDC(screen);
	ReleaseDC(g.hwnd, screen);
	GpGraphics *bg;
	ui.back_bmp = surface_create(ui.back_dc, &ui.gx);
	surface_create(ui.bg_dc, &bg);
	background_paint(bg);
	GdipDeleteGraphics(bg);

	GdipSetTextRenderingHint(ui.gx, TextRenderingHintAntiAliasGridFit);

	wchar_t host_w[256];
	MultiByteToWideChar(CP_UTF8, 0, g.host, -1, host_w, 256);
	float w = (UI_W - 48 - 32) / 3.0f, field_y = 78 + 382;
	ui.edits[0] = add_edit(ID_HOST, host_w, 0, 24 + 32, field_y, w - 64);
	wchar_t account_w[128] = L"";
	char account[128];
	config_get("account", account, sizeof(account));
	MultiByteToWideChar(CP_UTF8, 0, account, -1, account_w, 128);
	ui.edits[1] = add_edit(ID_ACCOUNT, account_w, 0, 24 + w + 16 + 32, field_y, w - 64);
	ui.edits[2] = add_edit(ID_PIN, L"", ES_NUMBER, 24 + 2 * (w + 16) + 32, field_y, w - 64);

	edit_cues();
	devices_load();
	ui.advanced = config_int("advanced", 1, 0, 1) != 0; // the view last used, all settings at first
	ui.details = config_int("details", 0, 0, 1) != 0;
	ui.draft = g.settings;
	ui.mx = ui.my = -1;
	SetTimer(g.hwnd, 1, 500, NULL);
	SetTimer(g.hwnd, TIMER_UPDATE_RECHECK, UPDATE_RECHECK_MS, NULL);
}

#ifdef PSSTREAM_TEST
static void test_shot(const wchar_t *dir, const wchar_t *name)
{
	wchar_t path[MAX_PATH];
	swprintf(path, MAX_PATH, L"%ls\\%ls.png", dir, name);
	HANDLE done = CreateEventW(NULL, FALSE, FALSE, NULL);
	PostMessageW(g.hwnd, WM_APP_TEST_SHOT, (WPARAM)done, (LPARAM)path);
	WaitForSingleObject(done, 5000);
	CloseHandle(done);
}

static void test_log_status(const char *step)
{
	wchar_t status[256];
	EnterCriticalSection(&g.lock);
	wcscpy(status, g.status);
	LeaveCriticalSection(&g.lock);
	char utf8[512];
	WideCharToMultiByte(CP_UTF8, 0, status, -1, utf8, sizeof(utf8), NULL, NULL);
	CHIAKI_LOGI(&g.log, "[%s] audio=%ld video=%ld connected=%ld video_thread=%d status=%s", step, (long)g.want_audio, (long)g.want_video, (long)g.connected, g.video_thread != NULL, utf8);
}

// Clicks by posting real mouse messages to the widget's last drawn position.
static void test_click(int id)
{
	RectF r = ui.rects[id];
	LPARAM pos = MAKELPARAM(S((int)(r.X + r.Width / 2)), S((int)(r.Y + r.Height / 2)));
	PostMessageW(g.hwnd, WM_MOUSEMOVE, 0, pos);
	PostMessageW(g.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, pos);
	PostMessageW(g.hwnd, WM_LBUTTONUP, 0, pos);
	Sleep(150);
}

static void test_key(int vk)
{
	PostMessageW(g.hwnd, WM_KEYDOWN, vk, 0);
	Sleep(40);
}

// Presses Tab until the widget has the focus, as someone without a mouse would
static bool test_tab_to(int id)
{
	for(int i = 0; i < 50 && ui.focus != id; i++)
		test_key(VK_TAB);
	return ui.focus == id;
}

static void test_keyboard(const wchar_t *dir)
{
	int volume = settings_get().volume;
	bool found = test_tab_to(UI_QUICK_VOLUME);
	test_key(VK_RIGHT);
	CHIAKI_LOGI(&g.log, "[keyboard] volume slider %s", found && settings_get().volume > volume ? "right" : "WRONG");
	test_shot(dir, L"keyboard");
	test_key(VK_LEFT);
	CHIAKI_LOGI(&g.log, "[keyboard] volume back %s", settings_get().volume == volume ? "right" : "WRONG");
	found = test_tab_to(UI_AUDIO);
	test_key(VK_SPACE);
	bool on = g.want_audio;
	test_key(VK_SPACE);
	CHIAKI_LOGI(&g.log, "[keyboard] sound on and off %s", found && on && !g.want_audio ? "right" : "WRONG");
	found = test_tab_to(UI_NAV0 + PAGE_PAIR);
	test_key(VK_RETURN);
	bool there = ui.page == PAGE_PAIR;
	found = found && test_tab_to(UI_NAV0 + PAGE_PLAY);
	test_key(VK_RETURN);
	CHIAKI_LOGI(&g.log, "[keyboard] pages %s", found && there && ui.page == PAGE_PLAY ? "right" : "WRONG");
	test_key(VK_ESCAPE);
	Sleep(300);
}

static DWORD WINAPI ui_test_main(void *arg)
{
	const wchar_t *dir = arg;
	Sleep(300);
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_UPDATE_SCREEN", NULL, 0))
	{
		snprintf(g.update_tag, sizeof(g.update_tag), "v0.1.24");
		g.update_percent = 42;
		g.update_busy = 1;
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
		Sleep(400);
		test_shot(dir, L"update_42");
		test_click(UI_AUDIO);
		CHIAKI_LOGI(&g.log, "[update screen] click under it turned audio %s", g.want_audio ? "on (wrong)" : "off");
		g.update_percent = 100;
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
		Sleep(400);
		test_shot(dir, L"update_100");
		g.update_busy = 0;
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
		Sleep(400);
		test_shot(dir, L"update_gone");
		PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
		return 0;
	}
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_TOUR", NULL, 0))
	{
		ui.tour = 1;
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
		Sleep(400);
		for(int step = 0; step < TOUR_STEPS; step++)
		{
			wchar_t name[32];
			swprintf(name, 32, L"tour_%d", step);
			test_shot(dir, name);
			CHIAKI_LOGI(&g.log, "[tour] step %d shown, page %d", ui.tour - 1, ui.page);
			test_click(step == 2 ? UI_TOUR_BACK : UI_TOUR_NEXT);
			if(step == 2)
			{
				CHIAKI_LOGI(&g.log, "[tour] back to step %d", ui.tour - 1);
				test_click(UI_TOUR_NEXT);
				test_click(UI_TOUR_NEXT);
			}
			Sleep(250);
		}
		CHIAKI_LOGI(&g.log, "[tour] after the last step: tour=%d page=%d seen=%d", ui.tour, ui.page, config_int("tour_seen", 0, 0, 1000));
		ui.tour = 1;
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
		Sleep(300);
		PostMessageW(g.hwnd, WM_KEYDOWN, VK_RIGHT, 0);
		Sleep(300);
		CHIAKI_LOGI(&g.log, "[tour] right arrow moved to step %d", ui.tour - 1);
		PostMessageW(g.hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
		Sleep(300);
		CHIAKI_LOGI(&g.log, "[tour] escape closed it: tour=%d", ui.tour);
		PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
		return 0;
	}
	if(!g.paired)
	{
		test_shot(dir, L"pair");
		test_log_status("unpaired start");
		char saved[128];
		get_text(ID_ACCOUNT, saved, sizeof(saved));
		CHIAKI_LOGI(&g.log, "Account field at start: %s", saved);
		if(GetEnvironmentVariableW(L"PSSTREAM_TEST_CLEAR", NULL, 0))
		{
			test_click(UI_ACCOUNT_CLEAR);
			get_text(ID_ACCOUNT, saved, sizeof(saved));
			CHIAKI_LOGI(&g.log, "Account field after delete: '%s'", saved);
		}
		for(int i = 0; i < 150 && finding; i++)
			Sleep(200);
		test_log_status("search finished");
		wchar_t test_pin[16];
		if(GetEnvironmentVariableW(L"PSSTREAM_TEST_PIN", test_pin, 16))
		{
			SetDlgItemTextW(g.hwnd, ID_HOST, L"127.0.0.1");
			SetDlgItemTextW(g.hwnd, ID_ACCOUNT, L"AAAAAAAAAAA=");
			SetDlgItemTextW(g.hwnd, ID_PIN, test_pin);
			Sleep(300);
			for(int i = 0; i < 120 && g.pairing; i++)
				Sleep(100);
			test_log_status("pairing finished");
			get_text(ID_PIN, saved, sizeof(saved));
			CHIAKI_LOGI(&g.log, "PIN field after pairing: '%s', paired=%d", saved, g.paired);
		}
		test_shot(dir, L"pair_found");
		if(GetEnvironmentVariableW(L"PSSTREAM_TEST_LOGIN_URL", NULL, 0))
		{
			test_click(UI_LOGIN);
			for(int i = 0; i < 80 && (ui.logging_in || i < 2); i++)
				Sleep(200);
			test_log_status("login finished");
			char account[64];
			get_text(ID_ACCOUNT, account, sizeof(account));
			CHIAKI_LOGI(&g.log, "Account field: %s", account);
			test_shot(dir, L"pair_login");
		}
		PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
		return 0;
	}
	test_shot(dir, L"play_off");
	test_keyboard(dir);
	// How it looks with a PS5, without waking the thread that would look for one
	g.connected_at = GetTickCount();
	g.want_audio = g.want_video = g.connected = 1;
	set_status(L"Bağlandı. Görüntü açık");
	Sleep(500);
	test_shot(dir, L"play_live");
	test_click(UI_MINI);
	bool mini_on = g.mini != 0;
	test_shot(dir, L"play_mini");
	test_click(UI_MINI);
	CHIAKI_LOGI(&g.log, "[mini button] %s", mini_on && !g.mini ? "right" : "WRONG");
	g.want_audio = g.want_video = g.connected = 0;
	set_status(L"Kapalı. Başlamak için Ses veya Görüntü'ye bas");
	Sleep(400);
	// Other threads end an update or the writing into a pad while the window is being drawn
	for(int i = 0; i < 200; i++)
	{
		g.fix_state = i % 2 ? FIX_WORKING : FIX_NONE;
		g.update_busy = i % 2 == 0;
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
		for(double until = now_ms() + (i * 7 % 80) / 10.0; now_ms() < until;)
			;
		g.fix_state = FIX_NONE;
		g.update_busy = 0;
		Sleep(5);
	}
	Sleep(300);
	CHIAKI_LOGI(&g.log, "[race] window drawn while an update ended: %s", test_stepless ? "WRONG" : "right");
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_NOTE", NULL, 0))
		tray_note(L"PS5'e bağlandı");
	test_click(UI_AUDIO);
	Sleep(800);
	test_log_status("audio on");
	test_shot(dir, L"play_audio");
	CHIAKI_LOGI(&g.log, "CTRL RECEIVED");
	CHIAKI_LOGI(&g.log, "offset 0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f  0123456789abcdef");
	CHIAKI_LOGI(&g.log, "     0 00 00 00 01 00 05 00 00 4d                      ........M       ");
	CHIAKI_LOGI(&g.log, "Ctrl received Heartbeat, sending reply");
	CHIAKI_LOGI(&g.log, "Ctrl received valid Session Id: SECRETTEST");
	CHIAKI_LOGI(&g.log, "[log check] a normal line stays");
	CHIAKI_LOGI(&g.log, "[dpi] %d, window %d x %d", g.dpi, S(UI_W), S(UI_H));
	test_click(UI_MUTE);
	CHIAKI_LOGI(&g.log, "[mute] muted=%d", (int)g.muted);
	test_shot(dir, L"play_muted");
	test_click(UI_MUTE);
	CHIAKI_LOGI(&g.log, "[unmute] muted=%d", (int)g.muted);
	test_click(UI_VIDEO);
	Sleep(2600);
	test_log_status("video on");
	test_shot(dir, L"play_both");
	test_click(UI_AUDIO_ONLY);
	CHIAKI_LOGI(&g.log, "[audio only tile] audio=%ld video=%ld", (long)g.want_audio, (long)g.want_video);
	Sleep(2600);
	test_log_status("audio only");
	test_shot(dir, L"play_audio_only");
	test_click(UI_PRESET0 + 1);
	CHIAKI_LOGI(&g.log, "[preset during audio only] audio=%ld video=%ld kbps=%d", (long)g.want_audio, (long)g.want_video, settings_get().kbps);
	Sleep(2600);
	test_log_status("video back on");
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_WEAK", NULL, 0))
	{
		Sleep(800);
		g.connected = 1; // the warning only counts while connected, and no PS5 is here
		Sleep(700);
		if(GetEnvironmentVariableW(L"PSSTREAM_TEST_MODEM", NULL, 0))
		{
			// Long enough for the modem checks to count, and the fourth bad window in a row
			Sleep(12000);
			ui.weak_streak = WEAK_STREAK_MODEM - 1;
		}
		if(GetEnvironmentVariableW(L"PSSTREAM_TEST_PC_DOWNLOAD", NULL, 0))
		{
			// The PC to modem link weak too, as when the PC itself downloads
			g.modem_answers = 1;
			InterlockedExchange(&g.modem_sent, 30);
			InterlockedExchange(&g.modem_lost, 10);
		}
		ui.weak_checked_at -= WEAK_WINDOW_MS;
		g.wifi_channel = 6;
		InterlockedExchangeAdd(&g.video_lost_total, 40);
		if(GetEnvironmentVariableW(L"PSSTREAM_TEST_LOOP", NULL, 0))
		{
			g.session.stream_connection.frame_gaps += 22;
			g.session.stream_connection.frame_gaps3 += 20;
		}
		Sleep(900);
		test_log_status("weak connection");
		test_shot(dir, L"play_weak");
		Settings before = settings_get();
		test_click(UI_LOWER);
		Settings after = settings_get();
		CHIAKI_LOGI(&g.log, "[lower quality] kbps %d to %d, weak=%d", before.kbps, after.kbps, ui.weak);
		g.connected = 0;
		Sleep(2600);
		ui.weak = true; // Now at the lowest quality, so the button offers audio only
		Sleep(100);
		test_shot(dir, L"play_weak_lowest");
		test_click(UI_LOWER);
		Sleep(200);
		CHIAKI_LOGI(&g.log, "[weak at lowest] audio=%ld video=%ld weak=%d kbps=%d", (long)g.want_audio, (long)g.want_video, ui.weak, settings_get().kbps);
		Sleep(2600);
		test_click(UI_VIDEO);
		Sleep(2600);
	}
	test_click(UI_PRESET0 + 3);
	Sleep(2600);
	test_log_status("preset high");
	test_click(UI_VIDEO);
	Sleep(2600);
	test_log_status("video off");
	test_click(UI_AUDIO);
	Sleep(800);
	test_log_status("audio off");

	// Automatic quality: a step down after a bad connection, up after a good one, and otherwise as it is
	Settings q = settings_get();
	struct { int from; double minutes, lost, fps; int to; } went[] = {
		{ 2, 5, 90, 26, 1 }, { 2, 5, 10, 20, 1 }, { 1, 5, 90, 20, -1 }, { 1, 5, 2, 29.8, 2 }, { 3, 9, 1, 30, -1 }, { 2, 0.5, 90, 10, -1 }, { 2, 2, 1, 30, -1 }, { 2, 5, 20, 29, -1 }, { 4, 5, 90, 40, 3 },
	};
	for(int i = 0; i < (int)(sizeof(went) / sizeof(went[0])); i++)
	{
		q.fps = preset_at(went[i].from)->fps;
		q.kbps = preset_at(went[i].from)->kbps;
		int to = quality_next(&q, went[i].minutes, went[i].lost, went[i].fps);
		CHIAKI_LOGI(&g.log, "Test quality case %d: %d, %s", i, to, to == went[i].to ? "right" : "WRONG");
	}
	for(ui.graph_n = 0; ui.graph_n < 100; ui.graph_n++)
	{
		ui.graph_fps[ui.graph_n] = (short)(57 + ui.graph_n * 7 % 4 - (ui.graph_n > 60 && ui.graph_n < 68 ? 30 : 0));
		ui.graph_lost[ui.graph_n] = (short)(ui.graph_n > 60 && ui.graph_n < 68 ? ui.graph_n * 5 % 22 : ui.graph_n == 22 ? 3 : 0);
	}
	test_click(UI_DETAILS);
	Sleep(500);
	test_shot(dir, L"play_details");
	test_click(UI_DETAILS);
	Sleep(500);
	test_click(UI_NAV1);
	CHIAKI_LOGI(&g.log, "[settings] all of them at first %s", ui.advanced ? "right" : "WRONG");
	test_click(UI_SIMPLE);
	test_shot(dir, L"settings");
	test_click(UI_TRAY);
	CHIAKI_LOGI(&g.log, "[simple settings] tray=%d applied without a press", settings_get().tray);
	test_click(UI_TRAY);
	test_click(UI_ADVANCED);
	test_shot(dir, L"settings_advanced");
	test_click(UI_RES0 + 3);
	test_click(UI_FPS0 + 1);
	RectF r = ui.rects[UI_BITRATE];
	PostMessageW(g.hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(S((int)(r.X + 40)), S((int)(r.Y + 14))));
	PostMessageW(g.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(S((int)(r.X + 40)), S((int)(r.Y + 14))));
	PostMessageW(g.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(S((int)(r.X + r.Width * 0.3f)), S((int)(r.Y + 14))));
	PostMessageW(g.hwnd, WM_LBUTTONUP, 0, MAKELPARAM(S((int)(r.X + r.Width * 0.3f)), S((int)(r.Y + 14))));
	Sleep(200);
	test_click(UI_HK_AUDIO);
	test_shot(dir, L"settings_dirty");
	PostMessageW(g.hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
	Sleep(100);
	CHIAKI_LOGI(&g.log, "[hotkey esc] still capturing=%d", ui.capturing);
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_WINSTART", NULL, 0))
	{
		test_click(UI_WINSTART);
		test_click(UI_APPLY);
		CHIAKI_LOGI(&g.log, "[win start on] registry=%d", win_start_get());
		test_click(UI_WINSTART);
		test_click(UI_APPLY);
		CHIAKI_LOGI(&g.log, "[win start off] registry=%d", win_start_get());
	}
	test_click(UI_APPLY);
	Settings s = settings_get();
	CHIAKI_LOGI(&g.log, "[applied] res=%d fps=%d kbps=%d", s.res, s.fps, s.kbps);
	test_click(UI_NAV3);
	test_shot(dir, L"gamepad_off");
	test_click(UI_NAV2);
	test_shot(dir, L"pair_paired");
	test_click(UI_ACCOUNT_CLEAR);
	Sleep(300);
	test_shot(dir, L"pair_repair");
	test_click(UI_REPAIR);
	Sleep(300);
	test_shot(dir, L"pair_cancelled");
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_TRAY", NULL, 0))
	{
		PostMessageW(g.hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
		Sleep(300);
		CHIAKI_LOGI(&g.log, "[tray] in_tray=%d", ui.in_tray);
		ui.in_tray = ui.in_tray && tray_icon(NIM_DELETE) && false;
	}
	PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
	return 0;
}

// Plays an Annex B H.264 file (one AUD per access unit) and silence through the real video and audio paths.
// Whether an access unit holds an I frame: an IDR or CRA NAL for H.265, an IDR slice for H.264
static bool demo_frame_is_intra(const uint8_t *p, long size, bool hevc)
{
	for(long i = 0; i + 4 < size; i++)
	{
		if(p[i] || p[i + 1] || p[i + 2] != 1)
			continue;
		int type = hevc ? (p[i + 3] >> 1 & 0x3f) : (p[i + 3] & 0x1f);
		if(hevc ? (type >= 16 && type <= 21) : type == 5)
			return true;
	}
	return false;
}

static DWORD WINAPI demo_main(void *arg)
{
	FILE *f = _wfopen((const wchar_t *)arg, L"rb");
	if(!f)
		return 1;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *data = calloc(1, size + CHIAKI_VIDEO_BUFFER_PADDING_SIZE);
	fread(data, 1, size, f);
	fclose(f);

	g.want_audio = 1;
	g.want_video = 1;
	audio_settings_cb(2, 48000, NULL);
	int16_t silence[480 * 2] = { 0 };
	char fps_text[8] = "30";
	GetEnvironmentVariableA("PSSTREAM_TEST_FPS", fps_text, sizeof(fps_text));
	int fps = atoi(fps_text);
	bool hevc = GetEnvironmentVariableW(L"PSSTREAM_TEST_HEVC", NULL, 0) != 0;
	bool started = video_start(hevc ? CHIAKI_CODEC_H265 : CHIAKI_CODEC_H264, fps, settings_get().hw != 0);
	CHIAKI_LOGI(&g.log, "Demo video %s: %s", hevc ? "H.265" : "H.264", started ? "started" : "failed to start");
	long start = 0;
	int count = 0;
	char drop_text[8] = "0";
	GetEnvironmentVariableA("PSSTREAM_TEST_DROP_EVERY", drop_text, sizeof(drop_text));
	int drop_every = atoi(drop_text);
	// Frames in pairs, as Wi-Fi delivers them after a short hold: two at once, then a double gap
	bool burst = GetEnvironmentVariableW(L"PSSTREAM_TEST_BURST", NULL, 0) != 0;
	bool damaged = false;
	char shot[MAX_PATH];
	// A soak test plays the clip over and over, and says after each round how much memory, how many
	// handles and how many GDI objects the app holds: a leak shows up as one of them only growing.
	char repeat_text[12] = "1";
	GetEnvironmentVariableA("PSSTREAM_TEST_REPEAT", repeat_text, sizeof(repeat_text));
	int repeats = atoi(repeat_text) > 1 ? atoi(repeat_text) : 1;
	for(int round = 0; round < repeats && !g.quit; round++)
	{
		start = 0;
		for(long i = 4; i <= size - 5 && !g.quit; i++)
		{
			bool aud = data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1
				&& (hevc ? (data[i + 4] >> 1 & 0x3f) == 35 : (data[i + 4] & 0x1f) == 9);
			if(i != size - 5 && !aud)
				continue;
			// A lost frame every so many: from that count on frames are marked as built on it until the next
			// I frame, as the video receiver marks them. They are still fed whole: the receiver hands the
			// decoder a stand-in reference, so the decoder gets every frame there too.
			if(drop_every && count > 0 && count % drop_every == 0)
				damaged = true;
			if(demo_frame_is_intra(data + start, i - start, hevc))
				damaged = false;
			chiaki_ffmpeg_decoder_video_sample_cb(data + start, i - start, 0, damaged, &g.decoder);
			audio_frame_cb(silence, 480, NULL);
			start = i;
			if(GetEnvironmentVariableW(L"PSSTREAM_TEST_HIDE", NULL, 0) && (count % 600 == 200 || count % 600 == 300))
			{
				g.want_video = count % 600 == 300;
				Sleep(300);
				CHIAKI_LOGI(&g.log, "Demo at frame %d: video window %s", count, IsWindowVisible(FindWindowW(NULL, tr(L"Steadcast - Görüntü"))) ? "visible" : "not visible");
			}
			// Every way of drawing in turn, while the window changes size
			char looks[8] = "";
			GetEnvironmentVariableA("PSSTREAM_TEST_LOOKS", looks, sizeof(looks)); // f 2x, s FSR, S always FSR, a the app's AI, r RTX, v vivid, w window size, d as if dragged, m the mini window and back
			if(looks[0] && count % 10 == 5)
			{
				int step = count / 10, up = step / 2 % 3;
				EnterCriticalSection(&g.lock);
				g.settings.framegen = strchr(looks, 'f') && step % 2;
				g.settings.vivid = strchr(looks, 'v') && step % 3 ? 60 : 0;
				g.settings.upscale = (up == UPSCALE_FSR && strchr(looks, 's')) || (up == UPSCALE_RTX && strchr(looks, 'r')) ? up
					: strchr(looks, 'S') ? UPSCALE_FSR : strchr(looks, 'a') ? UPSCALE_AI : UPSCALE_PLAIN;
				LeaveCriticalSection(&g.lock);
				// Its own window, as other test copies may be running
				HWND video = NULL;
				DWORD owner = 0;
				while((video = FindWindowExW(NULL, video, NULL, tr(L"Steadcast - Görüntü"))) && GetWindowThreadProcessId(video, &owner) && owner != GetCurrentProcessId())
					;
				static RECT before;
				if(video && strchr(looks, 'm') && step % 4 == 1)
				{
					GetWindowRect(video, &before);
					g.mini = 1;
				}
				else if(video && strchr(looks, 'm') && step % 4 == 2)
				{
					RECT r;
					GetWindowRect(video, &r);
					int w = r.right - r.left, h = r.bottom - r.top;
					MONITORINFO mi = { sizeof(mi) };
					GetMonitorInfoW(MonitorFromWindow(video, MONITOR_DEFAULTTONEAREST), &mi);
					LRESULT middle = SendMessageW(video, WM_NCHITTEST, 0, MAKELPARAM(r.left + w / 2, r.top + h / 2));
					LRESULT corner = SendMessageW(video, WM_NCHITTEST, 0, MAKELPARAM(r.right - 2, r.bottom - 2));
					bool inside = r.left >= mi.rcWork.left && r.top >= mi.rcWork.top && r.right <= mi.rcWork.right && r.bottom <= mi.rcWork.bottom;
					bool right = !(GetWindowLongW(video, GWL_STYLE) & WS_SYSMENU) && abs(h - w * 9 / 16) <= 1 && inside && middle == HTCAPTION && corner == HTBOTTOMRIGHT;
					CHIAKI_LOGI(&g.log, "[mini] %ldx%ld at %ld,%ld, middle %ld, corner %ld: %s", (long)w, (long)h, r.left, r.top, (long)middle, (long)corner, right ? "right" : "WRONG");
					SendMessageW(video, WM_NCLBUTTONDBLCLK, HTCAPTION, MAKELPARAM(r.left + w / 2, r.top + h / 2));
				}
				else if(video && strchr(looks, 'm') && step % 4 == 3)
				{
					RECT r;
					GetWindowRect(video, &r);
					CHIAKI_LOGI(&g.log, "[mini] back to %ldx%ld at %ld,%ld: %s", r.right - r.left, r.bottom - r.top, r.left, r.top,
						EqualRect(&r, &before) && (GetWindowLongW(video, GWL_STYLE) & WS_SYSMENU) ? "right" : "WRONG");
				}
				if(video && strchr(looks, 'd'))
					for(int i = 0; i < 12; i++, Sleep(8))
						SetWindowPos(video, NULL, 0, 0, 900 + (step * 37 + i * 16) % 600, 560 + (step * 23 + i * 9) % 340, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
				if(video && strchr(looks, 'w') && step % 3 == 0)
					SetWindowPos(video, NULL, 0, 0, 700 + step % 5 * 220, 500 + step % 7 * 90, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
			}
			if(++count == 45 && GetEnvironmentVariableA("PSSTREAM_TEST_SHOT", shot, sizeof(shot)))
				g.test_video_shot = shot;
			if(!burst)
				Sleep(1000 / fps);
			else if(count % 2 == 0)
				Sleep(2000 / fps);
		}
		if(repeats > 1)
		{
			PROCESS_MEMORY_COUNTERS memory = { .cb = sizeof(memory) };
			DWORD handles = 0;
			K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
			GetProcessHandleCount(GetCurrentProcess(), &handles);
			CHIAKI_LOGI(&g.log, "Soak round %d of %d: %d frames, memory %.1f MB, handles %lu, GDI objects %lu, user objects %lu",
				round + 1, repeats, count, memory.PagefileUsage / 1048576.0, handles,
				GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS), GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS));
		}
	}
	CHIAKI_LOGI(&g.log, "Demo finished, frames fed: %d, queued audio bytes: %u", count, SDL_GetQueuedAudioSize(g.audio_dev));
	CHIAKI_LOGI(&g.log, "Demo pictures shown: %ld, of them within 12 ms of the one before: %ld", (long)g.test_shown, (long)g.test_shown_close);
	double gap = g.test_gap_n ? g.test_gap_sum / g.test_gap_n : 0;
	CHIAKI_LOGI(&g.log, "Demo time between pictures: %.1f ms on average, off by %.1f ms", gap, g.test_gap_n ? sqrt(fabs(g.test_gap_sq / g.test_gap_n - gap * gap)) : 0);
	CHIAKI_LOGI(&g.log, "Demo damaged pictures held back: %ld", (long)g.damaged_held);
	Sleep(300);
	video_stop();
	free(data);
	PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
	return 0;
}

// Sound as Wi-Fi delivers it, fed through the real audio path to the real sound device. Game sound
// is a steady tone, so nothing counts as quiet. Gaps are either held back and then sent at once, as
// weak Wi-Fi does, or lost for good. Patterns: GTA (2026-11-19 video sessions, every 3 s), START
// (the audio only start of 2026-11-24 12:02: 171, 157 and 531 ms in the first 7 s), LOSS, and SPIKE
// (2026-12-05 19:38: a single 625 ms gap on Wi-Fi that was fine before and after), and BAD (2026-12-12
// 15:28: 10 or so gaps of 200 to 800 ms in every 30 s while the PC downloaded at 20 Mbps), and WIRED
// (2026-12-22, both on cable: 30 to 80 ms every few seconds, with quiet moments that let the buffer shrink), and
// LATE (0.35 s of sound more than there should be, with no gap before it).
static DWORD WINAPI audio_gap_test_main(void *arg)
{
	(void)arg;
	char pattern[16] = "GTA";
	GetEnvironmentVariableA("PSSTREAM_TEST_GAPS", pattern, sizeof(pattern));
	g.audio_only = GetEnvironmentVariableW(L"PSSTREAM_TEST_AUDIO_ONLY", NULL, 0) != 0;
	g.want_audio = 1;
	audio_settings_cb(2, 48000, NULL);
	static int16_t tone[480 * 2];
	static const int gta[] = { 300, 350, 400, 250, 380 };
	static const int bad[] = { 200, 450, 250, 800, 300, 600 };
	LONG drained = 0;
	double queued_sum = 0;
	int queued_n = 0, silent_ms = 0, longest_silence = 0, silence = 0;
	DWORD start = GetTickCount(), next = start;
	int piece = 0, held = 0, wave = 0;
	// How rough the sound comes out: the largest step between two samples of the plain tone put through both ways
	int16_t made[480 * 4];
	for(int i = 0; i < 480; i++)
		tone[i * 2] = tone[i * 2 + 1] = (int16_t)(8000 * sin(i * 2 * 3.14159265 * 440 / 48000));
	for(int shorter = 0; shorter < 2; shorter++)
	{
		int n = (int)audio_stretch(tone, 480, 2, shorter, made), step = 0;
		for(int i = 1; i < n; i++)
			step = abs(made[i * 2] - made[i * 2 - 2]) > step ? abs(made[i * 2] - made[i * 2 - 2]) : step;
		CHIAKI_LOGI(&g.log, "Audio stretch %s: 480 samples to %d, largest step %d (461 in the tone)", shorter ? "shorter" : "longer", n, step);
	}
	bool start_pattern = strcmp(pattern, "START") == 0, loss = strcmp(pattern, "LOSS") == 0, spike = strcmp(pattern, "SPIKE") == 0;
	bool bad_pattern = strcmp(pattern, "BAD") == 0;
	static const int wired_gaps[] = { 30, 30, 40, 30, 50, 60, 30, 50, 30, 30, 50, 80 };
	bool wired = strcmp(pattern, "WIRED") == 0;
	bool late = strcmp(pattern, "LATE") == 0;
	int seconds = start_pattern ? 20 : wired ? 240 : 45;
	while(GetTickCount() - start < (DWORD)seconds * 1000 && !g.quit)
	{
		bool gap;
		if(late)
			gap = false;
		else if(spike)
			gap = piece >= 500 && piece < 563;
		else if(bad_pattern)
			gap = piece % 250 >= 250 - bad[(piece / 250) % 6] / 10;
		else if(wired)
			gap = piece % 500 >= 500 - wired_gaps[(piece / 500) % 12] / 10;
		else if(start_pattern)
			gap = (piece >= 140 && piece < 157) || (piece >= 440 && piece < 456) || (piece >= 640 && piece < 693);
		else
			gap = piece % 300 >= 300 - gta[(piece / 300) % 5] / 10;
		for(int i = 0; i < 480; i++, wave++)
			tone[i * 2] = tone[i * 2 + 1] = (int16_t)((wired && piece % 1000 < 300 ? 500 : 8000) * sin(wave * 2 * 3.14159265 * 440 / 48000));
		if(gap)
			held++;
		else
		{
			for(; held > 0 && !loss; held--)
				audio_frame_cb(tone, 480, NULL);
			held = late && piece == 1000 ? 35 : 0;
			audio_frame_cb(tone, 480, NULL);
		}
		piece++;
		next += 10;
		DWORD now = GetTickCount();
		if((LONG)(next - now) > 0)
			Sleep(next - now);
		AcquireSRWLockShared(&audio_lock);
		if(g.audio_dev)
		{
			Uint32 q = SDL_GetQueuedAudioSize(g.audio_dev);
			bool quiet = g.audio_waiting || q == 0;
			silence = quiet ? silence + 10 : 0;
			if(silence > longest_silence)
				longest_silence = silence;
			if(quiet && piece > 30)
				silent_ms += 10;
			if(piece % 10 == 0)
			{
				queued_sum += q / 192.0;
				queued_n++;
			}
		}
		ReleaseSRWLockShared(&audio_lock);
		drained += InterlockedExchange(&g.audio_drained, 0);
	}
	CHIAKI_LOGI(&g.log, "Audio test %s%s: %ld dropouts, silent %d ms in all (longest %d ms), %ld pieces of sound skipped, %ld ms evened out, buffer %d ms, sound behind by %.0f ms on average",
		pattern, g.audio_only ? " audio only" : "", (long)g.audio_dropouts, silent_ms, longest_silence, drained, (long)g.audio_evened, g.audio_target_ms, queued_n ? queued_sum / queued_n : 0.0);
	PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
	return 0;
}

// A made-up DualSense takes what the PS5 sends for the triggers and vibration, with no real one and, with
// SDL_AUDIODRIVER=dummy, no sound. PSSTREAM_TEST_HAPTICS names the sound device to take for its own.
static struct { volatile LONG sent, rumbles, light; Uint8 last[47]; } fake_ds5;

static int SDLCALL fake_ds5_effect(void *user, const void *data, int size)
{
	(void)user;
	if(size == sizeof(fake_ds5.last))
	{
		memcpy(fake_ds5.last, data, size);
		InterlockedIncrement(&fake_ds5.sent);
	}
	return 0;
}

static int SDLCALL fake_ds5_rumble(void *user, Uint16 low, Uint16 high)
{
	(void)user;
	if(low || high)
		InterlockedIncrement(&fake_ds5.rumbles);
	return 0;
}

static int SDLCALL fake_ds5_light(void *user, Uint8 r, Uint8 green, Uint8 b)
{
	(void)user;
	fake_ds5.light = r << 16 | green << 8 | b;
	return 0;
}

static void ds5_check(const char *what, bool ok)
{
	CHIAKI_LOGI(&g.log, "[dualsense] %s: %s", what, ok ? "ok" : "WRONG");
}

static bool ds5_got(const Uint8 *left, const Uint8 *right, Uint8 power)
{
	// By position: what's switched on, right trigger at 10, left at 21, power at 36
	return fake_ds5.last[0] == 0x0c && fake_ds5.last[1] == 0x40 && memcmp(fake_ds5.last + 10, right, 11) == 0
		&& memcmp(fake_ds5.last + 21, left, 11) == 0 && fake_ds5.last[36] == power;
}

// A made-up DualSense for what is written into it: it holds values that count, others that are stored, and
// notes any command that isn't one of those the real tool sends
static struct { Uint8 now[24], stored[24]; bool open, refuse; int samples, stores, restarts, strange; const char *year; } fake_pad;

static bool fake_pad_answer(const Uint8 *s, int n, Uint8 *r)
{
	if(r)
		memset(r, 0, FIX_REPORT);
	#define IS(...) (n == (int)sizeof((Uint8[]){ __VA_ARGS__ }) && memcmp(s, (Uint8[]){ __VA_ARGS__ }, n) == 0)
	#define ANSWER(...) memcpy(r, (Uint8[]){ __VA_ARGS__ }, sizeof((Uint8[]){ __VA_ARGS__ }))
	if(IS(0x20))
	{
		r[0] = 0x20;
		memcpy(r + 1, "Jan 29 ", 7);
		memcpy(r + 8, fake_pad.year, 4);
	}
	else if(IS(0x82, 1, 1, 1))
	{
		fake_pad.samples = 0;
		ANSWER(0x83, 1, 1, 1);
	}
	else if(IS(0x82, 3, 1, 1))
	{
		fake_pad.samples++;
		ANSWER(0x83, 1, 1, fake_pad.refuse ? 0xff : 1);
	}
	else if(IS(0x82, 2, 1, 1))
	{
		fake_pad.now[0] ^= 0x5a;
		ANSWER(0x83, 1, 1, 2);
	}
	else if(IS(0x80, 12, 2))
	{
		ANSWER(0x81, 12, 2, 2);
		memcpy(r + 4, fake_pad.now, 24);
	}
	else if(n == 27 && s[0] == 0x80 && s[1] == 12 && s[2] == 1)
		memcpy(fake_pad.now, s + 3, 24);
	else if(IS(0x80, 3, 2, 101, 50, 64, 12))
	{
		fake_pad.open = true;
		memcpy(fake_pad.stored, fake_pad.now, 24);
		fake_pad.stores++;
		ANSWER(0x81, 3, 2, 2);
	}
	else if(IS(0x80, 3, 1))
	{
		fake_pad.open = false;
		ANSWER(0x81, 3, 1, 2);
	}
	else if(IS(0x80, 1, 1))
	{
		fake_pad.restarts++;
		memcpy(fake_pad.now, fake_pad.stored, 24);
	}
	else
		fake_pad.strange++;
	return true;
}

static bool fix_reached(LONG state)
{
	for(int i = 0; i < 100 && g.fix_state != state; i++)
		Sleep(50);
	Sleep(200); // until it is drawn, as the clicks go by what was drawn last
	return g.fix_state == state;
}

// Through the corners by clicking, up to the question whether to keep it
static bool fix_to_the_end(void)
{
	test_click(UI_FIX);
	bool ok = fix_reached(FIX_WARN);
	test_click(UI_FIX_GO);
	for(int i = 0; i < FIX_CORNERS; i++)
	{
		for(int k = 0; k < 100 && !(g.fix_state == FIX_CORNER && g.fix_corner == i); k++)
			Sleep(50);
		ok = ok && g.fix_state == FIX_CORNER && g.fix_corner == i;
		Sleep(100);
		if(i == 0)
			test_shot(g.data_dir, L"fix_corner");
		test_click(UI_FIX_GO);
	}
	return ok && fix_reached(FIX_TRY);
}

static void pad_fix_test(SDL_Joystick *made_up)
{
	// Drift: both sticks rest off their middle
	SDL_JoystickSetVirtualAxis(made_up, 0, 3000);
	SDL_JoystickSetVirtualAxis(made_up, 1, -2500);
	SDL_JoystickSetVirtualAxis(made_up, 2, 0);
	SDL_JoystickSetVirtualAxis(made_up, 3, 0);
	Sleep(200);
	bool drifts = g.pad_now.state.left_x > 500;
	test_click(UI_DRIFT);
	Sleep(DRIFT_MEASURE_MS + 600);
	bool rests = !g.pad_now.state.left_x && !g.pad_now.state.left_y;
	test_shot(g.data_dir, L"gamepad_drift");
	SDL_JoystickSetVirtualAxis(made_up, 0, 32767);
	SDL_JoystickSetVirtualAxis(made_up, 1, -2500);
	Sleep(200);
	bool full = g.pad_now.state.left_x > 32700;
	SDL_JoystickSetVirtualAxis(made_up, 0, -32768);
	Sleep(200);
	full = full && g.pad_now.state.left_x < -32700;
	ds5_check("drift measured and taken off, both ends full", drifts && rests && full);
	SDL_JoystickSetVirtualAxis(made_up, 0, 20000);
	int kept = pad_drift[0].center[0];
	Sleep(100);
	test_click(UI_DRIFT);
	Sleep(DRIFT_MEASURE_MS + 600);
	ds5_check("a held stick isn't taken for drift", kept > 2900 && pad_drift[0].center[0] == kept);
	SDL_JoystickSetVirtualAxis(made_up, 0, 0);
	SDL_JoystickSetVirtualAxis(made_up, 1, 0);
	test_click(UI_DRIFT_CLEAR);
	Sleep(300);
	ds5_check("drift correction taken off", !pad_drift[0].center[0]);

	Uint8 original[24];
	for(int i = 0; i < 24; i++)
		original[i] = (Uint8)(i * 7 + 3);
	memcpy(fake_pad.now, original, 24);
	memcpy(fake_pad.stored, original, 24);
	fake_pad.year = "2024";
	fake_pad_ask = fake_pad_answer;
	// Cancelled at the last question: the pad has what it had
	test_click(UI_FIX);
	Sleep(200);
	test_shot(g.data_dir, L"fix_warning");
	test_click(UI_FIX_NO);
	ds5_check("warning can be left", g.fix_state == FIX_NONE && !fake_pad.samples);
	bool asked = fix_to_the_end();
	bool open_question = !fake_pad.stores;
	test_shot(g.data_dir, L"fix_try");
	test_click(UI_FIX_NO);
	bool left = fix_reached(FIX_NONE);
	ds5_check("nothing kept without a yes", asked && open_question && left && !fake_pad.stores && fake_pad.restarts == 1 && memcmp(fake_pad.now, original, 24) == 0);
	// Kept
	bool there = fix_to_the_end();
	test_click(UI_FIX_GO);
	there = there && fix_reached(FIX_SAVED);
	ds5_check("a new middle kept", there && fake_pad.samples == FIX_CORNERS && fake_pad.stores == 1 && !fake_pad.open && memcmp(fake_pad.stored, original, 24) != 0);
	test_click(UI_FIX_NO);
	// And the old one brought back
	test_click(UI_FIX);
	test_click(UI_FIX_OLD);
	bool back = fix_reached(FIX_RESTORED);
	ds5_check("the old values brought back", back && fake_pad.stores == 2 && !fake_pad.open && memcmp(fake_pad.stored, original, 24) == 0);
	test_click(UI_FIX_NO);
	// A pad that says no is started anew, a copy isn't touched
	fake_pad.refuse = true;
	fake_pad.restarts = 0;
	test_click(UI_FIX);
	test_click(UI_FIX_GO);
	fix_reached(FIX_CORNER);
	Sleep(100);
	test_click(UI_FIX_GO);
	ds5_check("a refusal changes nothing", fix_reached(FIX_FAILED) && fake_pad.stores == 2 && fake_pad.restarts == 1);
	test_click(UI_FIX_NO);
	fake_pad.refuse = false;
	fake_pad.year = "2034";
	fake_pad.samples = 0;
	test_click(UI_FIX);
	test_click(UI_FIX_GO);
	ds5_check("a copy isn't written to", fix_reached(FIX_FAILED) && fake_pad.stores == 2 && !fake_pad.samples);
	test_click(UI_FIX_NO);
	ds5_check("no command the real tool doesn't send", !fake_pad.strange);
	fake_pad_ask = NULL;
}

static DWORD WINAPI ds5_test_main(void *arg)
{
	(void)arg;
	static const Uint8 off[11] = { 0x05 }, left[11] = { 0x21, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 }, right[11] = { 0x26, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };

	// The conversion: a 100 Hz wave in pieces of 10 ms stays one wave, on the last two channels only
	static int16_t in[30 * 2], out[30 * HAPTICS_UP * 4];
	int16_t last[2] = { 0, 0 };
	double worst = 0;
	bool quiet = true;
	for(int piece = 0; piece < 20; piece++)
	{
		for(int i = 0; i < 30; i++)
		{
			in[i * 2] = (int16_t)(8000 * sin((piece * 30 + i + 1) * 2 * 3.14159265 * 100 / 3000));
			in[i * 2 + 1] = (int16_t)-in[i * 2];
		}
		size_t n = haptics_make((const uint8_t *)in, 30, last, out);
		for(size_t i = 0; i < n / 4; i++)
		{
			double t = 8000 * sin((piece * 480 + (double)i + 1) * 2 * 3.14159265 * 100 / 48000);
			worst = fabs(out[i * 4 + 2] - t) > worst ? fabs(out[i * 4 + 2] - t) : worst;
			worst = fabs(out[i * 4 + 3] + t) > worst ? fabs(out[i * 4 + 3] + t) : worst;
			quiet = quiet && !out[i * 4] && !out[i * 4 + 1];
		}
	}
	CHIAKI_LOGI(&g.log, "[dualsense] conversion off by %.0f of 8000 at most", worst);
	ds5_check("conversion", worst < 100 && quiet);

	for(int i = 0; i < 300 && !SDL_WasInit(SDL_INIT_GAMECONTROLLER); i++)
		Sleep(10);
	SDL_VirtualJoystickDesc desc;
	SDL_zero(desc);
	desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
	desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
	desc.naxes = 6;
	desc.nbuttons = 15;
	desc.vendor_id = 0x054c;
	desc.product_id = 0x0ce6;
	desc.name = "DualSense";
	desc.SendEffect = fake_ds5_effect;
	desc.Rumble = fake_ds5_rumble;
	desc.SetLED = fake_ds5_light;
	ds5_check("made-up DualSense", SDL_JoystickAttachVirtualEx(&desc) >= 0);
	Sleep(1500);
	ds5_check("nothing sent without a session", fake_ds5.sent == 0);
	g.pad_try = PAD_TRY_TRIGGERS;
	Sleep(400);
	static const Uint8 push[11] = { 0x01, 50, 220 };
	ds5_check("triggers tried without a session", ds5_got(push, push, 0));
	Sleep(PAD_TRY_TRIGGERS_MS);
	ds5_check("and let go again", ds5_got(off, off, 0));
	LONG shaken = fake_ds5.rumbles;
	g.pad_try = PAD_TRY_RUMBLE;
	Sleep(300);
	ds5_check("vibration tried without a session", fake_ds5.rumbles > shaken);
	// The page shows what is held
	SDL_Joystick *made_up = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(0));
	SDL_JoystickSetVirtualButton(made_up, 0, 1);
	SDL_JoystickSetVirtualAxis(made_up, 0, 24000);
	SDL_JoystickSetVirtualAxis(made_up, 4, 12000);
	test_click(UI_NAV3);
	Sleep(300);
	test_shot(g.data_dir, L"gamepad");
	EnterCriticalSection(&g.lock);
	bool seen = g.pad_now.ds5 && g.pad_now.state.buttons == CHIAKI_CONTROLLER_BUTTON_CROSS && g.pad_now.state.left_x > 20000 && g.pad_now.state.l2_state > 100;
	LeaveCriticalSection(&g.lock);
	ds5_check("the gamepad page follows the pad", seen);
	SDL_JoystickSetVirtualButton(made_up, 0, 0);
	SDL_JoystickSetVirtualAxis(made_up, 4, -32768);
	pad_fix_test(made_up);
	fake_ds5.sent = 0;

	g.test_pad_live = 1;
	Sleep(500);
	ds5_check("triggers off at the start", fake_ds5.sent == 1 && ds5_got(off, off, 0));
	ChiakiEvent e = { 0 };
	e.type = CHIAKI_EVENT_TRIGGER_EFFECTS;
	e.trigger_effects.type_left = left[0];
	e.trigger_effects.type_right = right[0];
	memcpy(e.trigger_effects.left, left + 1, 10);
	memcpy(e.trigger_effects.right, right + 1, 10);
	session_event_cb(&e, NULL);
	Sleep(200);
	ds5_check("trigger effects", fake_ds5.sent == 2 && ds5_got(left, right, 0));
	session_event_cb(&e, NULL);
	Sleep(200);
	ds5_check("the same ones aren't sent again", fake_ds5.sent == 2);
	ChiakiEvent strength = { 0 };
	strength.type = CHIAKI_EVENT_TRIGGER_INTENSITY;
	strength.intensity = Weak;
	session_event_cb(&strength, NULL);
	Sleep(200);
	ds5_check("weak triggers", ds5_got(left, right, 0x90));
	strength.intensity = Off;
	session_event_cb(&strength, NULL);
	Sleep(200);
	ds5_check("triggers turned off on the PS5", ds5_got(off, off, 0xf0));
	strength.intensity = Strong;
	session_event_cb(&strength, NULL);

	ChiakiEvent light = { 0 };
	light.type = CHIAKI_EVENT_LED_COLOR;
	light.led_state[0] = 200;
	light.led_state[2] = 7;
	session_event_cb(&light, NULL);
	Sleep(200);
	ds5_check("the light's colour", fake_ds5.light == 0xc80007);

	// A finger that only rests on or brushes the touchpad says nothing, one that presses it says where
	ChiakiControllerState st;
	PadFinger fingers[CHIAKI_CONTROLLER_TOUCHES_MAX] = { { true, 0.25f, 0.5f } };
	chiaki_controller_state_set_idle(&st);
	pad_touch_set(fingers, false, &st);
	bool brushed = st.touches[0].id >= 0;
	st.buttons = CHIAKI_CONTROLLER_BUTTON_TOUCHPAD;
	pad_touch_set(fingers, false, &st);
	int first = st.touches[0].id;
	bool placed = first >= 0 && st.touches[0].x == 480 && st.touches[1].id < 0;
	chiaki_controller_state_set_idle(&st);
	pad_touch_set(fingers, false, &st);
	bool ended = st.touches[0].id < 0;
	st.buttons = CHIAKI_CONTROLLER_BUTTON_TOUCHPAD;
	pad_touch_set(fingers, false, &st);
	ds5_check("a brushed touchpad is no swipe", !brushed && ended);
	ds5_check("a pressed touchpad says where", placed && st.touches[0].id >= 0 && st.touches[0].id != first);
	chiaki_controller_state_set_idle(&st);
	pad_touch_set(fingers, true, &st);
	ds5_check("a swipe with the setting on", st.touches[0].id >= 0);

	int sx, sy;
	pad_stick(1500, -400, 5, &sx, &sy);
	bool rests = !sx && !sy;
	pad_stick(32767, 0, 5, &sx, &sy);
	bool full = sx >= 32766;
	pad_stick(1700, 0, 5, &sx, &sy);
	ds5_check("a stick's dead zone", rests && full && sx > 0 && sx < 200);
	ds5_check("vibration strength", pad_strength(255, 200) == 65535 && pad_strength(100, 50) == 12850 && pad_strength(255, 0) == 0);

	// A second of vibration, then a burst of half a second at once, as after a gap
	bool device = haptics_dev != 0;
	LONG before = fake_ds5.rumbles;
	Uint32 most = 0;
	for(int i = 0; i < 150; i++)
	{
		haptics_frame_cb((uint8_t *)in, sizeof(in), NULL);
		AcquireSRWLockShared(&haptics_lock);
		Uint32 queued = haptics_dev ? SDL_GetQueuedAudioSize(haptics_dev) : 0;
		ReleaseSRWLockShared(&haptics_lock);
		most = queued > most ? queued : most;
		if(i < 100)
			Sleep(10);
	}
	Sleep(200);
	CHIAKI_LOGI(&g.log, "[dualsense] haptics device %s, %ld rumbles, at most %u ms waiting", device ? "yes" : "no", (long)(fake_ds5.rumbles - before), (unsigned)(most / HAPTICS_BYTES_PER_MS));
	ds5_check("vibration", device ? fake_ds5.rumbles == before && most > 0 && most <= (HAPTICS_QUEUE_MAX_MS + 10) * HAPTICS_BYTES_PER_MS : fake_ds5.rumbles > before);
	strength.type = CHIAKI_EVENT_HAPTIC_INTENSITY;
	strength.intensity = Off;
	session_event_cb(&strength, NULL);
	Sleep(300);
	before = fake_ds5.rumbles;
	for(int i = 0; i < 20; i++, Sleep(10))
		haptics_frame_cb((uint8_t *)in, sizeof(in), NULL);
	ds5_check("vibration turned off on the PS5", fake_ds5.rumbles == before);

	g.test_pad_live = 0;
	Sleep(500);
	ds5_check("triggers let go at the end", ds5_got(off, off, 0) && !haptics_dev);
	CHIAKI_LOGI(&g.log, "[dualsense] done");
	PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
	return 0;
}
#endif

// The log line says where a crash happened, a dump says how it got there. Windows kept one of its own
// for the 1.3.9 crash only by chance, so the app writes its own next to the old logs, newest 3 kept.
#define CRASH_DUMPS_KEEP 3
typedef BOOL (WINAPI *MiniDumpWriteDumpFn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
	PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

static void crash_dump(EXCEPTION_POINTERS *info)
{
	HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll");
	MiniDumpWriteDumpFn write_dump = dbghelp ? (MiniDumpWriteDumpFn)(void *)GetProcAddress(dbghelp, "MiniDumpWriteDump") : NULL;
	if(!write_dump)
		return;
	wchar_t dir[MAX_PATH], path[MAX_PATH + 64];
	swprintf(dir, MAX_PATH, L"%ls\\eski loglar", g.data_dir);
	CreateDirectoryW(dir, NULL);
	keep_newest(dir, L"crash-*.dmp", CRASH_DUMPS_KEEP - 1);
	SYSTEMTIME t;
	GetLocalTime(&t);
	swprintf(path, MAX_PATH + 64, L"%ls\\crash-%04u-%02u-%02u_%02u%02u%02u.dmp", dir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if(file == INVALID_HANDLE_VALUE)
		return;
	MINIDUMP_EXCEPTION_INFORMATION exception = { GetCurrentThreadId(), info, FALSE };
	BOOL ok = write_dump(GetCurrentProcess(), GetCurrentProcessId(), file,
		MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules, &exception, NULL, NULL);
	CloseHandle(file);
	if(ok)
		CHIAKI_LOGE(&g.log, "Crash dump written: eski loglar\\crash-%04u-%02u-%02u_%02u%02u%02u.dmp", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	else
		DeleteFileW(path);
}

// A crash leaves no trace otherwise, and the log is the first thing to look at
static LONG WINAPI crash_log(EXCEPTION_POINTERS *info)
{
	// The file and offset say where it happened, which a bare address can't once the app is closed
	HMODULE module = NULL;
	char name[MAX_PATH] = "unknown";
	void *at = info->ExceptionRecord->ExceptionAddress;
	if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)at, &module))
	{
		GetModuleFileNameA(module, name, sizeof(name));
		const char *slash = strrchr(name, '\\');
		if(slash)
			memmove(name, slash + 1, strlen(slash));
	}
	CHIAKI_LOGE(&g.log, "Crash: code %#lx at %p (%s+%#llx, thread %lu)", info->ExceptionRecord->ExceptionCode, at, name,
			(unsigned long long)((uintptr_t)at - (uintptr_t)module), GetCurrentThreadId());
	crash_dump(info);
	return EXCEPTION_CONTINUE_SEARCH;
}

#ifdef PSSTREAM_TEST
static DWORD WINAPI test_drop_main(void *arg)
{
	(void)arg;
	Sleep(3000);
	// While a session runs, as only a running one can drop
	while(!g.session_live)
		Sleep(1);
	g.connected = 1;
	g.quit_reason = CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_DISCONNECTED;
	g.ended = 1;
	SetEvent(g.wake);
	return 0;
}

// This PC's Wi-Fi joins another network mid-session, then comes back, as the Wi-Fi of 2026-12-14 00:34
static DWORD WINAPI test_wifi_switch_main(void *arg)
{
	(void)arg;
	Sleep(1500);
	static const DOT11_MAC_ADDRESS home_ap = { 0xac, 0x12, 0x8e, 0xd2, 0xc6, 0x80 }, other_ap = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	DOT11_SSID home = { 4, "Home" }, other = { 5, "Other" };
	g.connected = 1;
	wifi_note_channel(home_ap, &home, 5, true);
	wifi_note_channel(home_ap, &home, 4, true);
	g.connected = 0;
	wifi_note_channel(other_ap, &other, 1, false);
	CHIAKI_LOGI(&g.log, "[wifi switch] other network flagged %d", g.wifi_other_net_at != 0);
	wifi_note_channel(home_ap, &home, 4, false);
	CHIAKI_LOGI(&g.log, "[wifi switch] flag after coming back %d", g.wifi_other_net_at != 0);
	PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
	return 0;
}

// A frame loss loop through LOOP_RESTART_WINDOWS warning windows in a row
static DWORD WINAPI test_loop_restart_main(void *arg)
{
	(void)arg;
	Sleep(2000);
	while(!g.session_live || !g.want_video)
		Sleep(1);
	g.last_rx = GetTickCount();
	g.connected = 1;
	Sleep(700);
	for(int i = 0; i < LOOP_RESTART_WINDOWS; i++)
	{
		g.last_rx = GetTickCount();
		g.session.stream_connection.frame_gaps += 22;
		g.session.stream_connection.frame_gaps3 += 20;
		ui.weak_checked_at = GetTickCount() - WEAK_WINDOW_MS;
		Sleep(700);
	}
	return 0;
}

// Video hidden on a connection with video, then the sound breaks up three times
static DWORD WINAPI test_hide_drops_main(void *arg)
{
	(void)arg;
	Sleep(2000);
	while(!g.session_live || !g.want_video)
		Sleep(1);
	g.last_rx = GetTickCount();
	g.connected = 1;
	g.want_video = 0;
	SetEvent(g.wake);
	Sleep(1500);
	g.last_rx = GetTickCount();
	InterlockedAdd(&g.audio_dropouts, 3);
	SetEvent(g.wake);
	return 0;
}
#endif

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
	(void)prev;
	(void)cmd;
	SetUnhandledExceptionFilter(crash_log);
	InitializeCriticalSection(&g.lock);
	InitializeCriticalSection(&g.pad_lock);
	InitializeCriticalSection(&g.sdl_lock);
	g.wifi_signal = WIFI_UNKNOWN;
	SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
	// Windows 11 slows down apps without a visible window (EcoQoS) and ignores their timer requests.
	// Audio only runs hidden in the tray, and that showed as sound gaps with no packet loss at all.
	PROCESS_POWER_THROTTLING_STATE throttle = { PROCESS_POWER_THROTTLING_CURRENT_VERSION,
		PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION, 0 };
	if(!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttle, sizeof(throttle)))
	{
		// Older Windows 10 doesn't know the timer flag
		throttle.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
		SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttle, sizeof(throttle));
	}

	int argc = 0;
	wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	bool start_in_tray = argc == 2 && wcscmp(argv[1], L"--tray") == 0;
	g.relaunched = argc == 2 && wcscmp(argv[1], L"--updated") == 0;
	if(argc == 2 && wcscmp(argv[1], L"--update-failed") == 0)
	{
		g.update_failed = 1;
		g.update_note = L"Güncelleme uygulanamadı, eski sürüm çalışıyor";
		g.update_note_at = GetTickCount();
	}
	if(g.relaunched)
	{
		g.update_note = L"Güncelleme tamamlandı";
		g.update_note_at = GetTickCount();
	}
	// A second copy would fight the first one for the PS5 and the hotkeys, so show the first instead
	bool alone = argc < 3 && !(argc == 2 && (wcscmp(argv[1], L"--audio-gap-test") == 0 || wcscmp(argv[1], L"--dualsense-test") == 0));
#ifdef PSSTREAM_TEST
	alone = alone && !GetEnvironmentVariableW(L"PSSTREAM_TEST_MANY", NULL, 0); // the app tests run side by side
#endif
	if(alone)
	{
		bool from_update = g.relaunched || g.update_failed;
		HANDLE single = CreateMutexW(NULL, FALSE, INSTANCE_MUTEX);
		bool taken = single && GetLastError() == ERROR_ALREADY_EXISTS;
		// Looked at only now, as the updater takes its mutex before it lets go of this one. The
		// update opens the app itself, so a copy started meanwhile just leaves.
		if(!from_update && update_running(0))
			return 0;
		// Such a copy can still hold the mutex for a moment when the updated app starts
		for(DWORD waited = 0; from_update && taken && waited < UPDATE_SINGLE_WAIT_MS; waited += 100)
		{
			CloseHandle(single);
			Sleep(100);
			single = CreateMutexW(NULL, FALSE, INSTANCE_MUTEX);
			taken = single && GetLastError() == ERROR_ALREADY_EXISTS;
		}
		g.single_instance = single;
		if(taken)
		{
			HWND first = FindWindowW(WINDOW_CLASS, NULL);
			if(first)
			{
				PostMessageW(first, WM_APP_TRAY, 0, WM_LBUTTONUP);
				SetForegroundWindow(first);
			}
			return 0;
		}
	}

	wchar_t dir[MAX_PATH];
	SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, dir);
	wcsncat(dir, L"\\PSStream", MAX_PATH - wcslen(dir) - 1);
	CreateDirectoryW(dir, NULL);
#ifdef PSSTREAM_TEST
	GetEnvironmentVariableW(L"PSSTREAM_TEST_DIR", dir, MAX_PATH);
#endif
	wcscpy(g.data_dir, dir);
	swprintf(g.config_path, MAX_PATH, L"%ls\\config.ini", dir);
	log_open(false);
	chiaki_log_init(&g.log, CHIAKI_LOG_ALL & ~CHIAKI_LOG_VERBOSE & ~CHIAKI_LOG_DEBUG, log_cb, NULL);
	CHIAKI_LOGI(&g.log, "==== Steadcast %s started%s ====", APP_VERSION, g.relaunched ? " after an update" : "");

	chiaki_lib_init();
	curl_global_init(CURL_GLOBAL_DEFAULT);
	SDL_SetMainReady();
	SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
	SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
	SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
	if(SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		CHIAKI_LOGE(&g.log, "SDL audio failed: %s", SDL_GetError());
	config_load();
	char lang[8];
	config_get("lang", lang, sizeof(lang));
	lang_english = strcmp(lang, "en") == 0;

	g.dpi = GetDpiForSystem();
#ifdef PSSTREAM_TEST
	wchar_t test_dpi[8];
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_DPI", test_dpi, 8))
		g.dpi = wcstol(test_dpi, NULL, 10);
#endif
	// A small laptop at high scaling can't fit the window, and buttons below the screen can't be pressed
	RECT work, frame = { 0, 0, 100, 100 };
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
	AdjustWindowRect(&frame, WS_OVERLAPPED | WS_CAPTION, FALSE);
	int room_w = (work.right - work.left) - ((frame.right - frame.left) - 100);
	int room_h = (work.bottom - work.top) - ((frame.bottom - frame.top) - 100);
	if(S(UI_H) > room_h)
		g.dpi = MulDiv(g.dpi, room_h, S(UI_H));
	if(S(UI_W) > room_w)
		g.dpi = MulDiv(g.dpi, room_w, S(UI_W));
	g.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
	g.video_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
	wcscpy(g.status, g.paired ? L"Kapalı. Başlamak için Ses veya Görüntü'de Aç'a bas" : L"Başlamadan önce PS5'i bir kere eşleştirmen gerekiyor");

	ui_create(inst);
	show_page(g.paired ? PAGE_PLAY : PAGE_PAIR);
	// Shown once to everyone, new or updated, as soon as the window is on screen
	ui.tour_pending = config_int("tour_seen", 0, 0, 1000) < TOUR_VERSION && !g.test_hidden;
	g.started_at = GetTickCount();
	if(g.relaunched)
		config_set_int("update_fails", 0);
	else if(g.update_failed)
		config_set_int("update_fails", config_int("update_fails", 0, 0, 100) + 1);
	if(!hotkeys_register(&g.settings))
		wcscpy(g.status, L"Bir kısayol başka programda kullanılıyor, Ayarlar'dan değiştir");
	ui_frame();
#ifdef PSSTREAM_TEST
	// Checks that a crash leaves its log line and dump
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_CRASH", NULL, 0))
		*(volatile int *)NULL = 0;
	// A connection that drops mid-game, as when the router moves its Wi-Fi channel
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_DROP", NULL, 0))
		CloseHandle(CreateThread(NULL, 0, test_drop_main, NULL, 0, NULL));
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_WIFI_SWITCH", NULL, 0))
		CloseHandle(CreateThread(NULL, 0, test_wifi_switch_main, NULL, 0, NULL));
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_LOOP_RESTART", NULL, 0))
		CloseHandle(CreateThread(NULL, 0, test_loop_restart_main, NULL, 0, NULL));
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_HIDE_DROPS", NULL, 0))
		CloseHandle(CreateThread(NULL, 0, test_hide_drops_main, NULL, 0, NULL));
#endif
	if(!g.host[0])
		find_ps5();
#ifdef PSSTREAM_TEST
	// Test copies only ever ask a local stand-in for GitHub
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_UPDATE_API", NULL, 0))
#endif
	CloseHandle(CreateThread(NULL, 0, update_check_main, NULL, 0, NULL));
	CloseHandle(CreateThread(NULL, 0, update_cleanup_main, NULL, 0, NULL));

	LPTHREAD_START_ROUTINE thread_main = worker_main;
	void *thread_arg = NULL;
	HANDLE test_thread = NULL;
#ifdef PSSTREAM_TEST
	if(argc == 3 && wcscmp(argv[1], L"--demo") == 0)
	{
		g.test_hidden = !GetEnvironmentVariableW(L"PSSTREAM_TEST_SHOW_VIDEO", NULL, 0);
		thread_main = demo_main;
		thread_arg = argv[2];
	}
	else if(argc == 2 && wcscmp(argv[1], L"--audio-gap-test") == 0)
	{
		g.test_hidden = true;
		thread_main = audio_gap_test_main;
	}
	else if(argc == 2 && wcscmp(argv[1], L"--dualsense-test") == 0)
	{
		g.test_hidden = true;
		thread_main = ds5_test_main;
	}
	else if(argc == 3 && wcscmp(argv[1], L"--ui-test") == 0)
	{
		g.test_hidden = true;
		test_thread = CreateThread(NULL, 0, ui_test_main, argv[2], 0, NULL);
	}
#endif
	(void)test_thread;
	HANDLE worker = CreateThread(NULL, 0, thread_main, thread_arg, 0, NULL);
	HANDLE gamepad_thread = CreateThread(NULL, 0, gamepad_main, NULL, 0, NULL);
	bool autostart = !g.test_hidden;
#ifdef PSSTREAM_TEST
	autostart = autostart || GetEnvironmentVariableW(L"PSSTREAM_TEST_AUTOSTART", NULL, 0) != 0;
#endif
	if(autostart && g.paired && g.host[0] && g.settings.autostart_audio)
	{
		g.want_audio = 1;
		// Opens the way it was last left. Starting with sound only and turning video on seconds later
		// meant a second connection, and the PS5 refuses that as "in use" for about 9 s.
		// Started hidden with Windows, a video window popping up would be a surprise.
		g.want_video = !start_in_tray && config_int("autostart_video", 0, 0, 1);
		SetEvent(g.wake);
	}

	if(!g.test_hidden)
	{
		if(start_in_tray)
			tray_enter();
		else
			ShowWindow(g.hwnd, show);
	}
	// The window is up, so the version that started this one can go
	if(g.relaunched)
	{
		HANDLE updated = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"PSStreamUpdated");
		if(updated)
		{
			SetEvent(updated);
			CloseHandle(updated);
		}
		SetForegroundWindow(g.hwnd);
	}
	MSG msg;
	while(GetMessageW(&msg, NULL, 0, 0) > 0)
	{
		// While assigning a hotkey, keys like Esc and Tab must reach the window instead of the dialog logic
		bool own_key = msg.message == WM_KEYDOWN && (msg.hwnd == g.hwnd || msg.wParam == VK_TAB);
		if(own_key && msg.hwnd != g.hwnd && !ui.capturing && !ui.tour && !g.update_busy && focus_key((int)msg.wParam))
			continue;
		if(!own_key && !ui.capturing && !ui.tour && !g.update_busy && IsDialogMessageW(g.hwnd, &msg))
			continue;
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}

	// So a log that ends here reads as closed on purpose, not as a crash
	CHIAKI_LOGI(&g.log, "App closing%s", g.update_restart ? " for an update" : "");
	g.quit = 1;
	SetEvent(g.wake);
	// Stopping tells the PS5 we left. If that hangs, leave anyway instead of tearing SDL down under it
	if(WaitForSingleObject(worker, 10000) != WAIT_OBJECT_0)
	{
		if(g.update_restart)
			update_finish();
		ExitProcess(0);
	}
	for(int i = 0; i < 40 && g.fix_running; i++)
		Sleep(50); // a pad being written to is started anew first
	WaitForSingleObject(gamepad_thread, 2000);
	SDL_Quit();
	curl_global_cleanup();
	if(g.update_restart)
		update_finish();
	log_close();
	return 0;
}
