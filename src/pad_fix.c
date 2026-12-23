// Stick drift, two ways. Included by main.c.
//
// 1. In the app: the sticks are measured while let go, and what they read then is taken off everything
//    they send. Nothing changes in the pad, so it can be undone at any time and works with every pad.
// 2. In the pad: a DualSense on a cable takes a new middle for its sticks and keeps it, also on the PS5.
//    The commands and their order come from DualShock Calibration GUI by the_al and contributors,
//    https://github.com/dualshock-tools/dualshock-tools.github.io, under the MIT license:
//
// Copyright (c) 2024 the_al
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

// ---------- in the app ----------

#define DRIFT_MEASURE_MS 3000
#define DRIFT_MAX 9000 // further out than this isn't drift but a hand, or a broken stick
#define DRIFT_SPREAD_MAX 2500 // so is one that moves this much meanwhile

typedef struct { int center[4]; } PadDrift; // left x, y, right x, y
static PadDrift pad_drift[PAD_MAX];

static void drift_key(SDL_GameController *pad, char *key, size_t size)
{
	char guid[33];
	SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(SDL_GameControllerGetJoystick(pad)), guid, sizeof(guid));
	snprintf(key, size, "drift_%s", guid);
}

static void drift_load(int i, SDL_GameController *pad)
{
	char key[48], value[64] = "";
	int c[4];
	memset(&pad_drift[i], 0, sizeof(pad_drift[i]));
	drift_key(pad, key, sizeof(key));
	config_read(L"gamepad", key, value, sizeof(value));
	if(sscanf(value, "%d,%d,%d,%d", &c[0], &c[1], &c[2], &c[3]) != 4)
		return;
	for(int k = 0; k < 4; k++)
		if(abs(c[k]) > DRIFT_MAX)
			return;
	memcpy(pad_drift[i].center, c, sizeof(c));
}

static void drift_save(int i, SDL_GameController *pad)
{
	char key[48], value[64];
	const int *c = pad_drift[i].center;
	drift_key(pad, key, sizeof(key));
	snprintf(value, sizeof(value), "%d,%d,%d,%d", c[0], c[1], c[2], c[3]);
	config_write(L"gamepad", key, value);
}

// Each side of the middle is stretched on its own, so both ends stay full
static int drift_apply(int v, int center)
{
	if(!center)
		return v;
	int out = v >= center ? (int)((long long)(v - center) * 32767 / (32767 - center)) : (int)((long long)(v - center) * 32767 / (32768 + center));
	return out > 32767 ? 32767 : out < -32767 ? -32767 : out;
}

static void pad_axes(SDL_GameController *pad, int *v)
{
	static const SDL_GameControllerAxis axes[4] = { SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY, SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY };
	for(int k = 0; k < 4; k++)
		v[k] = SDL_GameControllerGetAxis(pad, axes[k]);
}

enum { DRIFT_IDLE, DRIFT_ASKED, DRIFT_MEASURING, DRIFT_CLEAR };

// Called at every poll. Measures every pad that's there, as they act as one.
static void drift_update(SDL_GameController **pads)
{
	static DWORD since;
	static int n, low[PAD_MAX][4], high[PAD_MAX][4];
	static long long sum[PAD_MAX][4];
	if(InterlockedCompareExchange(&g.drift, DRIFT_IDLE, DRIFT_CLEAR) == DRIFT_CLEAR)
	{
		for(int i = 0; i < PAD_MAX; i++)
			if(pads[i])
			{
				memset(&pad_drift[i], 0, sizeof(pad_drift[i]));
				drift_save(i, pads[i]);
			}
		CHIAKI_LOGI(&g.log, "Drift correction taken off");
		set_status(L"Drift düzeltmesi kaldırıldı");
	}
	if(InterlockedCompareExchange(&g.drift, DRIFT_MEASURING, DRIFT_ASKED) == DRIFT_ASKED)
	{
		since = GetTickCount();
		n = 0;
		memset(sum, 0, sizeof(sum));
	}
	if(g.drift != DRIFT_MEASURING)
		return;
	for(int i = 0; i < PAD_MAX; i++)
	{
		if(!pads[i])
			continue;
		int v[4];
		pad_axes(pads[i], v);
		for(int k = 0; k < 4; k++)
		{
			sum[i][k] += v[k];
			low[i][k] = !n || v[k] < low[i][k] ? v[k] : low[i][k];
			high[i][k] = !n || v[k] > high[i][k] ? v[k] : high[i][k];
		}
	}
	n++;
	if(GetTickCount() - since < DRIFT_MEASURE_MS)
		return;
	bool ok = true, any = false;
	int spread = 0;
	for(int i = 0; i < PAD_MAX; i++)
		for(int k = 0; k < 4 && pads[i]; k++)
		{
			any = true;
			ok = ok && abs((int)(sum[i][k] / n)) <= DRIFT_MAX && high[i][k] - low[i][k] <= DRIFT_SPREAD_MAX;
			spread = high[i][k] - low[i][k] > spread ? high[i][k] - low[i][k] : spread;
		}
	if(!ok || !any)
	{
		CHIAKI_LOGI(&g.log, "Drift not measured: the sticks moved or rest too far out");
		set_status(L"Ölçülemedi: analoglar oynadı ya da çok kaymış. Kolu masaya koy, dokunmadan tekrar dene");
	}
	else
	{
		for(int i = 0; i < PAD_MAX; i++)
			if(pads[i])
			{
				for(int k = 0; k < 4; k++)
					pad_drift[i].center[k] = (int)(sum[i][k] / n);
				drift_save(i, pads[i]);
				CHIAKI_LOGI(&g.log, "Drift measured: left %d, %d, right %d, %d, moving by %d at most", pad_drift[i].center[0], pad_drift[i].center[1],
						pad_drift[i].center[2], pad_drift[i].center[3], spread);
			}
		// The dead zone has to cover what still trembles, half to each side, and a little more
		int need = spread * 50 / 32767 + 2;
		if(settings_get().pad_dead < need)
		{
			EnterCriticalSection(&g.lock);
			g.settings.pad_dead = need;
			LeaveCriticalSection(&g.lock);
			config_set_int("pad_dead", need);
			InterlockedExchange(&g.settings_moved, 1);
		}
		set_status(L"Drift ölçüldü ve düzeltildi. Kolun içinde bir şey değişmedi");
	}
	InterlockedExchange(&g.drift, DRIFT_IDLE);
}

// How far the first pad's sticks rest from their middle, in percent, as corrected
static void drift_show(SDL_GameController **pads)
{
	int left = 0, right = 0;
	for(int i = PAD_MAX - 1; i >= 0; i--)
		if(pads[i])
		{
			const int *c = pad_drift[i].center;
			left = (int)(sqrt((double)c[0] * c[0] + (double)c[1] * c[1]) * 100 / 32767 + 0.5);
			right = (int)(sqrt((double)c[2] * c[2] + (double)c[3] * c[3]) * 100 / 32767 + 0.5);
		}
	g.drift_left = left;
	g.drift_right = right;
}

// ---------- in the pad ----------

enum { FIX_NONE, FIX_WARN, FIX_WORKING, FIX_CORNER, FIX_TRY, FIX_SAVED, FIX_RESTORED, FIX_FAILED };
enum { FIX_ANSWER_NONE, FIX_ANSWER_GO, FIX_ANSWER_CANCEL };
#define FIX_CORNERS 4
#define FIX_REPORT 64
#define FIX_VALUES 12 // what the pad holds for its sticks' ends and middles, 16 bits each

static SDL_hid_device *fix_dev;
static char fix_serial[64];
#ifdef PSSTREAM_TEST
static bool (*fake_pad_ask)(const Uint8 *sent, int n, Uint8 *reply); // stands in for the pad
#endif

// Sends one command and, with `reply`, reads the report that answers it
static bool fix_ask(const Uint8 *command, int n, Uint8 answer, Uint8 *reply)
{
	Uint8 data[FIX_REPORT] = { 0 };
	memcpy(data, command, n);
#ifdef PSSTREAM_TEST
	if(fake_pad_ask)
		return fake_pad_ask(command, n, reply);
#endif
	if(!fix_dev || (n > 1 && SDL_hid_send_feature_report(fix_dev, data, sizeof(data)) < 0))
		return false;
	if(!reply)
		return true;
	Sleep(100);
	memset(reply, 0, FIX_REPORT);
	reply[0] = answer;
	return SDL_hid_get_feature_report(fix_dev, reply, FIX_REPORT) > 4 && reply[0] == answer;
}

static bool fix_calibrate(Uint8 what, Uint8 result)
{
	const Uint8 command[] = { 0x82, what, 1, 1 }; // the last 1 is the middle; 2 would be the range, which is left alone
	Uint8 r[FIX_REPORT];
	return fix_ask(command, sizeof(command), 0x83, r) && r[1] == 1 && r[2] == 1 && r[3] == result;
}

static bool fix_values_get(Uint8 *values)
{
	const Uint8 command[] = { 0x80, 12, 2 };
	Uint8 r[FIX_REPORT];
	if(!fix_ask(command, sizeof(command), 0x81, r) || r[1] != 12 || (r[2] != 2 && r[2] != 4) || r[3] != 2)
		return false;
	memcpy(values, r + 4, FIX_VALUES * 2);
	return true;
}

static bool fix_values_set(const Uint8 *values)
{
	Uint8 command[3 + FIX_VALUES * 2] = { 0x80, 12, 1 };
	memcpy(command + 3, values, FIX_VALUES * 2);
	return fix_ask(command, sizeof(command), 0, NULL);
}

// Opens the pad's memory for writing, which is what keeps the new values, and closes it again
static bool fix_store(void)
{
	const Uint8 unlock[] = { 0x80, 3, 2, 101, 50, 64, 12 }, lock[] = { 0x80, 3, 1 };
	Uint8 r[FIX_REPORT];
	bool opened = fix_ask(unlock, sizeof(unlock), 0x81, r);
	Sleep(50);
	// Closed whatever came of the first, so it's never left open
	bool closed = fix_ask(lock, sizeof(lock), 0x81, r);
	return opened && closed;
}

// Starts the pad anew, which brings back what it had stored
static void fix_restart_pad(void)
{
	const Uint8 command[] = { 0x80, 1, 1 };
	fix_ask(command, sizeof(command), 0, NULL);
}

// The one DualSense on a cable. More than one would leave it open which is meant.
static const wchar_t *fix_open(void)
{
#ifdef PSSTREAM_TEST
	if(fake_pad_ask)
	{
		strcpy(fix_serial, "test");
		return NULL;
	}
#endif
	SDL_hid_device_info *list = SDL_hid_enumerate(0x054c, 0x0ce6);
	const SDL_hid_device_info *found = NULL;
	int count = 0, wireless = 0;
	for(const SDL_hid_device_info *d = list; d; d = d->next)
	{
		if(d->usage_page != 1 || d->usage != 5)
			continue;
		if(d->interface_number < 0) // only USB has them
			wireless++;
		else
		{
			found = d;
			count++;
		}
	}
	const wchar_t *error = count > 1 ? L"Birden fazla DualSense takılı. Yalnızca ayarlayacağını bırak"
		: !count ? (wireless ? L"DualSense'i USB kablosuyla tak. Bluetooth'tan yazılamaz" : L"Kabloyla bağlı bir DualSense bulunamadı") : NULL;
	if(!error)
	{
		snprintf(fix_serial, sizeof(fix_serial), "%ls", found->serial_number ? found->serial_number : L"");
		for(char *c = fix_serial; *c; c++)
			if(!isalnum((unsigned char)*c))
				*c = '-';
		fix_dev = SDL_hid_open_path(found->path, 0);
		if(!fix_dev || !fix_serial[0])
			error = L"Kol açılamadı. Başka bir kol programı açıksa kapat";
	}
	SDL_hid_free_enumeration(list);
	return error;
}

static void fix_close(void)
{
	if(fix_dev)
		SDL_hid_close(fix_dev);
	fix_dev = NULL;
}

// A copy answers some of these commands with nonsense, and the first firmwares keep their values elsewhere
static const wchar_t *fix_check(Uint8 *values)
{
	const Uint8 ask = 0x20;
	Uint8 r[FIX_REPORT];
	SYSTEMTIME now;
	GetLocalTime(&now);
	if(!fix_ask(&ask, 1, 0x20, r))
		return L"Kol cevap vermiyor";
	char date[12] = "";
	memcpy(date, r + 1, 11);
	int year = atoi(date + 7);
	CHIAKI_LOGI(&g.log, "DualSense firmware built %s", date);
	if(year > 0 && year < 2022)
		return L"Bu kolun yazılımı çok eski. Önce Sony'nin aracıyla veya PS5'te güncelle";
	if(year < 2022 || year > now.wYear || !fix_values_get(values))
		return L"Bu kol orijinal bir DualSense gibi cevap vermiyor, ona yazmak güvenli değil";
	return NULL;
}

static bool fix_backup_read(Uint8 *values)
{
	char key[80], hex[FIX_VALUES * 4 + 1] = "";
	snprintf(key, sizeof(key), "backup_%s", fix_serial);
	config_read(L"gamepad", key, hex, sizeof(hex));
	return hex_decode(hex, values, FIX_VALUES * 2);
}

// The first one is what the pad came with, so it's never written over
static bool fix_backup_keep(const Uint8 *values)
{
	Uint8 there[FIX_VALUES * 2];
	if(fix_backup_read(there))
		return true;
	char key[80], hex[FIX_VALUES * 4 + 1];
	snprintf(key, sizeof(key), "backup_%s", fix_serial);
	hex_encode(values, FIX_VALUES * 2, hex);
	config_write(L"gamepad", key, hex);
	return fix_backup_read(there) && memcmp(there, values, sizeof(there)) == 0;
}

static void fix_say(LONG state)
{
	InterlockedExchange(&g.fix_state, state);
	PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
}

static bool fix_wait(LONG state)
{
	InterlockedExchange(&g.fix_answer, FIX_ANSWER_NONE);
	fix_say(state);
	while(!g.quit && !g.fix_answer)
		Sleep(50);
	LONG answer = InterlockedExchange(&g.fix_answer, FIX_ANSWER_NONE);
	return answer == FIX_ANSWER_GO && !g.quit;
}

static const wchar_t *fix_run(bool restore, bool *cancelled)
{
	Uint8 before[FIX_VALUES * 2], after[FIX_VALUES * 2];
	const wchar_t *error = fix_open();
	if(!error)
		error = fix_check(before);
	if(error)
		return error;
	if(restore)
	{
		if(!fix_backup_read(after))
			return L"Bu kol için saklanmış eski ayar yok";
		if(!fix_values_set(after) || !fix_store() || !fix_values_get(before) || memcmp(before, after, sizeof(after)) != 0)
			return L"Eski ayar yazılamadı. Kabloyu çıkarıp tak ve tekrar dene";
		return NULL;
	}
	if(!fix_backup_keep(before))
		return L"Eski ayar yedeklenemedi, bu yüzden kola bir şey yazılmadı";
	CHIAKI_LOGI(&g.log, "Writing to the DualSense: its old values are kept");
	bool ok = fix_calibrate(1, 1);
	for(int corner = 0; corner < FIX_CORNERS && ok && !*cancelled; corner++)
	{
		g.fix_corner = corner;
		*cancelled = !fix_wait(FIX_CORNER);
		if(*cancelled)
			break;
		fix_say(FIX_WORKING);
		Sleep(150);
		ok = fix_calibrate(3, 1);
	}
	if(ok && !*cancelled)
	{
		Sleep(500);
		ok = fix_calibrate(2, 2) && fix_values_get(after);
	}
	if(ok && !*cancelled)
	{
		// The pad works with the new middle already, but forgets it when it's switched off
		*cancelled = !fix_wait(FIX_TRY);
		if(!*cancelled)
		{
			fix_say(FIX_WORKING);
			Uint8 stored[FIX_VALUES * 2];
			ok = fix_store() && fix_values_get(stored) && memcmp(stored, after, sizeof(after)) == 0;
			if(ok)
				return NULL;
			return L"Kola yazılamadı. Kabloyu çıkarıp tak. Analoglar bozuksa Eski ayara dön'e bas";
		}
	}
	fix_restart_pad();
	return *cancelled ? NULL : L"Kol ayarı kabul etmedi. Eski ayarıyla yeniden başlatıldı, bir şey değişmedi";
}

static DWORD WINAPI fix_main(void *arg)
{
	bool restore = arg != NULL, cancelled = false;
	fix_say(FIX_WORKING);
	g.fix_error = fix_run(restore, &cancelled);
	fix_close();
	CHIAKI_LOGI(&g.log, "DualSense %s", g.fix_error ? "not written, or not wholly" : cancelled ? "left as it was" : restore ? "has its old values again" : "has its new middle");
	// The app's own correction was for the old middle
	if(!g.fix_error && !cancelled)
		InterlockedExchange(&g.drift, DRIFT_CLEAR);
	InterlockedExchange(&g.fix_running, 0);
	fix_say(g.fix_error ? FIX_FAILED : cancelled ? FIX_NONE : restore ? FIX_RESTORED : FIX_SAVED);
	return 0;
}

static void fix_start(bool restore)
{
	if(InterlockedExchange(&g.fix_running, 1))
		return;
	HANDLE thread = CreateThread(NULL, 0, fix_main, restore ? &fix_dev : NULL, 0, NULL);
	if(thread)
		CloseHandle(thread);
	else
		InterlockedExchange(&g.fix_running, 0);
}
