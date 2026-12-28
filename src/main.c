// Steadcast: PS5 Remote Play client with independently switchable audio and video.
// Linked against chiaki-lib, so the combined work is AGPL-3.0 (see chiaki-ng's COPYING).

#define SDL_MAIN_HANDLED
#ifndef UNICODE
#define UNICODE
#endif
#define COBJMACROS
#define _UNICODE
#undef WINVER
#undef _WIN32_WINNT
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00

#include <chiaki/base64.h>
#include <chiaki/common.h>
#include <chiaki/controller.h>
#include <chiaki/discovery.h>
#include <chiaki/ffmpegdecoder.h>
#include <chiaki/log.h>
#include <chiaki/opusdecoder.h>
#include <chiaki/regist.h>
#include <chiaki/session.h>

#include <SDL.h>
#include <SDL_syswm.h>
#include <curl/curl.h>
#include <json-c/json.h>
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/log.h>
#include <libavcodec/avcodec.h>
#include <d3d11_1.h>
#include <dxgi.h>

#include <windows.h>
#include <bcrypt.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <wlanapi.h>
#define Off UiaOff // uiautomationcore.h clashes with an enum from the Wi-Fi headers
#include <uiautomation.h>
#undef Off

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Below this rate we are outside what chiaki-ng offers, so a console that refuses to start
// gets a second try with it.
#define APP_VERSION "2.1.1"
#define UPDATE_RECHECK_MS (6 * 60 * 60 * 1000)
#define UPDATE_TRIES 6
#define UPDATE_RETRY_MS 20000
// New versions install themselves, but never in the middle of a game: only this soon after the
// app opens, or once audio and video are both off. A version that failed this often waits for Update.
#define UPDATE_AUTO_GRACE_MS 120000
#define UPDATE_AUTO_MAX_FAILS 3
#define UPDATE_DOWNLOAD_PREFIX "https://github.com/Warhead500metalmonster/ps-stream/releases/download/"
#define RELEASES_URL L"https://github.com/Warhead500metalmonster/ps-stream/releases/latest"
#define REPO_URL L"https://github.com/Warhead500metalmonster/ps-stream"
#define UPDATE_API_URL "https://api.github.com/repos/Warhead500metalmonster/ps-stream/releases/latest"
#define LOG_MAX_BYTES (5 * 1024 * 1024)
#define LOG_ARCHIVE_KEEP 12 // about a month of play, 60 MB
#define RETRY_MAX_MS 15000
#define RETRY_FAST_MS 2000
#define RETRY_FAST_WINDOW_MS 60000
#define PROBE_DELAY_MS 200
#define PROBE_SLOW_DELAY_MS 5000
#define PROBE_SLOW_AFTER_MS 300000
// A resting PS5 answers the search at once, so without this the checks ran about 5 times a second,
// each with a broadcast. Waking takes 10 s or more anyway.
#define PROBE_STANDBY_DELAY_MS 1000
// Asking every address on the network for the PS5 makes Windows send an ARP broadcast for each.
// All 254 at once was a burst of hundreds of broadcasts, slow on Wi-Fi and seen as an attack by some
// routers, which then cut the PC off. So the search asks a few at a time, starts only after the
// usual ways failed for a while, and rests after asking them all.
#define SWEEP_AFTER_PROBES 20
#define SWEEP_REST_MS 600000
#define SWEEP_SLOW_PER_ROUND 4
#define SWEEP_FAST_PER_ROUND 8
#define SWEEP_GAP_MS 10
#define PROBE_TIMEOUT_MS 800
#define PROBE_AGAIN_MS 400
#define PROBE_LONG_TIMEOUT_MS 3000
#define PROBES_PER_LONG_WAIT 5
#define WAKE_REPEAT_MS 30000
#define WAKE_MAX_TRIES 3
#define REGIST_TRIES 6
#define REGIST_RETRY_MS 1000
#define TIMER_REGIST_RETRY 3
#define STATS_LOG_EVERY 15
#define SAFE_KBPS 2000
#define RES_MIN 1
#define RETRY_MS 5000
// Audio waits for this much backlog before playing; each dropout raises it, quiet minutes lower it.
// Real sessions had sound arrive with 150 to 300 ms gaps and no loss at all, several times a minute,
// and a buffer held to 100 ms dropped out at every one. Up to 300 ms covers most of them; on Wi-Fi
// that doesn't need it, the buffer stays small.
// Not under 80, up to 1.6.1 it was 30: with PC and PS5 both on cable, gaps of 45 to 80 ms still came all the
// time, and 3 dropped out in the first 6 minutes of a session on 2026-12-22. In the test after it, 4 dropouts
// in 4 minutes became none, with the sound 12 ms further behind.
#define AUDIO_TARGET_MIN_MS 80
#define AUDIO_TARGET_MAX_MS 300
// With video off, the picture is on the TV and only the sound comes to the PC, so it can trail a
// little more. Real audio-only sessions had sound arrive in 0.5 to 1.4 s pieces; the user chose
// half a second over the dropouts. A Max delay set below the default still wins.
#define AUDIO_ONLY_TARGET_MAX_MS 500
// With video on and the Max delay setting left at its default, the buffer can grow this far. In the
// GTA 6 sessions of 2026-11-19 sound arrived after 300 to 400 ms gaps several times a minute, past
// the 266 ms the default allowed, so it dropped out and then threw away the burst that followed.
// It only grows this far on Wi-Fi that has such gaps, and shrinks again in quiet minutes.
#define AUDIO_VIDEO_TARGET_MAX_MS 400
#define AUDIO_VIDEO_BACKLOG_MAX_MS 650
#define AUDIO_TARGET_STEP_MS 10
// One step down per this long without a dropout. A step a minute kept a single 625 ms gap on
// 2026-12-05 as 400 ms of delay for 25 minutes, and the next session started with it too.
#define AUDIO_TARGET_DECAY_MS 20000
// But not under the gaps that keep coming. A wired PC and PS5 on 2026-12-22 had 45 to 80 ms ones all the
// time: the buffer went down to 35 ms between them, and 17 of them got through in 14 minutes. The longest
// gap of each half minute is kept, and the second longest of those counts, so a single one changes nothing.
#define AUDIO_HOLD_PART_MS 30000
#define AUDIO_HOLD_PARTS 8
#define AUDIO_HOLD_GAP_MAX_MS 100
#define AUDIO_HOLD_SLACK_MS 20
// Only a gap that comes again within this long grows the buffer all the way to it, as in GTA 6 where
// they came every few seconds. A single one grows it a little; on 2026-12-05 one gap took it from 157
// to 400 ms although the Wi-Fi stayed fine before and after.
#define AUDIO_REPEAT_MS 120000
#define AUDIO_SINGLE_GROW_MS 60
// A session starts with at most this much, whatever the last one ended with
#define AUDIO_START_MAX_MS 200
// Sound held back in a Wi-Fi gap arrives all at once when it ends. Played in full, a 625 ms gap left
// the sound 575 ms behind for good in game sound that never goes quiet. Shortly after a dropout, a
// backlog this much past the buffer is cut down at once: one jump right after the gap's own silence.
#define AUDIO_BURST_WINDOW_MS 3000
#define AUDIO_BURST_SLACK_MS 100
// Sound can also pile up without a dropout, as when the sound device opens late. Under the limit nothing
// took that away in a game that never goes quiet, and the sound stayed up to 0.65 s behind for good. A backlog
// that never went below this much past the buffer for so long is caught up by playing faster.
#define AUDIO_STUCK_SLACK_MS 120
#define AUDIO_STUCK_MS 4000
// The "Max delay" setting: a backlog past it is thrown away, and the buffer grows to two thirds of it
#define AUDIO_BUFFER_DEFAULT_MS 400
// The PS5 sends sound in bursts for the first seconds of a stream: across real sessions, half of the
// first dropouts came in the first 3 s. Until then the buffer is as large as the buffer setting, up to
// 150 ms, with twice the setting before a backlog is thrown away.
#define AUDIO_WARMUP_MS 8000
#define AUDIO_WARMUP_TARGET_MS 150
// Afterwards the extra backlog is played away by skipping a 10 ms piece of near silence now and then,
// so the sound doesn't stay further behind the picture than it needs to
#define AUDIO_DRAIN_SLACK_MS 20
#define AUDIO_DRAIN_GAP_MS 100
// After a dropout play again once this much is in, like chiaki does, instead of going quiet a whole
// buffer longer while it refills. Lost packets never come back, so the old wait was silence every time.
#define AUDIO_RESUME_MS 50
#define AUDIO_QUIET_PEAK 1000
#define RECONNECT_MS 1500
// The PS5 sends sound a hundred times a second, silence included. Nothing at all for this long means
// it dropped the stream without saying so, and only a new connection brings it back. Of all silences from
// 2026-11-27 to 12-22 the longest that ended by itself took 7.9 s; the 7 that reached 15 s never did.
#define STALL_MS 10000
#define AUDIO_REOPEN_MS 2000
#define AUDIO_CHOSEN_LOOK_MS 3000
#define AUDIO_SLOW_BELOW_MS 40
// How far over the limit a backlog may be and still be caught up by playing faster
#define AUDIO_FAST_MAX_MS 250
#define IN_USE_QUIET_MS 15000
// The PS5 frees Remote Play 6 to 8 s after our own last connection. Asking every second instead of
// every two gets back in up to a second sooner.
#define RETRY_IN_USE_MS 1000
// After "Server shutting down" the PS5's Remote Play server stays up a few more seconds. Trying
// then got "in use" or hung for up to 51 s; when the PS5 stayed on it took 12 s or more anyway.
#define RETRY_AFTER_SHUTDOWN_MS 6000
// With "Auto reconnect" off a dropped connection is still tried again for this long. On 2026-12-05 the
// router moved its Wi-Fi channel mid-game, the PS5 hung up, and the user had to start it again by hand.
// A PS5 that was turned off isn't brought back.
#define DROP_RETRY_MS 60000
// Hiding the video keeps its connection, but the PS5 still sends the full picture. On 2026-12-07 the
// user hid it 6 s after connecting at 720p and the sound broke up and fell a second behind on Wi-Fi
// that carries sound-only at 2 Mbps fine. This many dropouts within a minute of hidden video
// connect again with sound only.
#define HIDDEN_LIGHTEN_DROPS 3
#define HIDDEN_LIGHTEN_WINDOW_MS 60000

#define PSN_CLIENT_ID "ba495a24-818c-472b-b12d-ff231c1b5745"
#define PSN_CLIENT_ID_W L"ba495a24-818c-472b-b12d-ff231c1b5745"
#define PSN_CLIENT_SECRET "mvaiZkRsAsI1IBkY"
#define PSN_TOKEN_URL "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token"
#define PSN_REDIRECT_URL "https://remoteplay.dl.playstation.net/remoteplay/redirect"
#define PSN_LOGIN_URL L"https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?service_entity=urn:service-entity:psn&response_type=code&client_id=" \
	PSN_CLIENT_ID_W L"&redirect_uri=https://remoteplay.dl.playstation.net/remoteplay/redirect&scope=psn:clientapp%20referenceDataService:countryConfig.read%20pushNotification:webSocket.desktop.connect%20sessionManager:remotePlaySession.system.update&request_locale=en_US&ui=pr&service_logo=ps&layout_type=popup&smcid=remoteplay&prompt=always&PlatformPrivacyWs1=minimal&"
#define PSN_SCOPE "psn:clientapp%20referenceDataService:countryConfig.read%20pushNotification:webSocket.desktop.connect%20sessionManager:remotePlaySession.system.update"
#define LOGIN_TIMEOUT_MS (10 * 60 * 1000)

enum {
	ID_HOST = 100, ID_ACCOUNT, ID_PIN,
	HOTKEY_AUDIO = 1, HOTKEY_VIDEO, HOTKEY_MUTE, HOTKEY_MINI,
	WM_APP_STATUS = WM_APP + 1, WM_APP_VIDEO_CLOSED, WM_APP_PAIRED, WM_APP_ALL_OFF, WM_APP_TEST_SHOT, WM_APP_LOGIN, WM_APP_TRAY, WM_APP_HOST_CHANGED
};

enum { PAGE_PLAY, PAGE_SETTINGS, PAGE_PAIR, PAGE_PAD, PAGE_COUNT };

typedef struct {
	const wchar_t *name;
	unsigned int width, height;
} Resolution;

static const Resolution resolutions[] = {
	{ L"144p", 256, 144 }, // kept so saved indexes stay valid; the PS5 refuses it ("AvCap failed to initialize")
	{ L"360p", 640, 360 },
	{ L"540p", 960, 540 },
	{ L"720p", 1280, 720 },
	{ L"1080p", 1920, 1080 },
};
#define RES_COUNT ((int)(sizeof(resolutions) / sizeof(resolutions[0])))

typedef struct {
	int res, fps, kbps, h265, hw;
	int ao_kbps; // audio only always asks for 360p, the least the PS5 accepts
	int framegen, framegen_last; // how many made pictures to draw between every two, 0 for none, and how many it was when last on
	int upscale; // UPSCALE_*
	int sharpen; // 0 to 100, on top of it
	int vivid; // 0 to 100, depth in light, texture and colour
	int auto_quality; // pick the next connection's quality from how the last one went
	int volume, buffer_ms, loss_pct, reconnect, wifi_opt, autostart_audio, win_start, tray, auto_wake, gamepad;
	int pad_rumble; // percent of the vibration the PS5 asks for
	int pad_dead; // percent of a stick's way around its middle that counts as let go
	int pad_triggers; // the DualSense's adaptive triggers follow the game
	int touch_swipe; // fingers count on the touchpad without pressing it
	int hotkey_audio, hotkey_video, hotkey_mute, hotkey_mini; // HKM_GETHOTKEY format
	char device[256]; // empty is the system default
} Settings;

// How the picture is enlarged to the window
enum { UPSCALE_PLAIN, UPSCALE_FSR, UPSCALE_RTX, UPSCALE_AI };
// A little of it brought RTX's 1080p picture closest to a real one, and more took it further away
#define SHARPEN_DEFAULT 20

typedef struct {
	int res, fps, kbps, h265;
} Preset;

// The caps come from every session logged from 2026-11-27 to 12-13, by the cap they ran at: 0.5 Mbps
// 17 fps with 31 three-frame losses a minute, 6 Mbps 22.5 fps and 25, 15 Mbps 26.2 fps and 4.4,
// 28.5 to 29 Mbps 27 to 29 fps and 0 to 2.6. The PS5 sends far less than the cap (2 to 8 Mbps at 29),
// so a higher cap adds little to the Wi-Fi but leaves room for the frame that repairs a lost one.
// Lowest and Low trade resolution for that room instead of starving the repair.
static const Preset presets[] = {
	{ 1, 30, 3000, 0 },
	{ 2, 30, 8000, 0 },
	{ 3, 30, 28500, 0 },
	{ 4, 30, 30000, 0 },
	{ 4, 60, 50000, 1 },
};
#define PRESET_COUNT ((int)(sizeof(presets) / sizeof(presets[0])))
#define PRESET_DEFAULT 2

static struct {
	HWND hwnd;
	UINT dpi;
	wchar_t config_path[MAX_PATH], data_dir[MAX_PATH];
	FILE *log_file;
	long long log_bytes;
	ChiakiLog log;
	bool test_hidden;
	volatile LONG test_pad_live; // the DualSense test acts as if there were a session
	const char *test_video_shot;

	bool pairing;
	char host[256];
	char regist_key[CHIAKI_SESSION_AUTH_SIZE];
	uint8_t morning[0x10];
	bool paired;

	ChiakiRegist regist;
	ChiakiRegisteredHost registered;
	bool regist_ok;

	CRITICAL_SECTION lock; // guards settings and status
	Settings settings;
	wchar_t status[256];

	HANDLE wake;
	volatile LONG want_audio, want_video, quit;
	volatile LONG wifi_channel; // 0 when unknown or not on Wi-Fi
	volatile LONG wifi_signal; // percent; WIFI_UNKNOWN when not measured, WIFI_NONE with no Wi-Fi connected
	volatile LONG wifi_moved_at; // GetTickCount when the router moved its Wi-Fi to another channel mid-session, 0 for never
	volatile LONG wifi_other_net_at; // GetTickCount when this PC joined another Wi-Fi network, 0 for never
	volatile LONG ended, connected, fatal, audio_reopen;
	ChiakiQuitReason quit_reason;

	ChiakiSession session;
	ChiakiOpusDecoder opus;
	SDL_AudioDeviceID audio_dev;
	uint32_t audio_channels, audio_rate;
	DWORD audio_stuck_at; // since when the backlog has been well past the buffer
	bool audio_waiting, audio_trimming, audio_only, audio_refill, audio_fast, audio_even;
	bool hevc_hw; // presets use H.265, see presets_hevc
	int audio_target_ms;
	int audio_hold[AUDIO_HOLD_PARTS], audio_hold_part; // the longest gap of each half minute, the last few
	int audio_hold_ms; // what they call for
	DWORD audio_hold_at;
	DWORD audio_last_dropout, connected_at;
	DWORD audio_dropout_at; // the last dropout, which the buffer shrinking doesn't move
	bool audio_dropout_again; // the last dropout came within AUDIO_REPEAT_MS of the one before
	volatile DWORD last_rx; // when the PS5 last sent sound or a picture
	DWORD audio_rx_at; // when the last sound arrived, 0 at the start of a session
	DWORD audio_first_at, audio_drained_at; // first sound of this session, last skipped piece
	volatile LONG audio_drained; // 10 ms pieces skipped to catch up since the last connection report
	volatile LONG pad_presses; // gamepad presses sent since the last connection report
	// Pings to the modem since the last connection report: the PC's own Wi-Fi leg, apart from the PS5's
	volatile LONG modem_sent, modem_lost, modem_max_ms;
	// The same to the PS5, over both legs. Up to 1.6.2 its side was only guessed from the PC's being fine.
	volatile LONG ps5_sent, ps5_lost, ps5_max_ms, ps5_answers;
	volatile LONG ps5_ping_ms; // the last one, -1 without an answer yet
	volatile LONG modem_answers; // replies this session; a modem that never answers says nothing either way
	volatile LONG audio_gap_max; // longest wait between two sounds since the last connection report
	volatile LONG audio_dropouts, video_fps10, video_lost_total, ps5_standby;
	// Totals of this session for the summary written when it ends
	volatile LONG video_frames_total, sess_gap_max, sess_modem_sent, sess_modem_lost;
	double sess_mbps_sum;
	int sess_mbps_n;
	char update_tag[32];
	volatile LONG network_changed, regist_rejected, muted, session_live, rumble_new, rumble_left, rumble_right;
	volatile LONG pad_light, pad_light_new; // the colour from the PS5, with bit 24 set once there is one
	volatile LONG restart_wanted; // the UI asks for a new connection, as for a frame loss loop that stays
	volatile LONG rumble_ms; // how long the last rumble lasts unless a newer one replaces it
	volatile LONG damaged_held; // smeared pictures not shown, the last whole one kept up instead
	double test_gap_sum, test_gap_sq; // demo test: time between pictures drawn
	int test_gap_n;
	volatile LONG test_shown, test_shown_close; // demo test: new pictures drawn, and drawn too soon to be seen
	unsigned video_stream_fps; // frames a second the PS5 was asked for, to space pictures out
	volatile LONG settings_moved; // changed outside the UI, which has to take them over
	volatile LONG video_made_fps10; // made pictures a second drawn between the PS5's own
	UINT gpu_vendor; // PCI vendor of the graphics card that decodes video
	volatile LONG framegen_now; // made pictures between every two right now
	volatile LONG haptics_logged; // the first DualSense vibration of a session was logged
	CRITICAL_SECTION pad_lock, sdl_lock;
	wchar_t pad_name[64];
	// What the gamepad page shows, guarded by `lock`
	struct { ChiakiControllerState state; bool playstation, ds5; SDL_JoystickPowerLevel power; } pad_now;
	volatile LONG pad_view; // that page is showing, so the pad is read often without a session too
	volatile LONG drift, drift_left, drift_right; // DRIFT_*, and how far the sticks are corrected, in percent
	volatile LONG fix_state, fix_answer, fix_corner, fix_running; // writing a new middle into a DualSense, FIX_*
	const wchar_t *fix_error;
	volatile LONG pad_try; // PAD_TRY_*, asked for on that page
	int regist_tries;
	volatile LONG update_ready, update_busy, update_failed, update_restart;
	volatile LONG update_percent; // download progress for the update screen, 100 while unpacking
	DWORD started_at;
	char update_url[512], update_digest[72];
	bool relaunched;
	HANDLE single_instance;
	const wchar_t *update_note;
	DWORD update_note_at;
	HANDLE wlan;
	int16_t *stretch_buf;
	size_t stretch_buf_size;
	volatile LONG audio_evened; // ms of sound taken out or added to keep the buffer level
	int16_t *volume_buf;
	int audio_fade_pos;
	DWORD audio_opened_at;
	char host_id[16];
	size_t volume_buf_size;

	ChiakiFfmpegDecoder decoder;
	HANDLE video_thread, video_ready;
	volatile LONG video_stop, frame_pending;
	volatile LONG frames_fed; // complete frames handed to the decoder
	volatile LONG mini; // the video window is asked to be the small one that stays on top
} g;

static int S(int v) { return MulDiv(v, g.dpi, 96); }
static const wchar_t *tr(const wchar_t *s);

static Settings settings_get(void)
{
	EnterCriticalSection(&g.lock);
	Settings s = g.settings;
	LeaveCriticalSection(&g.lock);
	return s;
}

static void set_status(const wchar_t *text)
{
	EnterCriticalSection(&g.lock);
	bool same = wcscmp(g.status, text) == 0;
	if(!same)
		wcsncpy(g.status, text, 255);
	LeaveCriticalSection(&g.lock);
	if(!same)
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
}

// A healthy connection repeats these every second, which fills the log until the moment that matters
// no longer fits, and the session ID doesn't belong in a file people send around.
static bool log_is_noise(const char *msg)
{
	static const char *const noise[] = { "CTRL RECEIVED", "CTRL SEND", "offset 0  1", "Ctrl received Heartbeat", "Senkusha sending Ping", "Senkusha received Pong", "Ctrl received valid Session Id" };
	for(size_t i = 0; i < sizeof(noise) / sizeof(noise[0]); i++)
		if(strstr(msg, noise[i]))
			return true;
	// The rows of a hex dump: an offset, then bytes
	return msg[0] == ' ' && strspn(msg, " 0123456789abcdef") >= 8;
}

// Sessions are added to one file, so restarting or updating doesn't wipe the one worth reading.
// Past the size limit the file moves to log.onceki.txt and a fresh one starts.
// Re-entrant, so a crash logged while the same thread was writing still gets written
static CRITICAL_SECTION log_lock;

static int log_name_cmp(const void *a, const void *b)
{
	return wcscmp(a, b);
}

// Deletes all but the newest `keep` files matching `pattern` in `dir`. The names carry the date, so
// after sorting the first ones are the oldest.
static void keep_newest(const wchar_t *dir, const wchar_t *pattern, int keep)
{
	static wchar_t names[256][MAX_PATH];
	wchar_t path[MAX_PATH * 2];
	int count = 0;
	WIN32_FIND_DATAW found;
	swprintf(path, MAX_PATH * 2, L"%ls\\%ls", dir, pattern);
	HANDLE find = FindFirstFileW(path, &found);
	if(find == INVALID_HANDLE_VALUE)
		return;
	do
		if(count < 256)
			wcscpy(names[count++], found.cFileName);
	while(FindNextFileW(find, &found));
	FindClose(find);
	qsort(names, count, sizeof(names[0]), log_name_cmp);
	for(int i = 0; i < count - keep; i++)
	{
		swprintf(path, MAX_PATH * 2, L"%ls\\%ls", dir, names[i]);
		DeleteFileW(path);
	}
}

// The file before log.onceki.txt goes to the "eski loglar" folder instead of being overwritten, so weeks
// of sessions can be read back: on 2026-12-03 only 6 days were left to compare against. One file is
// moved each time, about every 5 MB, and the oldest go once there are more than LOG_ARCHIVE_KEEP.
static void log_archive(const wchar_t *old)
{
	WIN32_FILE_ATTRIBUTE_DATA info;
	if(!GetFileAttributesExW(old, GetFileExInfoStandard, &info))
		return;
	wchar_t dir[MAX_PATH], dest[MAX_PATH + 64];
	swprintf(dir, MAX_PATH, L"%ls\\eski loglar", g.data_dir);
	CreateDirectoryW(dir, NULL);
	FILETIME local;
	SYSTEMTIME t;
	FileTimeToLocalFileTime(&info.ftLastWriteTime, &local);
	FileTimeToSystemTime(&local, &t);
	swprintf(dest, MAX_PATH + 64, L"%ls\\log-%04u-%02u-%02u_%02u%02u%02u.txt", dir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	if(MoveFileExW(old, dest, 0))
		keep_newest(dir, L"log-*.txt", LOG_ARCHIVE_KEEP);
}

// Must be called with log_lock held, or before other threads log
static void log_open(bool rotate)
{
	static bool lock_ready;
	if(!lock_ready)
		InitializeCriticalSection(&log_lock);
	lock_ready = true;
	wchar_t path[MAX_PATH], old[MAX_PATH];
	swprintf(path, MAX_PATH, L"%ls\\log.txt", g.data_dir);
	swprintf(old, MAX_PATH, L"%ls\\log.onceki.txt", g.data_dir);
	if(g.log_file)
		fclose(g.log_file);
	if(rotate)
	{
		log_archive(old);
		MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);
	}
	g.log_file = _wfopen(path, L"a");
	g.log_bytes = 0;
	if(g.log_file && _fseeki64(g.log_file, 0, SEEK_END) == 0)
		g.log_bytes = _ftelli64(g.log_file);
	if(!rotate && g.log_bytes > LOG_MAX_BYTES)
		log_open(true);
}

static void log_close(void)
{
	EnterCriticalSection(&log_lock);
	if(g.log_file)
		fclose(g.log_file);
	g.log_file = NULL;
	LeaveCriticalSection(&log_lock);
}

static void log_cb(ChiakiLogLevel level, const char *msg, void *user)
{
	// The library only reports that pairing failed. An answer from the PS5 means the code was
	// refused, and anything else means a packet got lost and trying again can work.
	if(strstr(msg, "Regist received HTTP code"))
		g.regist_rejected = 1;
	(void)level;
	(void)user;
	if(log_is_noise(msg))
		return;
	SYSTEMTIME t;
	GetLocalTime(&t);
	EnterCriticalSection(&log_lock);
	if(g.log_file && g.log_bytes > LOG_MAX_BYTES)
		log_open(true);
	if(g.log_file)
	{
		// Lines only carry the time, so each day gets a date line
		static WORD last_day;
		int n = 0;
		if(t.wDay != last_day)
			n += fprintf(g.log_file, "---- %04d-%02d-%02d ----\n", t.wYear, t.wMonth, t.wDay);
		last_day = t.wDay;
		n += fprintf(g.log_file, "%02d:%02d:%02d %s\n", t.wHour, t.wMinute, t.wSecond, msg);
		g.log_bytes += n > 0 ? n : 0;
		fflush(g.log_file);
	}
	LeaveCriticalSection(&log_lock);
}

// ---------- audio ----------

// Opening the sound device took 0 to 5 s in the user's sessions, and it used to happen on the thread
// that receives everything from the PS5, so the picture and sound stood still for that long at the
// start of each connection. A thread of its own opens it now. Whoever uses g.audio_dev holds
// audio_lock, so the device is never swapped or closed while sound is being queued to it.
static SRWLOCK audio_lock = SRWLOCK_INIT;
static volatile LONG audio_opening, audio_open_again;
static volatile LONG audio_stand_in; // the chosen device wasn't there, and Windows' default plays instead

static void audio_open_now(void)
{
	Settings s = settings_get();
	uint32_t rate = g.audio_rate, channels = g.audio_channels;
	DWORD started = GetTickCount();
	SDL_AudioSpec want = { 0 };
	want.freq = rate;
	want.format = AUDIO_S16SYS;
	want.channels = channels;
	want.samples = 512;
	SDL_AudioDeviceID dev = SDL_OpenAudioDevice(s.device[0] ? s.device : NULL, 0, &want, NULL, 0);
	bool stand_in = !dev && s.device[0];
	if(stand_in)
		dev = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
	InterlockedExchange(&audio_stand_in, stand_in && dev);
	if(!dev)
		CHIAKI_LOGE(&g.log, "Audio device failed: %s", SDL_GetError());
	AcquireSRWLockExclusive(&audio_lock);
	SDL_AudioDeviceID old = g.audio_dev;
	g.audio_dev = dev;
	if(dev)
	{
		g.audio_waiting = true;
		g.audio_refill = false;
		if(!g.audio_target_ms)
			g.audio_target_ms = AUDIO_TARGET_MIN_MS;
		if(g.audio_target_ms > AUDIO_START_MAX_MS)
			g.audio_target_ms = AUDIO_START_MAX_MS;
		g.audio_last_dropout = GetTickCount();
		g.audio_dropout_at = 0;
		g.audio_dropout_again = false;
	}
	ReleaseSRWLockExclusive(&audio_lock);
	if(old)
		SDL_CloseAudioDevice(old);
	if(dev)
		CHIAKI_LOGI(&g.log, "Audio device open: %u Hz, %u channels, in %lu ms", rate, channels, (unsigned long)(GetTickCount() - started));
}

// A headset that was off when the sound started, and is there now
static void audio_chosen_back(void)
{
	if(!audio_stand_in || audio_opening)
		return;
	Settings s = settings_get();
	for(int i = SDL_GetNumAudioDevices(0) - 1; i >= 0 && s.device[0]; i--)
	{
		const char *name = SDL_GetAudioDeviceName(i, 0);
		if(name && strcmp(name, s.device) == 0)
		{
			CHIAKI_LOGI(&g.log, "The chosen sound device is back, moving the sound to it");
			InterlockedExchange(&audio_stand_in, 0);
			g.audio_reopen = 1;
			return;
		}
	}
}

static DWORD WINAPI audio_open_main(void *arg)
{
	(void)arg;
	for(;;)
	{
		InterlockedExchange(&audio_open_again, 0);
		audio_open_now();
		InterlockedExchange(&audio_opening, 0);
		// Asked again while this one was opening (another rate, a new device): open once more, unless
		// the one who asked started a thread of its own already
		if(!InterlockedCompareExchange(&audio_open_again, 0, 0) || InterlockedExchange(&audio_opening, 1))
			break;
	}
	return 0;
}

static void audio_open(void)
{
	g.audio_opened_at = GetTickCount();
	InterlockedExchange(&audio_open_again, 1);
	if(InterlockedExchange(&audio_opening, 1))
		return;
	HANDLE thread = CreateThread(NULL, 0, audio_open_main, NULL, 0, NULL);
	if(thread)
		CloseHandle(thread);
	else
	{
		InterlockedExchange(&audio_opening, 0);
		audio_open_now();
	}
}

static void audio_settings_cb(uint32_t channels, uint32_t rate, void *user)
{
	(void)user;
	if(g.audio_dev && g.audio_channels == channels && g.audio_rate == rate)
		return;
	g.audio_channels = channels;
	g.audio_rate = rate;
	audio_open();
}

// Makes a piece of sound shorter or longer without changing its pitch: one period of the wave is taken out
// or played twice, with a crossfade where the ends meet. Returns the new length in samples per channel.
// `out` has room for half as much again.
static size_t audio_stretch(const int16_t *in, size_t n, uint32_t channels, bool shorter, int16_t *out)
{
	size_t best = n / 2;
	double least = 1e30;
	for(size_t period = n / 5; period <= n / 2; period += 2)
	{
		double off = 0;
		for(size_t i = 0; i + period < n; i += 3)
			off += abs(in[i * channels] - in[(i + period) * channels]);
		off /= (double)(n - period);
		if(off < least)
		{
			least = off;
			best = period;
		}
	}
	// From the wave as it goes on into the one a period later, or back into the one a period before
	size_t start = shorter ? 0 : best, done = 0;
	memcpy(out, in, start * channels * sizeof(int16_t));
	done += start;
	for(size_t i = 0; i < best; i++, done++)
		for(uint32_t c = 0; c < channels; c++)
		{
			int from = in[(start + i) * channels + c], to = in[(shorter ? best + i : i) * channels + c];
			out[done * channels + c] = (int16_t)(from + (to - from) * (int)i / (int)best);
		}
	size_t rest = shorter ? best * 2 : best;
	memcpy(out + done * channels, in + rest * channels, (n - rest) * channels * sizeof(int16_t));
	return done + n - rest;
}

static void audio_frame_locked(int16_t *buf, size_t samples_count, void *user);

static void audio_frame_cb(int16_t *buf, size_t samples_count, void *user)
{
	AcquireSRWLockExclusive(&audio_lock);
	audio_frame_locked(buf, samples_count, user);
	ReleaseSRWLockExclusive(&audio_lock);
}

static void audio_frame_locked(int16_t *buf, size_t samples_count, void *user)
{
	(void)user;
	// This runs on the thread that receives everything from the PS5. A game downloading or unpacking
	// on the PC kept it waiting for the CPU, and packets then came out in bursts with gaps between.
	static __thread bool boosted;
	if(!boosted)
	{
		boosted = true;
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
	}
	DWORD arrived = GetTickCount();
	if(!g.audio_rx_at)
		g.audio_first_at = arrived;
	LONG gap = g.audio_rx_at ? (LONG)(arrived - g.audio_rx_at) : 0;
	if(g.audio_rx_at && (LONG)(arrived - g.audio_rx_at) > g.audio_gap_max)
		g.audio_gap_max = (LONG)(arrived - g.audio_rx_at);
	g.audio_rx_at = arrived;
	g.last_rx = arrived;
	// A headset that was unplugged leaves the device stopped for good, and with no device at all
	// this runs a hundred times a second, so only try every so often
	// A device still being opened isn't gone: opening took over 2 s at times, and was started twice
	bool device_gone = !audio_opening && (!g.audio_dev || SDL_GetAudioDeviceStatus(g.audio_dev) == SDL_AUDIO_STOPPED);
	if(g.audio_rate && (InterlockedExchange(&g.audio_reopen, 0) || (device_gone && GetTickCount() - g.audio_opened_at >= AUDIO_REOPEN_MS)))
		audio_open();
	if(!g.audio_dev)
		return;
	if(!g.want_audio)
	{
		// Muted, so going quiet here isn't a dropout, and turning audio off is immediate
		if(!g.audio_waiting)
		{
			SDL_PauseAudioDevice(g.audio_dev, 1);
			SDL_ClearQueuedAudio(g.audio_dev);
			g.audio_waiting = true;
		}
		return;
	}
	Settings s = settings_get();
	size_t count = samples_count * g.audio_channels;
	// Muting keeps the stream and the buffer running, so sound comes back instantly
	int volume = g.muted ? 0 : s.volume;
	if(volume != 100)
	{
		if(count > g.volume_buf_size)
		{
			int16_t *grown = realloc(g.volume_buf, count * sizeof(int16_t));
			if(!grown)
				return;
			g.volume_buf = grown;
			g.volume_buf_size = count;
		}
		for(size_t i = 0; i < count; i++)
		{
			int v = buf[i] * volume / 100;
			g.volume_buf[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		}
		buf = g.volume_buf;
	}
	Uint32 bytes_per_ms = g.audio_rate * g.audio_channels * sizeof(int16_t) / 1000;
	Uint32 queued = SDL_GetQueuedAudioSize(g.audio_dev);
	DWORD now = GetTickCount();
	// Two thirds leaves room for a burst before the backlog check below throws everything away.
	// Real sessions on weak Wi-Fi kept dropping out at the old half.
	int target_max = s.buffer_ms * 2 / 3 < AUDIO_TARGET_MAX_MS ? s.buffer_ms * 2 / 3 : AUDIO_TARGET_MAX_MS;
	int backlog_max = s.buffer_ms;
	if(g.audio_only && s.buffer_ms >= AUDIO_BUFFER_DEFAULT_MS)
	{
		target_max = AUDIO_ONLY_TARGET_MAX_MS;
		backlog_max = AUDIO_ONLY_TARGET_MAX_MS * 3 / 2 > s.buffer_ms ? AUDIO_ONLY_TARGET_MAX_MS * 3 / 2 : s.buffer_ms;
	}
	else if(s.buffer_ms == AUDIO_BUFFER_DEFAULT_MS)
	{
		target_max = AUDIO_VIDEO_TARGET_MAX_MS;
		backlog_max = AUDIO_VIDEO_BACKLOG_MAX_MS;
	}
	bool warming = now - g.audio_first_at < AUDIO_WARMUP_MS;
	// Longer ones are left to the growing below: holding enough for them all the time would delay the sound
	if(!warming && gap <= AUDIO_HOLD_GAP_MAX_MS && gap > g.audio_hold[g.audio_hold_part])
		g.audio_hold[g.audio_hold_part] = (int)gap;
	if(now - g.audio_hold_at >= AUDIO_HOLD_PART_MS)
	{
		int longest = 0, hold = 0;
		for(int i = 0; i < AUDIO_HOLD_PARTS; i++)
		{
			if(g.audio_hold[i] > longest)
			{
				hold = longest;
				longest = g.audio_hold[i];
			}
			else if(g.audio_hold[i] > hold)
				hold = g.audio_hold[i];
		}
		g.audio_hold_ms = hold ? hold + AUDIO_HOLD_SLACK_MS : 0;
		g.audio_hold_at = now;
		g.audio_hold_part = (g.audio_hold_part + 1) % AUDIO_HOLD_PARTS;
		g.audio_hold[g.audio_hold_part] = 0;
	}
	int hold = g.audio_hold_ms < target_max ? g.audio_hold_ms : target_max;
	if(g.audio_target_ms < hold)
	{
		CHIAKI_LOGI(&g.log, "Sound buffer from %d to %d ms, for the gaps that keep coming", g.audio_target_ms, hold);
		g.audio_target_ms = hold;
	}
	int learned = g.audio_target_ms > target_max ? target_max : g.audio_target_ms;
	int warm = s.buffer_ms < AUDIO_WARMUP_TARGET_MS ? s.buffer_ms : AUDIO_WARMUP_TARGET_MS;
	int target = warming && warm > learned ? warm : learned;
	// Only after a gap on its own. When they keep coming, the next one drains the backlog anyway: cut
	// down, it left a skip and then a longer silence each time, 5 of each in 45 s of the 2026-12-12 gaps.
	bool burst = !warming && g.audio_dropout_at && !g.audio_dropout_again && now - g.audio_dropout_at < AUDIO_BURST_WINDOW_MS
		&& queued > (Uint32)(target + AUDIO_BURST_SLACK_MS) * bytes_per_ms;
	// A burst is caught up by playing a little faster until it's gone, which nobody hears. Only one far
	// over the limit is cut, as playing that much faster takes too long.
	if(warming || g.audio_waiting || queued <= (Uint32)(target + AUDIO_STUCK_SLACK_MS) * bytes_per_ms)
		g.audio_stuck_at = now;
	bool stuck = now - g.audio_stuck_at >= AUDIO_STUCK_MS;
	if(stuck && !g.audio_fast)
		CHIAKI_LOGI(&g.log, "Sound stayed %u ms behind, catching up to %d ms", (unsigned)(queued / bytes_per_ms), target);
	if((burst || stuck || queued > (Uint32)backlog_max * bytes_per_ms) && !warming)
		g.audio_fast = true;
	if(queued <= (Uint32)(target + AUDIO_DRAIN_SLACK_MS / 2) * bytes_per_ms || g.audio_waiting)
		g.audio_fast = false;
	if(queued > (Uint32)(warming ? 2 * backlog_max : backlog_max + AUDIO_FAST_MAX_MS) * bytes_per_ms)
	{
		// Wi-Fi bursts pile up here, after a gap: everything held back arrives at once. Throwing the
		// whole backlog away and refilling cost a second silence right after the gap's own. The sound
		// that's queued plays on instead, and what arrives is left out until the backlog is back down.
		if(g.audio_waiting)
			SDL_ClearQueuedAudio(g.audio_dev);
		else if(!g.audio_trimming)
		{
			g.audio_trimming = true;
			CHIAKI_LOGI(&g.log, "Audio backlog of %u ms after a burst, trimming to %d ms", (unsigned)(queued / bytes_per_ms), target);
		}
	}
	if(g.audio_trimming)
	{
		if(!g.audio_waiting && queued > (Uint32)target * bytes_per_ms)
		{
			InterlockedIncrement(&g.audio_drained);
			return;
		}
		g.audio_trimming = false;
		g.audio_fade_pos = 0; // the sound jumps ahead here, so ramp in
	}
	else if(!g.audio_waiting && queued == 0)
	{
		// Ran dry: refill before resuming, so jitter makes one short gap instead of constant crackle
		SDL_PauseAudioDevice(g.audio_dev, 1);
		g.audio_waiting = true;
		g.audio_refill = true;
		g.audio_last_dropout = now;
		InterlockedIncrement(&g.audio_dropouts);
		bool again = g.audio_dropout_at && now - g.audio_dropout_at < AUDIO_REPEAT_MS;
		g.audio_dropout_at = now;
		g.audio_dropout_again = again;
		if(g.audio_target_ms < target_max)
		{
			// Straight to a gap that keeps coming, instead of one small step per dropout
			int grown = g.audio_target_ms + AUDIO_TARGET_STEP_MS;
			int reach = again ? (int)gap : g.audio_target_ms + AUDIO_SINGLE_GROW_MS;
			if(gap > grown)
				grown = (int)gap < reach ? (int)gap : reach;
			g.audio_target_ms = grown < target_max ? grown : target_max;
			CHIAKI_LOGI(&g.log, "Audio dropout after a %ld ms gap, buffer now %d ms%s", (long)gap, g.audio_target_ms, again ? "" : " (first in 2 minutes)");
		}
	}
	else if(now - g.audio_last_dropout > AUDIO_TARGET_DECAY_MS && g.audio_target_ms > AUDIO_TARGET_MIN_MS
		&& g.audio_target_ms - AUDIO_TARGET_STEP_MS >= hold)
	{
		g.audio_target_ms -= AUDIO_TARGET_STEP_MS;
		g.audio_last_dropout = now;
	}
	else if(!warming && !g.audio_waiting && queued > (Uint32)(target + AUDIO_DRAIN_SLACK_MS) * bytes_per_ms
		&& now - g.audio_drained_at >= AUDIO_DRAIN_GAP_MS)
	{
		int peak = 0;
		for(size_t i = 0; i < count && peak < AUDIO_QUIET_PEAK; i++)
			peak = buf[i] > peak ? buf[i] : -buf[i] > peak ? -buf[i] : peak;
		// Only quiet pieces go. Leaving out ones with sound in them every second was what broke the sound
		// up in games that never go quiet; the backlog check above still keeps the delay in bounds.
		if(peak < AUDIO_QUIET_PEAK)
		{
			g.audio_drained_at = now;
			InterlockedIncrement(&g.audio_drained);
			return;
		}
	}
	// With little left in the buffer the sound plays a little slower, so it lasts until more comes
	bool slow = !g.audio_waiting && !g.audio_fast && !warming && queued < (Uint32)(target < 2 * AUDIO_SLOW_BELOW_MS ? target / 2 : AUDIO_SLOW_BELOW_MS) * bytes_per_ms;
	g.audio_even = !g.audio_even;
	if((g.audio_fast && (g.audio_even || queued > (Uint32)backlog_max * bytes_per_ms)) || (slow && g.audio_even))
	{
		if(g.stretch_buf_size < count * 2)
		{
			int16_t *grown = realloc(g.stretch_buf, count * 2 * sizeof(int16_t));
			if(grown)
			{
				g.stretch_buf = grown;
				g.stretch_buf_size = count * 2;
			}
		}
		if(g.stretch_buf_size >= count * 2)
		{
			size_t made = audio_stretch(buf, samples_count, g.audio_channels, g.audio_fast, g.stretch_buf);
			InterlockedExchangeAdd(&g.audio_evened, (LONG)(abs((int)made - (int)samples_count) * 1000 / (int)g.audio_rate));
			buf = g.stretch_buf;
			samples_count = made;
			count = made * g.audio_channels;
		}
	}
	// Starting from silence on a loud sample makes a click, so ramp up over 10 ms
	int fade_frames = g.audio_rate / 100;
	if(SDL_GetQueuedAudioSize(g.audio_dev) == 0)
		g.audio_fade_pos = 0;
	if(g.audio_fade_pos < fade_frames)
	{
		if(buf != g.volume_buf)
		{
			if(count > g.volume_buf_size)
			{
				int16_t *grown = realloc(g.volume_buf, count * sizeof(int16_t));
				if(!grown)
					return;
				g.volume_buf = grown;
				g.volume_buf_size = count;
			}
			memcpy(g.volume_buf, buf, count * sizeof(int16_t));
			buf = g.volume_buf;
		}
		for(size_t frame = 0; frame < samples_count && g.audio_fade_pos < fade_frames; frame++, g.audio_fade_pos++)
			for(uint32_t c = 0; c < g.audio_channels; c++)
				buf[frame * g.audio_channels + c] = (int16_t)(buf[frame * g.audio_channels + c] * g.audio_fade_pos / fade_frames);
	}
	SDL_QueueAudio(g.audio_dev, buf, (Uint32)(count * sizeof(int16_t)));
	int resume = g.audio_refill && target > AUDIO_RESUME_MS ? AUDIO_RESUME_MS : target;
	if(g.audio_waiting && SDL_GetQueuedAudioSize(g.audio_dev) >= (Uint32)resume * bytes_per_ms)
	{
		SDL_PauseAudioDevice(g.audio_dev, 0);
		g.audio_waiting = false;
		g.audio_refill = false;
	}
}

// ---------- video ----------

// A decoder that takes frames but gives no picture back. In a real session the picture froze for 17
// and 25 s while every frame arrived whole and the sound played on: nothing was missing, so nothing
// asked the PS5 for a fresh picture, and an IDR frame was what ended both freezes.
#define DECODER_STALL_FRAMES 10
#define DECODER_STALL_MS 700
#define DECODER_STALL_RETRY_MS 1500
// Longest the last whole picture stays up while the ones coming are built on a lost frame. The PS5
// usually sends a whole one within half a second of being asked.
#define DAMAGED_HOLD_MS 1000
// Wi-Fi hands over frames in bursts. Taking only the newest of a burst threw the others away (275 of
// 600 frames in the burst demo), and two drawn within one refresh of the screen show as one. Frames
// now wait in a short queue and are drawn at least this share of a frame's time apart; with more
// waiting, closer together so the queue drains. A full queue lets the oldest go, so the delay stays
// under a few frames.
#define VIDEO_QUEUE_MAX 3
#define VIDEO_PACE_SHARE 0.75
#define VIDEO_PACE_BEHIND_SHARE 0.5
#define VIDEO_PACE_MIN_MS 12.0

static bool video_sample_cb(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user)
{
	InterlockedIncrement(&g.frames_fed);
	return chiaki_ffmpeg_decoder_video_sample_cb(buf, buf_size, frames_lost, frame_recovered, user);
}

static void frame_available_cb(ChiakiFfmpegDecoder *decoder, void *user)
{
	(void)decoder;
	(void)user;
	g.last_rx = GetTickCount();
	if(InterlockedExchange(&g.frame_pending, 1))
		return;
	SDL_Event e = { 0 };
	e.type = SDL_USEREVENT;
	SDL_PushEvent(&e);
}

static int config_int(const char *key, int fallback, int min, int max);
static void config_set_int(const char *key, int value);

#include "framegen.c"
#include "ai.c"
#include "fsr.c"

// Hardware-decoded frames stay on the graphics card: its video processor converts and scales them
// straight into the window. Copying each frame down to memory and back up cost about 4.5 ms at 1080p.
#define GPU_VIEWS 32

typedef struct {
	AVD3D11VADeviceContext *hw; // the decoder's device, with the lock that guards its context
	ID3D11VideoDevice *vdev;
	ID3D11VideoContext *vctx;
	ID3D11VideoContext1 *vctx1; // newer drivers only follow the colour space given through this one
	IDXGISwapChain *swap;
	ID3D11VideoProcessorEnumerator *vpe;
	ID3D11VideoProcessor *vp;
	ID3D11VideoProcessorOutputView *out;
	ID3D11VideoProcessorInputView *in[GPU_VIEWS];
	ID3D11Texture2D *in_tex[GPU_VIEWS];
	UINT in_slice[GPU_VIEWS];
	int in_count, src_w, src_h, out_w, out_h;
	HWND hwnd;
	// The picture alone, copied out of the decoder's padded texture (see gpu_visible)
	ID3D11Texture2D *crop;
	ID3D11VideoProcessorInputView *crop_in;
	int crop_w, crop_h;
	bool crop_failed;
	UINT vendor; // PCI vendor of the GPU the decoder runs on
	int vsr_logged; // width it was logged for
	int upscale, prepared_upscale; // wanted, and what the processor was set up for
	int sharpen, prepared_sharpen;
	int vivid, prepared_vivid;
	int rgb_w, rgb_h; // the picture handed to FSR: the stream's size to enlarge, the window's to only sharpen
	// With FSR the processor only turns the picture into RGB at its own size, and FSR draws it
	Fsr fsr;
	bool fsr_open, fsr_failed, by_fsr;
	Ai ai; // the app's own network, in place of FSR's enlarging
	bool ai_open, ai_failed;
	ID3D11Texture2D *rgb;
	ID3D11ShaderResourceView *rgb_in;
	ID3D11RenderTargetView *target;
	RECT dest;
	// Present waits for the screen in a window that covers it, 10 to 17 ms. The decoder waited along with it,
	// and with 120 pictures a second there was no time left to take decoded ones, so 380 a minute were lost
	// on 2026-12-22. So the window has a device and a thread of its own. Finished pictures cross over in
	// `shared`, and while the screen is busy a newer one takes the place of the one waiting. Where that
	// can't be had, wdev is NULL and all of it happens on the decoder's device and the video thread.
	ID3D11Device *wdev;
	ID3D11DeviceContext *wctx;
	struct {
		ID3D11Texture2D *tex, *wtex;
		IDXGIKeyedMutex *turn, *wturn;
		ID3D11VideoProcessorOutputView *out;
		ID3D11RenderTargetView *target;
		int w, h, number; // the picture's size, in the top left corner, and which one it is
	} shared[3];
	int shared_w, shared_h;
	bool have_out; // the views to draw through fit the window
	int drawn, number; // the one last drawn into, and how many pictures there were
	CRITICAL_SECTION wlock; // guards waiting and showing
	int waiting, showing; // places in shared, -1 for none
	HANDLE wthread, wwake;
	volatile LONG wstop, wfailed, wshown; // wshown counts pictures that reached the screen
} GpuView;

static void gpu_views_clear(GpuView *v)
{
	for(int i = 0; i < v->in_count; i++)
		ID3D11VideoProcessorInputView_Release(v->in[i]);
	v->in_count = 0;
	if(v->crop_in)
		ID3D11VideoProcessorInputView_Release(v->crop_in);
	v->crop_in = NULL;
}

static double now_ms(void);

static void gpu_shared_views_clear(GpuView *v)
{
	for(int i = 0; i < 3; i++)
	{
		FG_RELEASE(v->shared[i].out);
		FG_RELEASE(v->shared[i].target);
	}
}

static void gpu_shared_clear(GpuView *v)
{
	gpu_shared_views_clear(v);
	for(int i = 0; i < 3; i++)
	{
		FG_RELEASE(v->shared[i].turn);
		FG_RELEASE(v->shared[i].wturn);
		FG_RELEASE(v->shared[i].wtex);
		FG_RELEASE(v->shared[i].tex);
	}
	v->shared_w = v->shared_h = 0;
}

// At least w x h. They're as large as the screen from the start, so a window being resized doesn't need
// new ones at every step. The window's thread mustn't be running, as it uses them.
static bool gpu_shared_make(GpuView *v, int w, int h)
{
	int screen_w = GetSystemMetrics(SM_CXSCREEN), screen_h = GetSystemMetrics(SM_CYSCREEN);
	w = w > screen_w ? w : screen_w;
	h = h > screen_h ? h : screen_h;
	w = w > v->shared_w ? w : v->shared_w;
	h = h > v->shared_h ? h : v->shared_h;
	gpu_shared_clear(v);
	D3D11_TEXTURE2D_DESC td = { .Width = (UINT)w, .Height = (UINT)h, .MipLevels = 1, .ArraySize = 1, .Format = DXGI_FORMAT_B8G8R8A8_UNORM, .SampleDesc = { 1, 0 },
		.Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, .MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX };
	bool ok = true;
	for(int i = 0; i < 3 && ok; i++)
	{
		IDXGIResource *res = NULL;
		HANDLE handle = NULL;
		ok = SUCCEEDED(ID3D11Device_CreateTexture2D(v->hw->device, &td, NULL, &v->shared[i].tex))
			&& SUCCEEDED(ID3D11Texture2D_QueryInterface(v->shared[i].tex, &IID_IDXGIResource, (void **)&res))
			&& SUCCEEDED(IDXGIResource_GetSharedHandle(res, &handle))
			&& SUCCEEDED(ID3D11Device_OpenSharedResource(v->wdev, handle, &IID_ID3D11Texture2D, (void **)&v->shared[i].wtex))
			&& SUCCEEDED(ID3D11Texture2D_QueryInterface(v->shared[i].tex, &IID_IDXGIKeyedMutex, (void **)&v->shared[i].turn))
			&& SUCCEEDED(ID3D11Texture2D_QueryInterface(v->shared[i].wtex, &IID_IDXGIKeyedMutex, (void **)&v->shared[i].wturn));
		FG_RELEASE(res);
	}
	v->shared_w = w;
	v->shared_h = h;
	v->waiting = v->showing = -1;
	return ok;
}

#ifdef PSSTREAM_TEST
// A screen that takes this many ms for each picture
static void test_slow_screen(void)
{
	char ms[8];
	if(GetEnvironmentVariableA("PSSTREAM_TEST_SLOW_SCREEN", ms, sizeof(ms)))
		Sleep(atoi(ms));
}

static void test_picture_shown(void)
{
	static double shown_at;
	double t = now_ms(), gap = t - shown_at;
	InterlockedIncrement(&g.test_shown);
	if(gap < 12)
		InterlockedIncrement(&g.test_shown_close);
	if(shown_at && gap < 200 && g.test_shown > 90) // the start is another matter
	{
		g.test_gap_sum += gap;
		g.test_gap_sq += gap * gap;
		g.test_gap_n++;
	}
	shown_at = t;
}
#endif

static bool gpu_window_show(GpuView *v, int i, SIZE *size)
{
	int w = v->shared[i].w, h = v->shared[i].h;
	if(size->cx != w || size->cy != h)
	{
		// The card lets go of the old buffer only once it's told so
		ID3D11DeviceContext_ClearState(v->wctx);
		ID3D11DeviceContext_Flush(v->wctx);
		if(FAILED(IDXGISwapChain_ResizeBuffers(v->swap, 0, w, h, DXGI_FORMAT_UNKNOWN, 0)))
			return false;
		size->cx = w;
		size->cy = h;
	}
	ID3D11Texture2D *back = NULL;
	if(FAILED(IDXGISwapChain_GetBuffer(v->swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
		return false;
	bool ok = IDXGIKeyedMutex_AcquireSync(v->shared[i].wturn, 0, 500) == S_OK;
	if(ok)
	{
		D3D11_BOX box = { 0, 0, 0, (UINT)w, (UINT)h, 1 };
		ID3D11DeviceContext_CopySubresourceRegion(v->wctx, (ID3D11Resource *)back, 0, 0, 0, 0, (ID3D11Resource *)v->shared[i].wtex, 0, &box);
		IDXGIKeyedMutex_ReleaseSync(v->shared[i].wturn, 0);
	}
	FG_RELEASE(back);
#ifdef PSSTREAM_TEST
	test_slow_screen();
#endif
	return ok && SUCCEEDED(IDXGISwapChain_Present(v->swap, 0, 0));
}

static DWORD WINAPI gpu_window_main(void *arg)
{
	GpuView *v = arg;
	SIZE size = { 0, 0 };
	int number = 0;
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
	while(WaitForSingleObject(v->wwake, INFINITE) == WAIT_OBJECT_0 && !v->wstop)
	{
		EnterCriticalSection(&v->wlock);
		int i = v->showing = v->waiting;
		v->waiting = -1;
		LeaveCriticalSection(&v->wlock);
		if(i < 0)
			continue;
		bool ok = gpu_window_show(v, i, &size), fresh = v->shared[i].number != number;
		number = v->shared[i].number;
		EnterCriticalSection(&v->wlock);
		v->showing = -1;
		LeaveCriticalSection(&v->wlock);
		if(!ok)
		{
			v->wfailed = 1;
			break;
		}
		if(fresh)
		{
			InterlockedIncrement(&v->wshown);
#ifdef PSSTREAM_TEST
			test_picture_shown();
#endif
		}
	}
	return 0;
}

static bool gpu_window_start(GpuView *v)
{
	v->wstop = 0;
	v->wthread = CreateThread(NULL, 0, gpu_window_main, v, 0, NULL);
	return v->wthread != NULL;
}

static void gpu_window_stop(GpuView *v)
{
	if(!v->wthread)
		return;
	v->wstop = 1;
	SetEvent(v->wwake);
	// The window belongs to this thread, so its messages are kept going in case the other one waits on them
	while(MsgWaitForMultipleObjects(1, &v->wthread, FALSE, INFINITE, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1)
	{
		MSG msg;
		PeekMessageW(&msg, NULL, 0, 0, PM_NOREMOVE);
	}
	CloseHandle(v->wthread);
	v->wthread = NULL;
}

static void gpu_target_clear(GpuView *v)
{
	bool drew = v->target != NULL;
	FG_RELEASE(v->target);
	FG_RELEASE(v->rgb_in);
	FG_RELEASE(v->rgb);
	// The window's buffer can't change size while the card still holds on to the old one
	if(drew)
	{
		ID3D11DeviceContext_ClearState(v->hw->device_context);
		ID3D11DeviceContext_Flush(v->hw->device_context);
	}
}

static void gpu_close(GpuView *v)
{
	gpu_window_stop(v);
	if(v->wwake)
	{
		CloseHandle(v->wwake);
		DeleteCriticalSection(&v->wlock);
		v->wwake = NULL;
	}
	gpu_target_clear(v);
	if(v->fsr_open)
		fsr_close(&v->fsr);
	if(v->ai_open)
		ai_close(&v->ai);
	gpu_views_clear(v);
	if(v->crop)
		ID3D11Texture2D_Release(v->crop);
	if(v->out)
		ID3D11VideoProcessorOutputView_Release(v->out);
	if(v->vp)
		ID3D11VideoProcessor_Release(v->vp);
	if(v->vpe)
		ID3D11VideoProcessorEnumerator_Release(v->vpe);
	gpu_shared_clear(v);
	if(v->swap)
		IDXGISwapChain_Release(v->swap);
	FG_RELEASE(v->wctx);
	FG_RELEASE(v->wdev);
	if(v->vctx1)
		ID3D11VideoContext1_Release(v->vctx1);
	if(v->vctx)
		ID3D11VideoContext_Release(v->vctx);
	if(v->vdev)
		ID3D11VideoDevice_Release(v->vdev);
	memset(v, 0, sizeof(*v));
}

static bool gpu_open(GpuView *v, SDL_Window *window, AVBufferRef *device)
{
	memset(v, 0, sizeof(*v));
	SDL_SysWMinfo info;
	SDL_VERSION(&info.version);
	if(!device || !SDL_GetWindowWMInfo(window, &info))
		return false;
	v->hwnd = info.info.win.window;
	v->hw = ((AVHWDeviceContext *)device->data)->hwctx;
	IDXGIDevice *dxgi = NULL;
	IDXGIAdapter *adapter = NULL;
	IDXGIFactory *factory = NULL;
	bool ok = SUCCEEDED(ID3D11Device_QueryInterface(v->hw->device, &IID_ID3D11VideoDevice, (void **)&v->vdev))
		&& SUCCEEDED(ID3D11DeviceContext_QueryInterface(v->hw->device_context, &IID_ID3D11VideoContext, (void **)&v->vctx))
		&& SUCCEEDED(ID3D11Device_QueryInterface(v->hw->device, &IID_IDXGIDevice, (void **)&dxgi))
		&& SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter))
		&& SUCCEEDED(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory, (void **)&factory));
	DXGI_ADAPTER_DESC adesc;
	if(ok && SUCCEEDED(IDXGIAdapter_GetDesc(adapter, &adesc)))
	{
		v->vendor = adesc.VendorId;
		// The others too: with the screen plugged into the motherboard, the card that draws isn't the fast one
		CHIAKI_LOGI(&g.log, "Graphics card: %ls, %u MB of its own", adesc.Description, (unsigned)(adesc.DedicatedVideoMemory >> 20));
		IDXGIAdapter *other = NULL;
		for(UINT i = 0; i < 8 && SUCCEEDED(IDXGIFactory_EnumAdapters(factory, i, &other)); i++)
		{
			DXGI_ADAPTER_DESC o;
			if(SUCCEEDED(IDXGIAdapter_GetDesc(other, &o)) && (o.VendorId != adesc.VendorId || o.DeviceId != adesc.DeviceId) && o.VendorId != 0x1414) // Microsoft's own, drawn by the processor
				CHIAKI_LOGI(&g.log, "Graphics card not used: %ls, %u MB of its own", o.Description, (unsigned)(o.DedicatedVideoMemory >> 20));
			IDXGIAdapter_Release(other);
		}
	}
	if(ok && FAILED(ID3D11VideoContext_QueryInterface(v->vctx, &IID_ID3D11VideoContext1, (void **)&v->vctx1)))
		v->vctx1 = NULL;
	if(ok)
	{
		// The blit model, like SDL's own drawing, so Discord can capture the window the same way
		DXGI_SWAP_CHAIN_DESC desc = { 0 };
		desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 1;
		desc.OutputWindow = v->hwnd;
		desc.Windowed = TRUE;
		desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
		IDXGIDevice1 *wdxgi = NULL;
		if(SUCCEEDED(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &v->wdev, NULL, &v->wctx))
			&& SUCCEEDED(ID3D11Device_QueryInterface(v->wdev, &IID_IDXGIDevice1, (void **)&wdxgi)))
			IDXGIDevice1_SetMaximumFrameLatency(wdxgi, 1); // three by default, which showed pictures up to 50 ms late
		FG_RELEASE(wdxgi);
		v->wwake = CreateEventW(NULL, FALSE, FALSE, NULL);
		if(v->wwake)
			InitializeCriticalSection(&v->wlock);
		bool own = true;
#ifdef PSSTREAM_TEST
		own = !GetEnvironmentVariableW(L"PSSTREAM_TEST_ONE_DEVICE", NULL, 0);
#endif
		if(!own || !v->wwake || !v->wdev || !gpu_shared_make(v, 64, 64) || FAILED(IDXGIFactory_CreateSwapChain(factory, (IUnknown *)v->wdev, &desc, &v->swap)) || !gpu_window_start(v))
		{
			CHIAKI_LOGW(&g.log, "The window can't have a graphics device of its own, drawing on the decoder's");
			gpu_shared_clear(v);
			FG_RELEASE(v->swap);
			FG_RELEASE(v->wctx);
			FG_RELEASE(v->wdev);
			v->hw->lock(v->hw->lock_ctx);
			ok = SUCCEEDED(IDXGIFactory_CreateSwapChain(factory, (IUnknown *)v->hw->device, &desc, &v->swap));
			v->hw->unlock(v->hw->lock_ctx);
		}
		if(ok)
			IDXGIFactory_MakeWindowAssociation(factory, v->hwnd, DXGI_MWA_NO_ALT_ENTER); // F11 stays SDL's
	}
	if(factory)
		IDXGIFactory_Release(factory);
	if(adapter)
		IDXGIAdapter_Release(adapter);
	if(dxgi)
		IDXGIDevice_Release(dxgi);
	if(!ok)
		gpu_close(v);
	return ok;
}

// Fits the picture into the window without stretching it, with black bars where it doesn't fill
static RECT gpu_fit(int src_w, int src_h, int out_w, int out_h)
{
	RECT r = { 0, 0, out_w, out_h };
	if((long long)out_w * src_h > (long long)out_h * src_w)
	{
		int w = (int)((long long)out_h * src_w / src_h);
		r.left = (out_w - w) / 2;
		r.right = r.left + w;
	}
	else
	{
		int h = (int)((long long)out_w * src_h / src_w);
		r.top = (out_h - h) / 2;
		r.bottom = r.top + h;
	}
	return r;
}

#define VENDOR_NVIDIA 0x10de
#define AI_MAX_MS 8.0 // half of the time between two pictures at 60 a second

// On an RTX card the driver's Video Super Resolution enlarges the picture with the tensor cores and
// cleans up the blocky, blurry parts compression leaves, instead of a plain stretch. A 720p stream on
// a 1080p screen comes out much sharper. It works when "RTX video enhancement" is on in the NVIDIA
// settings, and the driver leaves the picture as it was on cards that don't have it.
static void gpu_super_resolution(GpuView *v, int src_w, int src_h, int dest_w, int dest_h)
{
	if(v->vendor != VENDOR_NVIDIA || v->upscale != UPSCALE_RTX)
		return;
#ifdef PSSTREAM_TEST
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_NO_VSR", NULL, 0))
		return;
#endif
	// The extension mpv and Chromium use: version 1, method 2 (super resolution), on
	static const GUID nvidia_ppe = { 0xd43ce1b3, 0x1f4b, 0x48ac, { 0xba, 0xee, 0xc3, 0xc2, 0x53, 0x75, 0xe6, 0xf7 } };
	struct { UINT version, method, enable; } vsr = { 1, 2, 1 };
	HRESULT hr = ID3D11VideoContext_VideoProcessorSetStreamExtension(v->vctx, v->vp, 0, &nvidia_ppe, sizeof(vsr), &vsr);
	if(v->vsr_logged != dest_w)
	{
		v->vsr_logged = dest_w;
		CHIAKI_LOGI(&g.log, "NVIDIA RTX Video Super Resolution for %dx%d drawn at %dx%d: %s (0x%08lx)",
				src_w, src_h, dest_w, dest_h, SUCCEEDED(hr) ? "on" : "not available", (unsigned long)hr);
	}
}

// Must be called with the device lock held
static bool gpu_prepare(GpuView *v, const AVFrame *f, int out_w, int out_h)
{
	if(f->width != v->src_w || f->height != v->src_h || out_w != v->out_w || out_h != v->out_h || !v->vp || v->upscale != v->prepared_upscale || !v->sharpen != !v->prepared_sharpen || !v->vivid != !v->prepared_vivid)
	{
		v->prepared_sharpen = v->sharpen;
		v->prepared_vivid = v->vivid;
		v->prepared_upscale = v->upscale;
		v->dest = gpu_fit(f->width, f->height, out_w, out_h);
		// FSR only enlarges, but its sharpening goes on top of the others too when asked for
		bool enlarge = (v->upscale == UPSCALE_FSR || v->upscale == UPSCALE_AI) && v->dest.right - v->dest.left > f->width;
		v->by_fsr = (enlarge || v->sharpen || v->vivid) && !v->fsr_failed;
		v->rgb_w = enlarge ? f->width : v->dest.right - v->dest.left;
		v->rgb_h = enlarge ? f->height : v->dest.bottom - v->dest.top;
		if(v->by_fsr && !v->fsr_open)
		{
			v->fsr_open = fsr_open(&v->fsr, v->hw->device, v->hw->device_context);
			v->by_fsr = v->fsr_open;
			v->fsr_failed = !v->fsr_open;
			if(v->fsr_failed)
				CHIAKI_LOGW(&g.log, "FSR isn't available: %s", v->fsr.error);
		}
		if(v->by_fsr && enlarge)
			CHIAKI_LOGI(&g.log, "%s draws %dx%d at %ldx%ld", v->upscale == UPSCALE_AI && !v->ai_failed ? "The app's AI" : "FSR", f->width, f->height, v->dest.right - v->dest.left, v->dest.bottom - v->dest.top);
		gpu_target_clear(v);
		if(v->vp)
			ID3D11VideoProcessor_Release(v->vp);
		if(v->vpe)
			ID3D11VideoProcessorEnumerator_Release(v->vpe);
		v->vp = NULL;
		v->vpe = NULL;
		gpu_views_clear(v); // views belong to the enumerator they were made with
		if(v->out)
			ID3D11VideoProcessorOutputView_Release(v->out);
		v->out = NULL;
		v->have_out = false;
		D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc = { 0 };
		desc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
		desc.InputWidth = f->width;
		desc.InputHeight = f->height;
		desc.OutputWidth = v->by_fsr ? v->rgb_w : out_w;
		desc.OutputHeight = v->by_fsr ? v->rgb_h : out_h;
		desc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
		if(FAILED(ID3D11VideoDevice_CreateVideoProcessorEnumerator(v->vdev, &desc, &v->vpe))
			|| FAILED(ID3D11VideoDevice_CreateVideoProcessor(v->vdev, v->vpe, 0, &v->vp)))
			return false;
		// Driver touch-ups like noise reduction cost time and aren't wanted on game footage
		ID3D11VideoContext_VideoProcessorSetStreamAutoProcessingMode(v->vctx, v->vp, 0, FALSE);
		ID3D11VideoContext_VideoProcessorSetStreamFrameFormat(v->vctx, v->vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
		D3D11_VIDEO_COLOR black = { .RGBA = { 0, 0, 0, 1 } };
		ID3D11VideoContext_VideoProcessorSetOutputBackgroundColor(v->vctx, v->vp, FALSE, &black);
		D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb = { 0 }; // full range RGB out
		ID3D11VideoContext_VideoProcessorSetOutputColorSpace(v->vctx, v->vp, &rgb);
		if(v->vctx1)
			ID3D11VideoContext1_VideoProcessorSetOutputColorSpace1(v->vctx1, v->vp, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
		// The decoder's textures are taller than the picture: rows are padded to a multiple of 16, or 128
		// for H.265, so 1080p H.265 comes in a 1152-row texture. Without a source rectangle the padding
		// was scaled in too and showed as a black band along the bottom.
		RECT src = { 0, 0, f->width, f->height };
		ID3D11VideoContext_VideoProcessorSetStreamSourceRect(v->vctx, v->vp, 0, TRUE, &src);
		RECT rgb_whole = { 0, 0, v->rgb_w, v->rgb_h };
		RECT dest = v->by_fsr ? rgb_whole : v->dest;
		ID3D11VideoContext_VideoProcessorSetStreamDestRect(v->vctx, v->vp, 0, TRUE, &dest);
		RECT target = { 0, 0, v->by_fsr ? v->rgb_w : out_w, v->by_fsr ? v->rgb_h : out_h };
		ID3D11VideoContext_VideoProcessorSetOutputTargetRect(v->vctx, v->vp, TRUE, &target);
		if(!enlarge)
			gpu_super_resolution(v, f->width, f->height, dest.right - dest.left, dest.bottom - dest.top);
		v->src_w = f->width;
		v->src_h = f->height;
	}
	if(!v->have_out)
	{
		// With a window device there are three pictures to draw into, and its thread sizes the window's buffer
		ID3D11Texture2D *back = NULL;
		if(v->wdev)
		{
			gpu_shared_views_clear(v);
			if(out_w > v->shared_w || out_h > v->shared_h)
			{
				gpu_window_stop(v);
				if(!gpu_shared_make(v, out_w, out_h) || !gpu_window_start(v))
					return false;
			}
		}
		else if(FAILED(IDXGISwapChain_ResizeBuffers(v->swap, 0, out_w, out_h, DXGI_FORMAT_UNKNOWN, 0))
			|| FAILED(IDXGISwapChain_GetBuffer(v->swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
			return false;
		HRESULT hr = S_OK;
		if(v->by_fsr)
		{
			D3D11_TEXTURE2D_DESC rd = { .Width = (UINT)v->rgb_w, .Height = (UINT)v->rgb_h, .MipLevels = 1, .ArraySize = 1, .Format = DXGI_FORMAT_B8G8R8A8_UNORM,
				.SampleDesc = { 1, 0 }, .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE };
			if(back)
				hr = ID3D11Device_CreateRenderTargetView(v->hw->device, (ID3D11Resource *)back, NULL, &v->target);
			for(int i = 0; i < 3 && !back && SUCCEEDED(hr); i++)
				hr = ID3D11Device_CreateRenderTargetView(v->hw->device, (ID3D11Resource *)v->shared[i].tex, NULL, &v->shared[i].target);
			if(SUCCEEDED(hr))
				hr = ID3D11Device_CreateTexture2D(v->hw->device, &rd, NULL, &v->rgb);
			if(SUCCEEDED(hr))
				hr = ID3D11Device_CreateShaderResourceView(v->hw->device, (ID3D11Resource *)v->rgb, NULL, &v->rgb_in);
		}
		D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC desc = { .ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D };
		if(SUCCEEDED(hr) && (v->by_fsr || back))
			hr = ID3D11VideoDevice_CreateVideoProcessorOutputView(v->vdev, (ID3D11Resource *)(v->by_fsr ? v->rgb : back), v->vpe, &desc, &v->out);
		for(int i = 0; i < 3 && !v->by_fsr && !back && SUCCEEDED(hr); i++)
			hr = ID3D11VideoDevice_CreateVideoProcessorOutputView(v->vdev, (ID3D11Resource *)v->shared[i].tex, v->vpe, &desc, &v->shared[i].out);
		FG_RELEASE(back);
		if(FAILED(hr))
			return false;
		v->have_out = true;
		v->out_w = out_w;
		v->out_h = out_h;
	}
	// An untagged stream gets BT.601, SDL's default, so the picture looks the same on both paths
	bool bt709 = f->colorspace == AVCOL_SPC_BT709;
	D3D11_VIDEO_PROCESSOR_COLOR_SPACE yuv = { 0 };
	yuv.YCbCr_Matrix = bt709;
	yuv.Nominal_Range = f->color_range == AVCOL_RANGE_JPEG ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255 : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
	ID3D11VideoContext_VideoProcessorSetStreamColorSpace(v->vctx, v->vp, 0, &yuv);
	if(v->vctx1)
	{
		bool full = f->color_range == AVCOL_RANGE_JPEG;
		DXGI_COLOR_SPACE_TYPE cs = bt709 ? (full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709)
			: (full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601);
		ID3D11VideoContext1_VideoProcessorSetStreamColorSpace1(v->vctx1, v->vp, 0, cs);
	}
	return true;
}

// The decoder reuses a handful of texture slices, so their views are made once and kept
static ID3D11VideoProcessorInputView *gpu_input(GpuView *v, ID3D11Texture2D *tex, UINT slice)
{
	for(int i = 0; i < v->in_count; i++)
		if(v->in_tex[i] == tex && v->in_slice[i] == slice)
			return v->in[i];
	if(v->in_count == GPU_VIEWS)
		gpu_views_clear(v);
	D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC desc = { .ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D };
	desc.Texture2D.ArraySlice = slice;
	ID3D11VideoProcessorInputView *view = NULL;
	if(FAILED(ID3D11VideoDevice_CreateVideoProcessorInputView(v->vdev, (ID3D11Resource *)tex, v->vpe, &desc, &view)))
		return NULL;
	v->in[v->in_count] = view;
	v->in_tex[v->in_count] = tex;
	v->in_slice[v->in_count] = slice;
	v->in_count++;
	return view;
}

// The decoder's textures are taller than the picture: 720p can come in a 736-row texture, 1080p in
// 1088 rows, 1080p H.265 in 1152. A source rectangle should keep the extra rows out, but some
// drivers ignore it, and a real PS5 stream showed a green band with garbage along the bottom. So
// the picture alone is copied into a texture of its own size, and that is what gets drawn.
// Must be called with the device lock held. Returns NULL to draw the decoder's texture as before.
static ID3D11VideoProcessorInputView *gpu_visible(GpuView *v, const AVFrame *f, ID3D11Texture2D *tex, UINT slice)
{
#ifdef PSSTREAM_TEST
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_NO_CROP", NULL, 0))
		return NULL;
#endif
	if(v->crop_failed)
		return NULL;
	D3D11_TEXTURE2D_DESC td;
	ID3D11Texture2D_GetDesc(tex, &td);
	if(td.Width <= (UINT)f->width && td.Height <= (UINT)f->height)
		return NULL; // no padding to keep out
	if(v->crop && (v->crop_w != f->width || v->crop_h != f->height))
	{
		if(v->crop_in)
			ID3D11VideoProcessorInputView_Release(v->crop_in);
		v->crop_in = NULL;
		ID3D11Texture2D_Release(v->crop);
		v->crop = NULL;
	}
	if(!v->crop)
	{
		D3D11_TEXTURE2D_DESC cd = { .Width = (UINT)f->width, .Height = (UINT)f->height, .MipLevels = 1, .ArraySize = 1,
			.Format = td.Format, .SampleDesc = { 1, 0 }, .Usage = D3D11_USAGE_DEFAULT };
		UINT binds[2] = { D3D11_BIND_DECODER, 0 };
		for(int i = 0; i < 2 && !v->crop; i++)
		{
			cd.BindFlags = binds[i];
			if(FAILED(ID3D11Device_CreateTexture2D(v->hw->device, &cd, NULL, &v->crop)))
				v->crop = NULL;
		}
		if(!v->crop)
		{
			v->crop_failed = true;
			CHIAKI_LOGW(&g.log, "Video: couldn't make a %dx%d texture for the picture, drawing the decoder's %ux%u one", f->width, f->height, td.Width, td.Height);
			return NULL;
		}
		v->crop_w = f->width;
		v->crop_h = f->height;
		CHIAKI_LOGI(&g.log, "Video: decoder texture is %ux%u, drawing only the %dx%d picture", td.Width, td.Height, f->width, f->height);
	}
	if(!v->crop_in)
	{
		D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC desc = { .ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D };
		if(FAILED(ID3D11VideoDevice_CreateVideoProcessorInputView(v->vdev, (ID3D11Resource *)v->crop, v->vpe, &desc, &v->crop_in)))
		{
			v->crop_in = NULL;
			v->crop_failed = true;
			CHIAKI_LOGW(&g.log, "Video: the GPU can't draw from a copy of the picture, drawing the decoder's texture");
			return NULL;
		}
	}
	// Planar formats copy in whole chroma pairs, so the box stays on even rows and columns
	D3D11_BOX box = { 0, 0, 0, (UINT)f->width & ~1u, (UINT)f->height & ~1u, 1 };
	ID3D11DeviceContext_CopySubresourceRegion(v->hw->device_context, (ID3D11Resource *)v->crop, 0, 0, 0, 0,
		(ID3D11Resource *)tex, slice * td.MipLevels, &box);
	return v->crop_in;
}

// Draws frame f, or with `made` the picture made between f and the one after it. `fresh` unless it's the
// same picture once more.
static bool gpu_draw(GpuView *v, const AVFrame *f, ID3D11Texture2D *made, bool fresh)
{
#ifdef PSSTREAM_TEST
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_GPU_FAIL", NULL, 0))
		return false;
#endif
	RECT client;
	GetClientRect(v->hwnd, &client);
	if(client.right <= 0 || client.bottom <= 0)
		return true; // minimized, nothing to draw into
	v->hw->lock(v->hw->lock_ctx);
	bool ok = gpu_prepare(v, f, client.right, client.bottom);
	if(!ok && v->by_fsr)
	{
		CHIAKI_LOGW(&g.log, "FSR couldn't be set up, enlarging the picture without it");
		v->fsr_failed = true;
		v->prepared_upscale = -1;
		ok = gpu_prepare(v, f, client.right, client.bottom);
	}
	ID3D11VideoProcessorInputView *in = ok && made ? gpu_input(v, made, 0) : ok ? gpu_visible(v, f, (ID3D11Texture2D *)f->data[0], (UINT)(intptr_t)f->data[1]) : NULL;
	if(ok && !in && !made)
		in = gpu_input(v, (ID3D11Texture2D *)f->data[0], (UINT)(intptr_t)f->data[1]);
	// On its own, 0.4 to 0.7 brought FSR closest to a real 1080p picture
	// The top of the slider is half of what RCAS can do. People set it to 100%, and all of it took RTX's picture
	// from 0.974 to 0.925 of the original (SSIM). The first fifth, with the default at its end, is as it was.
	float sharp = v->sharpen <= SHARPEN_DEFAULT ? v->sharpen / 100.0f : 0.2f + (v->sharpen - SHARPEN_DEFAULT) * 0.3f / (100 - SHARPEN_DEFAULT);
	// The network draws edges sharp by itself. Until its shaders are ready, or where it can't run, FSR does it.
	Ai *ai = NULL;
	if(ok && v->by_fsr && v->upscale == UPSCALE_AI && !v->ai_failed && v->rgb_w < v->dest.right - v->dest.left && ai_ready())
	{
		if(!v->ai_open && !(v->ai_open = ai_open(&v->ai, v->hw->device, v->hw->device_context)))
		{
			v->ai_failed = true;
			CHIAKI_LOGW(&g.log, "The app's AI isn't available, using FSR: %s", v->ai.error);
		}
		if(v->ai_open && v->ai.drawn > 60 && v->ai.gpu_ms > AI_MAX_MS)
		{
			v->ai_failed = true;
			CHIAKI_LOGW(&g.log, "The app's AI takes %.1f ms for each picture on this graphics card, using FSR", v->ai.gpu_ms);
			set_status(L"AI büyütme bu ekran kartına ağır geldi, FSR ile devam ediyor");
		}
		if(v->ai_open && v->ai.drawn == 300)
			CHIAKI_LOGI(&g.log, "The app's AI takes %.1f ms for each picture", v->ai.gpu_ms);
		ai = v->ai_open && !v->ai_failed ? &v->ai : NULL;
	}
	if(v->upscale == UPSCALE_FSR || (v->upscale == UPSCALE_AI && !ai))
		sharp = 0.4f + sharp * 0.6f;
	int at = -1;
	if(in && v->wdev)
	{
		// One that is neither waiting nor on its way to the screen
		EnterCriticalSection(&v->wlock);
		for(at = 0; at == v->waiting || at == v->showing; at++)
			;
		LeaveCriticalSection(&v->wlock);
		if(IDXGIKeyedMutex_AcquireSync(v->shared[at].turn, 0, 500) != S_OK)
			ok = false;
	}
	if(ok && in)
	{
		D3D11_VIDEO_PROCESSOR_STREAM stream = { .Enable = TRUE, .pInputSurface = in };
		ok = SUCCEEDED(ID3D11VideoContext_VideoProcessorBlt(v->vctx, v->vp, at >= 0 && !v->by_fsr ? v->shared[at].out : v->out, 0, 1, &stream))
			&& (!v->by_fsr || fsr_draw(&v->fsr, v->rgb_in, v->rgb_w, v->rgb_h, at >= 0 ? v->shared[at].target : v->target, v->dest, sharp, v->vivid / 100.0f, ai));
		if(at >= 0)
			IDXGIKeyedMutex_ReleaseSync(v->shared[at].turn, 0);
		else if(ok)
		{
#ifdef PSSTREAM_TEST
			test_slow_screen();
#endif
			ok = SUCCEEDED(IDXGISwapChain_Present(v->swap, 0, 0));
		}
	}
	v->hw->unlock(v->hw->lock_ctx);
	if(!ok || !in || v->wfailed)
		return false;
	if(at >= 0)
	{
		v->shared[at].w = v->out_w;
		v->shared[at].h = v->out_h;
		v->shared[at].number = fresh ? ++v->number : v->number;
		v->drawn = at;
		EnterCriticalSection(&v->wlock);
		v->waiting = at;
		LeaveCriticalSection(&v->wlock);
		SetEvent(v->wwake);
	}
	return true;
}

#ifdef PSSTREAM_TEST
static void gpu_shot(GpuView *v, const char *path)
{
	ID3D11Texture2D *back = NULL, *copy = NULL;
	if(v->wdev)
	{
		back = v->shared[v->drawn].tex;
		ID3D11Texture2D_AddRef(back);
	}
	else if(FAILED(IDXGISwapChain_GetBuffer(v->swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
		return;
	D3D11_TEXTURE2D_DESC desc;
	ID3D11Texture2D_GetDesc(back, &desc);
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	desc.MiscFlags = 0;
	D3D11_MAPPED_SUBRESOURCE map;
	ID3D11Device *dev = v->hw->device;
	ID3D11DeviceContext *ctx = v->hw->device_context;
	v->hw->lock(v->hw->lock_ctx);
	if(v->wdev)
		IDXGIKeyedMutex_AcquireSync(v->shared[v->drawn].turn, 0, 500);
	if(SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &desc, NULL, &copy)))
	{
		ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)back);
		if(SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map)))
		{
			SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(map.pData, v->out_w, v->out_h, 32, map.RowPitch, SDL_PIXELFORMAT_ARGB8888);
			SDL_SaveBMP(s, path);
			SDL_FreeSurface(s);
			ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);
		}
		ID3D11Texture2D_Release(copy);
	}
	if(v->wdev)
		IDXGIKeyedMutex_ReleaseSync(v->shared[v->drawn].turn, 0);
	v->hw->unlock(v->hw->lock_ctx);
	ID3D11Texture2D_Release(back);
}
#endif

#define MINI_W 400
#define MINI_MIN_W 200
#define MINI_EDGE 7
#define MINI_MARGIN 16

// While the video window is dragged bigger or smaller, its inside keeps the picture's shape, so the
// picture fills it with no bars at the sides or top and bottom. Maximizing or snapping can still give
// it another shape; F11 fills the screen.
static LRESULT CALLBACK video_sizing_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref)
{
	(void)id;
	const SIZE *pic = (const SIZE *)ref;
	if(g.mini && msg == WM_NCHITTEST)
	{
		// No title bar to take hold of, so the picture itself moves the window and its edges size it
		RECT r;
		GetWindowRect(hwnd, &r);
		int x = (short)LOWORD(lp), y = (short)HIWORD(lp), edge = S(MINI_EDGE);
		bool left = x < r.left + edge, right = x >= r.right - edge, top = y < r.top + edge, bottom = y >= r.bottom - edge;
		return top ? (left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP) : bottom ? (left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM)
			: left ? HTLEFT : right ? HTRIGHT : HTCAPTION;
	}
	if(g.mini && msg == WM_NCLBUTTONDBLCLK)
	{
		g.mini = 0;
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
		return 0;
	}
	if(g.mini && msg == WM_GETMINMAXINFO)
	{
		LRESULT res = DefSubclassProc(hwnd, msg, wp, lp);
		((MINMAXINFO *)lp)->ptMinTrackSize = (POINT){ S(MINI_MIN_W), S(MINI_MIN_W) * 9 / 16 };
		return res;
	}
	if(msg == WM_SIZING && pic->cx > 0 && pic->cy > 0)
	{
		RECT *r = (RECT *)lp, win, client;
		GetWindowRect(hwnd, &win);
		GetClientRect(hwnd, &client);
		int frame_w = (win.right - win.left) - client.right, frame_h = (win.bottom - win.top) - client.bottom;
		// No taller than the screen has room for, or the bottom of the picture ends up under the taskbar
		MONITORINFO mi = { sizeof(mi) };
		if(GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
		{
			int max_h = mi.rcWork.bottom - mi.rcWork.top, max_w = MulDiv(max_h - frame_h, pic->cx, pic->cy) + frame_w;
			if(wp == WMSZ_TOP && r->bottom - r->top > max_h)
				r->top = r->bottom - max_h;
			else if(wp == WMSZ_BOTTOM && r->bottom - r->top > max_h)
				r->bottom = r->top + max_h;
			else if(wp != WMSZ_TOP && wp != WMSZ_BOTTOM && r->right - r->left > max_w)
			{
				if(wp == WMSZ_LEFT || wp == WMSZ_TOPLEFT || wp == WMSZ_BOTTOMLEFT)
					r->left = r->right - max_w;
				else
					r->right = r->left + max_w;
			}
		}
		if(wp == WMSZ_TOP || wp == WMSZ_BOTTOM)
			r->right = r->left + MulDiv(r->bottom - r->top - frame_h, pic->cx, pic->cy) + frame_w;
		else
		{
			int h = MulDiv(r->right - r->left - frame_w, pic->cy, pic->cx) + frame_h;
			if(wp == WMSZ_TOPLEFT || wp == WMSZ_TOPRIGHT)
				r->top = r->bottom - h;
			else
				r->bottom = r->top + h;
		}
	}
	return DefSubclassProc(hwnd, msg, wp, lp);
}

// A window as wide as the screen is taller than the screen once the title bar is added, so the bottom
// of the picture sat under the taskbar. This makes it small enough to show whole, and moves it back
// onto the screen if it was made smaller.
static void video_fit_screen(SDL_Window *window, int pic_w, int pic_h)
{
	SDL_SysWMinfo info;
	SDL_VERSION(&info.version);
	if(pic_w <= 0 || pic_h <= 0 || (SDL_GetWindowFlags(window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED))
			|| !SDL_GetWindowWMInfo(window, &info))
		return;
	HWND hwnd = info.info.win.window;
	MONITORINFO mi = { sizeof(mi) };
	RECT win, client;
	if(!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi) || !GetWindowRect(hwnd, &win) || !GetClientRect(hwnd, &client))
		return;
	int frame_w = (win.right - win.left) - client.right, frame_h = (win.bottom - win.top) - client.bottom;
	int room_w = mi.rcWork.right - mi.rcWork.left - frame_w, room_h = mi.rcWork.bottom - mi.rcWork.top - frame_h;
	int max_w = MulDiv(room_h, pic_w, pic_h);
	if(max_w > room_w)
		max_w = room_w;
	if(max_w < 320 || client.right <= max_w)
		return;
	CHIAKI_LOGI(&g.log, "Video window %ldx%ld is bigger than the screen has room for, now %dx%d", client.right, client.bottom, max_w, MulDiv(max_w, pic_h, pic_w));
	SDL_SetWindowSize(window, max_w, MulDiv(max_w, pic_h, pic_w));
	if(!GetWindowRect(hwnd, &win))
		return;
	int x = win.left, y = win.top;
	if(win.right > mi.rcWork.right)
		x -= win.right - mi.rcWork.right;
	if(win.bottom > mi.rcWork.bottom)
		y -= win.bottom - mi.rcWork.bottom;
	if(x < mi.rcWork.left)
		x = mi.rcWork.left;
	if(y < mi.rcWork.top)
		y = mi.rcWork.top;
	if(x != win.left || y != win.top)
		SetWindowPos(hwnd, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Called when the stream's size is known or changes: brings a plain window to the picture's shape
static void video_shape_set(SDL_Window *window, SIZE *shape, int w, int h)
{
	shape->cx = w;
	shape->cy = h;
	if(w <= 0 || h <= 0 || (SDL_GetWindowFlags(window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)))
		return;
	int win_w, win_h;
	SDL_GetWindowSize(window, &win_w, &win_h);
	int want = (int)((long long)win_w * h / w);
	if(abs(want - win_h) > 1)
		SDL_SetWindowSize(window, win_w, want);
	video_fit_screen(window, w, h);
}

// The mini window: no frame, above everything else, in a corner. Its own place and size are remembered
// apart from the normal window's. `normal` is where that one was. Nothing here takes the focus from what
// the user is doing in another program.
static void mini_place_save(HWND hwnd)
{
	RECT r;
	if(!GetWindowRect(hwnd, &r))
		return;
	config_set_int("mini_x", r.left);
	config_set_int("mini_y", r.top);
	config_set_int("mini_w", r.right - r.left);
}

static void mini_set(SDL_Window *window, HWND hwnd, const SIZE *pic, bool on, RECT *normal)
{
	HWND layer = on ? HWND_TOPMOST : HWND_NOTOPMOST;
#ifdef PSSTREAM_TEST
	layer = HWND_BOTTOM; // never above what the user is doing
#endif
	if(!on)
	{
		mini_place_save(hwnd);
		SDL_SetWindowBordered(window, SDL_TRUE);
		SetWindowPos(hwnd, layer, normal->left, normal->top, normal->right - normal->left, normal->bottom - normal->top, SWP_NOACTIVATE | SWP_FRAMECHANGED);
		return;
	}
	GetWindowRect(hwnd, normal);
	MONITORINFO mi = { sizeof(mi) };
	GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
	int w = config_int("mini_w", S(MINI_W), S(MINI_MIN_W), 16384);
	if(w > (mi.rcWork.right - mi.rcWork.left) / 2)
		w = (mi.rcWork.right - mi.rcWork.left) / 2;
	int h = MulDiv(w, pic->cy, pic->cx);
	int x = config_int("mini_x", 99999, -32768, 32767), y = config_int("mini_y", 99999, -32768, 32767);
	// Its middle has to be on a screen, or it was left on one that's gone
	POINT middle = { x + w / 2, y + h / 2 };
	if(x == 99999 || y == 99999 || !MonitorFromPoint(middle, MONITOR_DEFAULTTONULL))
	{
		x = mi.rcWork.right - w - S(MINI_MARGIN);
		y = mi.rcWork.bottom - h - S(MINI_MARGIN);
	}
	SDL_SetWindowBordered(window, SDL_FALSE);
	SetWindowPos(hwnd, layer, x, y, w, h, SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

static double now_ms(void)
{
	static LARGE_INTEGER freq;
	if(!freq.QuadPart)
		QueryPerformanceFrequency(&freq);
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return t.QuadPart * 1000.0 / freq.QuadPart;
}

#define FG_MADE_MAX 3
// How many made pictures the screen can show between every two: one at 30 a second on a 60 Hz screen, three on 120 Hz
static int screen_room(HWND hwnd, double stream_fps)
{
	MONITORINFOEXW mi = { .cbSize = sizeof(mi) };
	DEVMODEW mode = { .dmSize = sizeof(mode) };
	if(!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), (MONITORINFO *)&mi) || !EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &mode)
		|| mode.dmDisplayFrequency <= 1) // 0 and 1 mean "the default"
		return FG_MADE_MAX;
	int room = (int)(mode.dmDisplayFrequency / stream_fps + 0.4) - 1;
	return room < 0 ? 0 : room > FG_MADE_MAX ? FG_MADE_MAX : room;
}

// The graphics card may take this share of the time between two of the PS5's pictures
#define FG_GPU_SHARE 0.42 // 0.3 sent a Radeon RX 9060 XT the light way at 1080p60 for 6.9 ms of 16.7
#define FG_GPU_SHARE_BEHIND 0.3 // from here on a card that shows too few is taken to be too slow
// Past that it does the light way, and only past this it stops: the made picture has to be done before the
// PS5's own follows half a picture later. A card with little to do runs slowly and takes longer than it
// could, so the time alone says little: an RX 9060 XT took 5.3 ms on 2026-12-22 and was switched off at 5.
// In between, what reaches the screen decides.
#define FG_GPU_SHARE_MAX 0.45
// After a longer gap than this many pictures the two around it have too little to do with each other
#define FG_GAP_PICTURES 2.5
#define FG_CAPPED_REST_MS 300000.0

// A driver update, a driver that crashed or a card that was switched off takes the graphics device away for good:
// nothing decodes or draws on it again. The picture stood still then until the app was restarted.
#define GPU_LOST_CHECK_MS 500
#define GPU_LOST_ASK_MS 3000
static bool video_device_lost(void)
{
#ifdef PSSTREAM_TEST
	static int looked;
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_GPU_LOST", NULL, 0) && ++looked > 6)
		return true;
#endif
	if(!g.decoder.hw_device_ctx)
		return false;
	AVHWDeviceContext *device = (AVHWDeviceContext *)g.decoder.hw_device_ctx->data;
	return device->type == AV_HWDEVICE_TYPE_D3D11VA && ID3D11Device_GetDeviceRemovedReason(((AVD3D11VADeviceContext *)device->hwctx)->device) != S_OK;
}

static DWORD WINAPI video_thread_main(void *arg)
{
	(void)arg;
	EnterCriticalSection(&g.sdl_lock);
	bool video_ok = SDL_InitSubSystem(SDL_INIT_VIDEO) == 0;
	LeaveCriticalSection(&g.sdl_lock);
	if(!video_ok)
	{
		CHIAKI_LOGE(&g.log, "SDL video failed: %s", SDL_GetError());
		SetEvent(g.video_ready);
		return 1;
	}
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
	char title[128];
	WideCharToMultiByte(CP_UTF8, 0, tr(L"Steadcast - Görüntü"), -1, title, sizeof(title), NULL, NULL);
	// Back where it was last time, so a Discord layout doesn't have to be redone
	int win_x = config_int("video_x", 99999, -32768, 32767), win_y = config_int("video_y", 99999, -32768, 32767);
	POINT win_corner = { win_x + 40, win_y + 40 };
	if(win_x == 99999 || win_y == 99999 || !MonitorFromPoint(win_corner, MONITOR_DEFAULTTONULL))
		win_x = win_y = SDL_WINDOWPOS_CENTERED;
	// The PS5 sends 16:9, so the window opens at that shape and the picture fills it
	int start_w = config_int("video_w", S(960), 320, 16384);
	SDL_Window *window = SDL_CreateWindow(title, win_x, win_y, start_w, start_w * 9 / 16,
			SDL_WINDOW_RESIZABLE | (g.test_hidden ? SDL_WINDOW_HIDDEN : 0));
	SIZE pic_shape = { 16, 9 }; // the stream's own size once a frame says so
	HWND video_hwnd = NULL;
	if(window)
	{
		SDL_SysWMinfo info;
		SDL_VERSION(&info.version);
		if(SDL_GetWindowWMInfo(window, &info) && SetWindowSubclass(info.info.win.window, video_sizing_proc, 1, (DWORD_PTR)&pic_shape))
			video_hwnd = info.info.win.window;
		video_fit_screen(window, pic_shape.cx, pic_shape.cy);
	}
	GpuView gpu;
	bool on_gpu = window && gpu_open(&gpu, window, g.decoder.hw_device_ctx);
	SDL_Renderer *renderer = window && !on_gpu ? SDL_CreateRenderer(window, -1, 0) : NULL;
	AVFrame *last = NULL; // kept for redrawing the window between frames
	if(!renderer && !on_gpu)
	{
		CHIAKI_LOGE(&g.log, "SDL window failed: %s", SDL_GetError());
		set_status(L"Görüntü penceresi açılamadı, ses çalışmaya devam eder");
	}
	SetEvent(g.video_ready);

	SDL_Texture *texture = NULL;
	int tex_w = 0, tex_h = 0, tex_format = AV_PIX_FMT_NONE;
	AVFrame *sw_frame = av_frame_alloc();
	bool dirty = true;
	double stat_pull = 0, stat_copy = 0, stat_upload = 0, stat_present = 0, stat_start = now_ms();
	int stat_frames = 0, stat_lost = 0, stat_windows = 0;
	double stat_loss = 0; // highest packet loss chiaki measured in this window, which it reports to the PS5
	bool fullscreen = false, mini = false;
	RECT normal_place = { 0 }; // of the window before it became the mini one
	LONG pictures = 0, stall_fed = g.frames_fed, stall_pictures = 0, stall_asks = 0;
	double stall_since = now_ms(), stall_asked_at = 0;
	double damaged_since = 0; // when pictures built on a lost frame started coming, 0 while they're whole
	AVFrame *queue[VIDEO_QUEUE_MAX] = { 0 };
	int queue_n = 0;
	double show_at = 0; // when the next queued picture may be drawn
	double frame_ms = 1000.0 / (g.video_stream_fps ? g.video_stream_fps : 30);
	bool window_shown = !g.test_hidden;
	FrameGen fg;
	bool fg_open = false, fg_failed = false;
	int fg_screen = FG_MADE_MAX, fg_said = 0, fg_most = FG_MADE_MAX; // made pictures between two: the screen's limit, what the log says, and what this PC keeps up with
	int made_i = 0, made_of = 1, made_id = 0; // the one on screen, out of how many, and a number of its own
	double made_step = 0;
	ID3D11Texture2D *made = NULL; // on screen between `before` and `last`, until real_at, when the next made one or `last` follows
	double real_at = 0, popped_at = 0, fg_screen_at = -1e9, fg_capped_at = 0;
	int fg_capped = 0; // stats windows in a row in which next to none were shown
	int fg_short = 0; // and in which more than one between every two didn't fit
	int fg_behind = 0; // and in which a slow card left out more than a quarter
	int stat_made = 0;
	bool lost_device = false;
	double lost_checked_at = 0, lost_asked_at = -1e9;
	while((renderer || on_gpu) && !g.video_stop)
	{
		if(!lost_device && now_ms() - lost_checked_at >= GPU_LOST_CHECK_MS)
		{
			lost_checked_at = now_ms();
			lost_device = video_device_lost();
			if(lost_device)
				CHIAKI_LOGW(&g.log, "The graphics driver was reset, connecting again to get the picture back");
		}
		// Asked again until it happens, as a request made before the PS5 answered counts for nothing
		if(lost_device && now_ms() - lost_asked_at >= GPU_LOST_ASK_MS)
		{
			lost_asked_at = now_ms();
			InterlockedExchange(&g.restart_wanted, 1);
			SetEvent(g.wake);
		}
		// Frames going in with no picture coming out: ask the PS5 for a fresh picture to start from,
		// and again every so often until one shows
		LONG fed = g.frames_fed;
		if(pictures != stall_pictures || !g.session_live || !g.connected)
		{
			if(stall_asks && pictures != stall_pictures)
				CHIAKI_LOGI(&g.log, "Video picture back after %.0f ms", now_ms() - stall_since);
			stall_pictures = pictures;
			stall_fed = fed;
			stall_since = now_ms();
			stall_asks = 0;
		}
		else if(fed - stall_fed >= DECODER_STALL_FRAMES && now_ms() - stall_since >= DECODER_STALL_MS
			&& (!stall_asks || now_ms() - stall_asked_at >= DECODER_STALL_RETRY_MS))
		{
			if(!stall_asks)
				CHIAKI_LOGW(&g.log, "Video decoder took %ld frames without giving a picture, asking the PS5 for a fresh one", (long)(fed - stall_fed));
			chiaki_session_request_idr(&g.session);
			stall_asks++;
			stall_asked_at = now_ms();
		}

		// Video turned off keeps the connection and hides the window; on again shows it at once
		bool show_window = g.want_video != 0;
		if(window && !g.test_hidden && show_window != window_shown)
		{
			window_shown = show_window;
			if(show_window)
			{
				SDL_ShowWindow(window);
				dirty = true;
			}
			else
				SDL_HideWindow(window);
			CHIAKI_LOGI(&g.log, "Video window %s", show_window ? "shown" : "hidden");
		}
		if(video_hwnd && (g.mini != 0) != mini)
		{
			if(fullscreen)
				SDL_SetWindowFullscreen(window, 0);
			else if(!mini && (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED))
				SDL_RestoreWindow(window);
			fullscreen = false;
			mini = !mini;
			mini_set(window, video_hwnd, &pic_shape, mini, &normal_place);
			CHIAKI_LOGI(&g.log, "Mini window %s", mini ? "on" : "off");
			dirty = true;
		}
		Settings look = settings_get();
		if(on_gpu && (gpu.upscale != look.upscale || gpu.sharpen != look.sharpen || gpu.vivid != look.vivid))
		{
			gpu.upscale = look.upscale;
			gpu.sharpen = look.sharpen;
			gpu.vivid = look.vivid;
			dirty = true;
		}
		if(look.framegen && now_ms() - fg_screen_at > 2000)
		{
			fg_screen_at = now_ms();
			fg_screen = video_hwnd ? screen_room(video_hwnd, 1000 / frame_ms) : FG_MADE_MAX;
		}
		if(!look.framegen)
		{
			fg_capped_at = 0; // switched off and on again tries anew
			fg_most = FG_MADE_MAX;
			if(fg_failed)
			{
				if(fg_open)
				{
					gpu.hw->lock(gpu.hw->lock_ctx);
					framegen_close(&fg);
					gpu.hw->unlock(gpu.hw->lock_ctx);
				}
				fg_open = fg_failed = false;
				made = NULL;
			}
		}
		else if(fg_capped_at && now_ms() - fg_capped_at > FG_CAPPED_REST_MS)
			fg_capped_at = 0;
		int generate = on_gpu && !fg_failed && !fg_capped_at && g.want_video ? look.framegen : 0;
		generate = generate > fg_screen ? fg_screen : generate;
		generate = generate > fg_most ? fg_most : generate;
		if(generate != fg_said)
		{
			fg_said = generate;
			g.framegen_now = generate;
			if(generate)
				CHIAKI_LOGI(&g.log, "Frame generation on: %d made picture%s between every two (%d asked for, the screen has room for %d)", generate, generate > 1 ? "s" : "", look.framegen, fg_screen);
			else
				CHIAKI_LOGI(&g.log, "Frame generation %s", !look.framegen ? "off"
				: !fg_screen ? "off: this screen can't show twice the pictures" : fg_capped_at ? "off: the made pictures don't reach the screen" : "off for now");
		}
		SDL_Event e;
		int wait_ms = 100;
		if(queue_n || made)
		{
			double left = (made && (!queue_n || real_at < show_at) ? real_at : show_at) - now_ms();
			wait_ms = left <= 0 ? 0 : left >= 100 ? 100 : (int)left + 1;
		}
		if(SDL_WaitEventTimeout(&e, wait_ms))
		{
			do
			{
				if(e.type == SDL_QUIT)
					PostMessageW(g.hwnd, WM_APP_VIDEO_CLOSED, 0, 0);
				else if(e.type == SDL_KEYDOWN && !e.key.repeat && mini && (e.key.keysym.sym == SDLK_F11 || e.key.keysym.sym == SDLK_ESCAPE))
				{
					g.mini = 0;
					PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
				}
				else if(e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_MAXIMIZED && mini)
					SDL_RestoreWindow(window); // Win+Up and the like
				else if(e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_MAXIMIZED && !fullscreen)
				{
					// A maximized window is never 16:9 with the taskbar and title bar taking room, so the
					// picture had bars at the sides. Maximize goes full screen instead; F11 or Esc comes back.
					SDL_RestoreWindow(window);
					fullscreen = true;
					SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
					CHIAKI_LOGI(&g.log, "Video window maximized, going full screen");
					dirty = true;
				}
				else if(e.type == SDL_WINDOWEVENT || e.type == SDL_RENDER_TARGETS_RESET)
					dirty = true;
				else if(e.type == SDL_RENDER_DEVICE_RESET)
				{
					// A GPU reset or switch loses the texture; the next frame builds a new one
					if(texture)
						SDL_DestroyTexture(texture);
					texture = NULL;
					dirty = true;
				}
				else if(e.type == SDL_KEYDOWN && !e.key.repeat && (e.key.keysym.sym == SDLK_F11 || (e.key.keysym.sym == SDLK_ESCAPE && fullscreen)))
				{
					fullscreen = !fullscreen;
					SDL_SetWindowFullscreen(window, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
					dirty = true;
				}
			} while(SDL_PollEvent(&e));
		}
		if(InterlockedExchange(&g.frame_pending, 0))
		{
			// Everything the decoder has, oldest first, into the queue
			for(;;)
			{
				int32_t lost;
				double t0 = now_ms();
				ChiakiFfmpegFrame frame = chiaki_ffmpeg_decoder_pull_frame_one(&g.decoder, &lost);
				AVFrame *f = frame.frame;
				stat_pull += now_ms() - t0;
				stat_lost += lost;
				if(!f)
					break;
				pictures++;
				// A picture decoded against a lost frame comes out smeared, and so does every one built on it
				// until the PS5 sends something whole: that was the oil-painting look of the GTA 6 sessions of
				// 2026-11-19. The last whole picture stays up instead, but not for long, as a picture that
				// moves on smeared is still better than one that stands still.
				if((f->decode_error_flags & 1) && (last || texture || queue_n))
				{
					if(!damaged_since)
						damaged_since = now_ms();
					if(now_ms() - damaged_since < DAMAGED_HOLD_MS)
					{
						av_frame_free(&f);
						InterlockedIncrement(&g.damaged_held);
						continue;
					}
				}
				else
					damaged_since = 0;
				if(queue_n == VIDEO_QUEUE_MAX)
				{
					av_frame_free(&queue[0]);
					memmove(queue, queue + 1, (VIDEO_QUEUE_MAX - 1) * sizeof(queue[0]));
					queue_n--;
				}
				queue[queue_n++] = f;
			}
		}
		// The PS5's own picture follows the made one half a picture later
		if(made && now_ms() >= real_at)
		{
			made = NULL;
			dirty = true;
			// With more than one, the next is made only now. When a picture is already due, that one goes first.
			if(made_i < made_of && !(queue_n > 1) && fg_open)
			{
				made_i++;
				gpu.hw->lock(gpu.hw->lock_ctx);
				made = framegen_make(&fg, (float)made_i / (made_of + 1));
				gpu.hw->unlock(gpu.hw->lock_ctx);
				real_at += made_step;
				made_id++;
				stat_made += made != NULL;
			}
		}
		if(queue_n && now_ms() >= show_at && !made)
		{
			AVFrame *f = queue[0];
			memmove(queue, queue + 1, (VIDEO_QUEUE_MAX - 1) * sizeof(queue[0]));
			queue_n--;
			double spacing = frame_ms * (queue_n ? VIDEO_PACE_BEHIND_SHARE : VIDEO_PACE_SHARE);
			show_at = now_ms() + (spacing > VIDEO_PACE_MIN_MS ? spacing : VIDEO_PACE_MIN_MS);
			double t0;
			if(f && on_gpu && f->format != AV_PIX_FMT_D3D11)
			{
				// Not a frame the GPU path can take, so SDL draws from here on
				CHIAKI_LOGW(&g.log, "Video frame not on the GPU, drawing it with SDL instead");
				av_frame_free(&last);
				made = NULL;
				if(fg_open)
					framegen_close(&fg);
				fg_open = false;
				gpu_close(&gpu);
				on_gpu = false;
				renderer = SDL_CreateRenderer(window, -1, 0);
				if(!renderer)
					av_frame_free(&f);
			}
			if(f && on_gpu)
			{
				if(f->width != tex_w || f->height != tex_h)
				{
					tex_w = f->width;
					tex_h = f->height;
					video_shape_set(window, &pic_shape, tex_w, tex_h);
#ifdef PSSTREAM_TEST
					// Covers the screen like full screen does, but behind every other window
					if(GetEnvironmentVariableW(L"PSSTREAM_TEST_FULL", NULL, 0))
					{
						SDL_SetWindowBordered(window, SDL_FALSE);
						SetWindowPos(video_hwnd, HWND_BOTTOM, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), SWP_NOACTIVATE);
					}
#endif
					CHIAKI_LOGI(&g.log, "Video: %dx%d, hardware decoding, drawn on the GPU", tex_w, tex_h);
					AVCodecContext *cc = g.decoder.codec_context;
					if(cc)
						CHIAKI_LOGI(&g.log, "Video stream: %s, coded %dx%d, shown %dx%d", cc->codec ? cc->codec->name : "?", cc->coded_width, cc->coded_height, cc->width, cc->height);
				}
				double popped = now_ms(), since = popped - popped_at;
				popped_at = popped;
				if(generate && !fg_open && framegen_ready())
				{
					gpu.hw->lock(gpu.hw->lock_ctx);
					fg_open = framegen_open(&fg, gpu.hw->device, gpu.hw->device_context);
					gpu.hw->unlock(gpu.hw->lock_ctx);
					fg_failed = !fg_open;
				}
				if(generate && fg_open)
				{
					gpu.hw->lock(gpu.hw->lock_ctx);
					if(!framegen_push(&fg, (ID3D11Texture2D *)f->data[0], (UINT)(intptr_t)f->data[1], f->width, f->height))
						fg_failed = true;
					else if(last && since < frame_ms * FG_GAP_PICTURES && queue_n < 2) // no time for more when behind
						made = framegen_make(&fg, 1.0f / (generate + 1));
					gpu.hw->unlock(gpu.hw->lock_ctx);
#ifdef PSSTREAM_TEST
					char slow[16];
					if(GetEnvironmentVariableA("PSSTREAM_TEST_FG_MS", slow, sizeof(slow)))
						fg.gpu_ms = atof(slow);
#endif
					if(fg.made_n > 60 && fg.gpu_ms > frame_ms * FG_GPU_SHARE && !fg.light)
					{
						CHIAKI_LOGI(&g.log, "Frame generation takes %.1f ms for each picture, going on with the light way", fg.gpu_ms);
						fg.light = true;
						fg.made_n = 0;
						fg.gpu_ms = 0;
					}
					if(fg.made_n > 60 && fg.gpu_ms > frame_ms * FG_GPU_SHARE_MAX)
					{
						snprintf(fg.error, sizeof(fg.error), "this graphics card takes %.1f ms for each picture", fg.gpu_ms);
						fg_failed = true;
						made = NULL;
					}
					made_i = 1;
					made_of = generate;
					made_id++;
					made_step = (show_at - popped) / (generate + 1) / (queue_n ? VIDEO_PACE_BEHIND_SHARE : VIDEO_PACE_SHARE);
					real_at = popped + made_step;
					if(real_at > show_at)
						real_at = show_at;
					stat_made += made != NULL;
				}
				else if(fg_open)
					framegen_forget(&fg);
				if(fg_failed && generate)
				{
					CHIAKI_LOGW(&g.log, "Frame generation stopped: %s", fg.error);
					set_status(L"2x kare bu ekran kartında çalışmıyor, görüntü eskisi gibi devam ediyor");
				}
				av_frame_free(&last);
				last = f;
				stat_frames++;
				dirty = true;
			}
			else if(f)
			{
				AVFrame *show = f;
				if(f->hw_frames_ctx)
				{
					av_frame_unref(sw_frame);
					t0 = now_ms();
					show = av_hwframe_transfer_data(sw_frame, f, 0) == 0 ? sw_frame : NULL;
					stat_copy += now_ms() - t0;
				}
				if(show && (show->format == AV_PIX_FMT_NV12 || show->format == AV_PIX_FMT_YUV420P || show->format == AV_PIX_FMT_YUVJ420P))
				{
					if(!texture || show->width != tex_w || show->height != tex_h || show->format != tex_format)
					{
						if(texture)
							SDL_DestroyTexture(texture);
						tex_w = show->width;
						tex_h = show->height;
						tex_format = show->format;
						texture = SDL_CreateTexture(renderer, show->format == AV_PIX_FMT_NV12 ? SDL_PIXELFORMAT_NV12 : SDL_PIXELFORMAT_IYUV,
								SDL_TEXTUREACCESS_STREAMING, tex_w, tex_h);
						SDL_RenderSetLogicalSize(renderer, tex_w, tex_h);
						video_shape_set(window, &pic_shape, tex_w, tex_h);
						CHIAKI_LOGI(&g.log, "Video: %dx%d, %s", tex_w, tex_h, f->hw_frames_ctx ? "hardware decoding" : "software decoding");
					}
					t0 = now_ms();
					if(texture && show->format == AV_PIX_FMT_NV12)
						SDL_UpdateNVTexture(texture, NULL, show->data[0], show->linesize[0], show->data[1], show->linesize[1]);
					else if(texture)
						SDL_UpdateYUVTexture(texture, NULL, show->data[0], show->linesize[0], show->data[1], show->linesize[1], show->data[2], show->linesize[2]);
					stat_upload += now_ms() - t0;
					stat_frames++;
					dirty = true;
				}
				av_frame_free(&f);
			}
		}
		// Nobody sees a hidden window, and showing it draws anew. On a lost device drawing can only fail.
		if(!show_window || lost_device)
			dirty = false;
		if(dirty && on_gpu)
		{
			double t0 = now_ms();
			static AVFrame *shown;
			static int shown_made;
			bool fresh = last && (last != shown || (made ? made_id : 0) != shown_made);
			shown = last;
			shown_made = made ? made_id : 0;
#ifdef PSSTREAM_TEST
			if(fresh && !gpu.wdev)
				test_picture_shown();
#endif
			if(last && !gpu_draw(&gpu, last, made, fresh) && !(lost_device = video_device_lost()))
			{
				// Some drivers can't run the video processor; a black window would be worse than the copy
				CHIAKI_LOGW(&g.log, "Drawing video on the GPU failed, drawing it with SDL instead");
				av_frame_free(&last);
				made = NULL;
				if(fg_open)
					framegen_close(&fg);
				fg_open = false;
				gpu_close(&gpu);
				on_gpu = false;
				renderer = SDL_CreateRenderer(window, -1, 0);
				if(!renderer)
					CHIAKI_LOGE(&g.log, "SDL window failed: %s", SDL_GetError());
			}
#ifdef PSSTREAM_TEST
			if(g.test_video_shot && last)
			{
				gpu_shot(&gpu, g.test_video_shot);
				g.test_video_shot = NULL;
			}
#endif
			stat_present += now_ms() - t0;
			dirty = false;
		}
		else if(dirty && renderer)
		{
			double t0 = now_ms();
			SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
			SDL_RenderClear(renderer);
			if(texture)
				SDL_RenderCopy(renderer, texture, NULL, NULL);
#ifdef PSSTREAM_TEST
			if(g.test_video_shot && texture)
			{
				SDL_Surface *shot = SDL_CreateRGBSurfaceWithFormat(0, S(960), S(540), 32, SDL_PIXELFORMAT_ARGB8888);
				SDL_RenderSetLogicalSize(renderer, 0, 0);
				SDL_RenderClear(renderer);
				SDL_RenderCopy(renderer, texture, NULL, NULL);
				SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_ARGB8888, shot->pixels, shot->pitch);
				SDL_SaveBMP(shot, g.test_video_shot);
				SDL_FreeSurface(shot);
				g.test_video_shot = NULL;
			}
#endif
			SDL_RenderPresent(renderer);
			stat_present += now_ms() - t0;
			dirty = false;
		}
		double loss = g.session.stream_connection.congestion_control.packet_loss;
		if(loss > stat_loss)
			stat_loss = loss;
		if(now_ms() - stat_start >= 2000 && stat_frames)
		{
			double fps = stat_frames * 1000.0 / (now_ms() - stat_start);
			g.video_fps10 = (LONG)(fps * 10);
			// Those the screen had no time for don't count
			LONG on_screen = on_gpu && gpu.wdev ? InterlockedExchange(&gpu.wshown, 0) - stat_frames : stat_made;
			on_screen = on_screen < 0 ? 0 : on_screen > stat_made ? stat_made : on_screen;
			// A frame rate limit in the graphics driver does this: 0 of 52 a second were shown on 2026-12-22, with
			// NVIDIA's "Max Frame Rate" at 60. Making them only cost time then, and pushed real ones out.
			fg_capped = stat_made > 20 && on_screen * 4 < stat_made ? fg_capped + 1 : 0;
			fg_behind = stat_made > 20 && fg.light && fg.gpu_ms > frame_ms * FG_GPU_SHARE_BEHIND && on_screen * 4 < stat_made * 3 ? fg_behind + 1 : 0;
			// Three or two between every two ask more of the card and the screen than one: one fewer, then
			fg_short = stat_made > 20 && generate > 1 && (on_screen * 4 < stat_made * 3 || fg.gpu_ms > frame_ms * 0.8 / (generate + 1)) ? fg_short + 1 : 0;
			if(fg_short >= 2)
			{
				fg_most = generate - 1;
				CHIAKI_LOGI(&g.log, "Frame generation goes down to %dx: %.1f ms for each picture, %ld of %d shown", fg_most + 1, fg.gpu_ms, (long)on_screen, stat_made);
				// The card had time to spare, so something else holds the pictures back, and it's worth a word
				if(fg.gpu_ms < frame_ms * 0.4 / (generate + 1))
					set_status(L"Daha çok kare gösterilemedi. NVIDIA veya AMD ayarlarında kare hızı sınırı varsa kaldır");
				fg_short = fg_capped = fg_behind = 0;
			}
			if(fg_behind >= 2 && fg_capped < 2)
			{
				fg_behind = 0;
				fg_failed = true;
				CHIAKI_LOGW(&g.log, "Frame generation stopped: %.1f ms for each picture, and only %ld of %d were shown", fg.gpu_ms, (long)on_screen, (int)stat_made);
				set_status(L"2x kare bu ekran kartında çalışmıyor, görüntü eskisi gibi devam ediyor");
			}
			if(fg_capped >= 2)
			{
				fg_capped = 0;
				fg_capped_at = now_ms();
				set_status(L"2x kare durdu: ekran kartı bu kadar kareyi göstermiyor. NVIDIA ayarlarında \"Maksimum kare hızı\" sınırı varsa kaldır");
			}
			g.video_made_fps10 = (LONG)(on_screen * 10000.0 / (now_ms() - stat_start));
			InterlockedExchangeAdd(&g.video_lost_total, stat_lost);
			InterlockedExchangeAdd(&g.video_frames_total, stat_frames);
			g.sess_mbps_sum += g.session.stream_connection.measured_bitrate;
			g.sess_mbps_n++;
			if(stat_lost || ++stat_windows >= STATS_LOG_EVERY)
			{
				stat_windows = 0;
				char extra[100] = "";
				if(stat_made)
					snprintf(extra, sizeof(extra), ", %.1f of %.1f made pictures a second shown, %.1f ms each", g.video_made_fps10 / 10.0, stat_made * 1000.0 / (now_ms() - stat_start), fg.gpu_ms);
				CHIAKI_LOGI(&g.log, "Video stats: %.1f fps, lost %d, packet loss peak %.0f%%, %.1f Mbps, per frame ms: pull %.1f, copy %.1f, upload %.1f, present %.1f%s",
						fps, stat_lost, stat_loss * 100, g.session.stream_connection.measured_bitrate,
						stat_pull / stat_frames, stat_copy / stat_frames, stat_upload / stat_frames, stat_present / stat_frames, extra);
			}
			stat_made = 0;
			stat_pull = stat_copy = stat_upload = stat_present = 0;
			stat_frames = stat_lost = 0;
			stat_loss = 0;
			stat_start = now_ms();
		}
	}
	while(queue_n)
		av_frame_free(&queue[--queue_n]);
	av_frame_free(&sw_frame);
	av_frame_free(&last);
	if(fg_open)
		framegen_close(&fg);
	if(on_gpu)
		gpu_close(&gpu);
	if(texture)
		SDL_DestroyTexture(texture);
	if(renderer)
		SDL_DestroyRenderer(renderer);
	if(window)
	{
		// Leaves the normal window's place to be saved below. g.mini stays, so a new connection comes back small.
		if(mini)
		{
			SDL_HideWindow(window);
			mini_set(window, video_hwnd, &pic_shape, false, &normal_place);
		}
		if(!fullscreen && !(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED))
		{
			SDL_GetWindowPosition(window, &win_x, &win_y);
			int win_w, win_h;
			SDL_GetWindowSize(window, &win_w, &win_h);
			config_set_int("video_x", win_x);
			config_set_int("video_y", win_y);
			config_set_int("video_w", win_w);
			config_set_int("video_h", win_h);
		}
		if(video_hwnd)
			RemoveWindowSubclass(video_hwnd, video_sizing_proc, 1);
		SDL_DestroyWindow(window);
	}
	EnterCriticalSection(&g.sdl_lock);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	LeaveCriticalSection(&g.sdl_lock);
	return 0;
}

// FFmpeg's own warnings, like a slice it couldn't decode, otherwise go nowhere. A band of garbage
// along the bottom of a real PS5 stream couldn't be explained without them. Limited per video start.
#define FFMPEG_LOG_MAX 40
static volatile LONG ffmpeg_log_count;
static void ffmpeg_log_cb(void *avcl, int level, const char *fmt, va_list vl)
{
	if(level > AV_LOG_WARNING)
		return;
	LONG n = InterlockedIncrement(&ffmpeg_log_count);
	if(n > FFMPEG_LOG_MAX)
		return;
	char line[256];
	int prefix = 1;
	av_log_format_line(avcl, level, fmt, vl, line, sizeof(line), &prefix);
	size_t len = strlen(line);
	while(len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
		line[--len] = 0;
	CHIAKI_LOGW(&g.log, "FFmpeg: %s%s", line, n == FFMPEG_LOG_MAX ? " (no more FFmpeg lines until video restarts)" : "");
}

static bool video_start(ChiakiCodec codec, unsigned int fps, bool hw)
{
	InterlockedExchange(&ffmpeg_log_count, 0);
	av_log_set_callback(ffmpeg_log_cb);
	ChiakiErrorCode err = CHIAKI_ERR_UNKNOWN;
	if(hw)
		err = chiaki_ffmpeg_decoder_init(&g.decoder, &g.log, codec, fps, "d3d11va", NULL, frame_available_cb, NULL);
	if(err != CHIAKI_ERR_SUCCESS)
		err = chiaki_ffmpeg_decoder_init(&g.decoder, &g.log, codec, fps, NULL, NULL, frame_available_cb, NULL);
	if(err != CHIAKI_ERR_SUCCESS)
		return false;
	g.video_stop = 0;
	g.frame_pending = 0;
	g.video_stream_fps = fps;
	ResetEvent(g.video_ready);
	g.video_thread = CreateThread(NULL, 0, video_thread_main, NULL, 0, NULL);
	// SDL's event queue must exist before the decoder pushes to it
	WaitForSingleObject(g.video_ready, INFINITE);
	return true;
}

static void video_stop(void)
{
	g.video_stop = 1;
	WaitForSingleObject(g.video_thread, INFINITE);
	CloseHandle(g.video_thread);
	g.video_thread = NULL;
	chiaki_ffmpeg_decoder_fini(&g.decoder);
}

// ---------- gamepad ----------

#define PAD_MAX 8
#define PAD_POLL_MS 4
#define PAD_IDLE_POLL_MS 100
#define PAD_VIEW_POLL_MS 8
#define PAD_CHORD_DELAY_MS 120
#define PAD_RUMBLE_MS 1000
#define PAD_MAX_NAME 64
#define PAD_REOPEN_MS 5000 // another program can hold a pad for itself for a while

// Pads without a known mapping, mostly older DirectInput ones, usually follow this common layout.
static void pad_add_generic_mapping(int index)
{
	char guid[33], mapping[512];
	SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof(guid));
	const char *name = SDL_JoystickNameForIndex(index);
	snprintf(mapping, sizeof(mapping), "%s,%s,a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b6,start:b7,leftstick:b8,rightstick:b9,"
			"dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,leftx:a0,lefty:a1,rightx:a2,righty:a3,", guid, name ? name : "Gamepad");
	SDL_GameControllerAddMapping(mapping);
	CHIAKI_LOGI(&g.log, "Gamepad with no known mapping, using the common layout");
}

static void pad_set_name(const char *name)
{
	// Converted whole and cut afterwards, since a name too long for the buffer fails to convert,
	// and an empty name would read as no pad at all
	wchar_t wide[512];
	if(!MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 512))
		wcscpy(wide, name[0] ? L"Gamepad" : L"");
	wide[PAD_MAX_NAME - 1] = 0;
	EnterCriticalSection(&g.lock);
	bool changed = wcscmp(g.pad_name, wide) != 0;
	wcscpy(g.pad_name, wide);
	LeaveCriticalSection(&g.lock);
	if(!changed)
		return;
	CHIAKI_LOGI(&g.log, "Gamepad: %s", name[0] ? name : "none");
	if(wide[0])
	{
		wchar_t text[128];
		swprintf(text, 128, tr(L"Gamepad bağlandı: %ls"), wide);
		set_status(text);
	}
	else if(g.session_live && g.connected && settings_get().gamepad)
		set_status(L"Gamepad'in bağlantısı koptu. Pili bitmiş veya kablosu çıkmış olabilir");
	else
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
}

static void pad_map_buttons(SDL_GameController *pad, uint32_t *buttons)
{
	static const struct { SDL_GameControllerButton from; uint32_t to; } map[] = {
		// By position on the pad, so Xbox A is the PlayStation cross
		{ SDL_CONTROLLER_BUTTON_A, CHIAKI_CONTROLLER_BUTTON_CROSS },
		{ SDL_CONTROLLER_BUTTON_B, CHIAKI_CONTROLLER_BUTTON_MOON },
		{ SDL_CONTROLLER_BUTTON_X, CHIAKI_CONTROLLER_BUTTON_BOX },
		{ SDL_CONTROLLER_BUTTON_Y, CHIAKI_CONTROLLER_BUTTON_PYRAMID },
		{ SDL_CONTROLLER_BUTTON_DPAD_LEFT, CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT },
		{ SDL_CONTROLLER_BUTTON_DPAD_RIGHT, CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT },
		{ SDL_CONTROLLER_BUTTON_DPAD_UP, CHIAKI_CONTROLLER_BUTTON_DPAD_UP },
		{ SDL_CONTROLLER_BUTTON_DPAD_DOWN, CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN },
		{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, CHIAKI_CONTROLLER_BUTTON_L1 },
		{ SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, CHIAKI_CONTROLLER_BUTTON_R1 },
		{ SDL_CONTROLLER_BUTTON_LEFTSTICK, CHIAKI_CONTROLLER_BUTTON_L3 },
		{ SDL_CONTROLLER_BUTTON_RIGHTSTICK, CHIAKI_CONTROLLER_BUTTON_R3 },
		{ SDL_CONTROLLER_BUTTON_START, CHIAKI_CONTROLLER_BUTTON_OPTIONS },
		{ SDL_CONTROLLER_BUTTON_BACK, CHIAKI_CONTROLLER_BUTTON_SHARE },
		{ SDL_CONTROLLER_BUTTON_GUIDE, CHIAKI_CONTROLLER_BUTTON_PS },
		{ SDL_CONTROLLER_BUTTON_TOUCHPAD, CHIAKI_CONTROLLER_BUTTON_TOUCHPAD },
		{ SDL_CONTROLLER_BUTTON_MISC1, CHIAKI_CONTROLLER_BUTTON_SHARE },
	};
	for(size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		// On a DualSense that one is the microphone button, which is no Share
		if(SDL_GameControllerGetButton(pad, map[i].from) && !(map[i].from == SDL_CONTROLLER_BUTTON_MISC1 && SDL_GameControllerGetType(pad) == SDL_CONTROLLER_TYPE_PS5))
			*buttons |= map[i].to;
}

static int16_t pad_stronger(int16_t a, int b)
{
	if(b > 32767)
		b = 32767;
	if(b < -32767)
		b = -32767;
	return abs(b) > abs(a) ? (int16_t)b : a;
}

// A stick that is let go rests a little off its middle, more so the older it is, and the camera then turned by
// itself. The part around the middle counts as nothing, and the way from its edge out is stretched to the
// whole, so slow turns stay possible and full is still full.
static void pad_stick(int x, int y, int dead_percent, int *out_x, int *out_y)
{
	double length = sqrt((double)x * x + (double)y * y), dead = 32767.0 * dead_percent / 100;
	double scale = length <= dead ? 0 : (length - dead) / (32767 - dead) * 32767 / length;
	*out_x = (int)(x * scale);
	*out_y = (int)(y * scale);
}

static Uint16 pad_strength(LONG value, int percent)
{
	LONG v = value * 257 * percent / 100;
	return (Uint16)(v > 65535 ? 65535 : v < 0 ? 0 : v);
}

// Xbox pads hide their guide button from programs, and most have no touchpad, so button pairs stand in:
// Back + Start is the PS button, and Back + Y is the touchpad. Back and Start alone wait a moment, so
// pressing a pair doesn't also press Share or Options. A quick tap ends before that moment is over, and
// it used to be lost: Options did nothing unless held. It is now sent briefly once the button is let go.
#define PAD_TAP_MS 80
static void pad_apply_chords(uint32_t *buttons, bool needed)
{
	static DWORD held_since, tap_until;
	static bool held, passed, chord_used;
	static uint32_t seen, tap, chord;
	const uint32_t back = CHIAKI_CONTROLLER_BUTTON_SHARE, start = CHIAKI_CONTROLLER_BUTTON_OPTIONS, y = CHIAKI_CONTROLLER_BUTTON_PYRAMID;
	DWORD now = GetTickCount();
	// A PlayStation pad has both buttons itself, and its Options shouldn't wait for a pair
	if(!needed)
	{
		held = false;
		tap = 0;
		return;
	}
	uint32_t pair = *buttons & (back | start);
	if(pair && !held)
	{
		held = true;
		held_since = now;
		passed = chord_used = false;
		seen = 0;
	}
	if((*buttons & back) && (*buttons & start))
	{
		chord = CHIAKI_CONTROLLER_BUTTON_PS;
		*buttons = (*buttons & ~(back | start)) | chord;
		chord_used = true;
	}
	else if((*buttons & back) && (*buttons & y))
	{
		chord = CHIAKI_CONTROLLER_BUTTON_TOUCHPAD;
		*buttons = (*buttons & ~(back | y)) | chord;
		chord_used = true;
	}
	else if(pair)
	{
		seen |= pair;
		if(chord_used)
			*buttons = (*buttons & ~(back | start)) | chord; // a pair let go one button at a time stays one press
		else if(now - held_since < PAD_CHORD_DELAY_MS)
			*buttons &= ~(back | start);
		else
			passed = true;
	}
	else if(held)
	{
		if(!chord_used && !passed && seen)
		{
			tap = seen;
			tap_until = now + PAD_TAP_MS;
		}
		held = false;
	}
	if(tap && (LONG)(tap_until - now) > 0)
		*buttons |= tap;
	else
		tap = 0;
}

#ifdef PSSTREAM_TEST
// Plays a fixed set of inputs on a virtual pad, so all of this runs without one plugged in.
static void pad_test_script(void)
{
	static SDL_Joystick *virtual_pad;
	static DWORD started;
	static int step;
	char kind[16];
	if(!GetEnvironmentVariableA("PSSTREAM_TEST_PAD", kind, sizeof(kind)) || step > 6)
		return;
	bool generic = strcmp(kind, "generic") == 0;
	if(!virtual_pad && !started)
	{
		int index = SDL_JoystickAttachVirtual(generic ? SDL_JOYSTICK_TYPE_UNKNOWN : SDL_JOYSTICK_TYPE_GAMECONTROLLER, 6, 15, 1);
		CHIAKI_LOGI(&g.log, "[pad test] virtual pad index %d: %s", index, index < 0 ? SDL_GetError() : "ok");
		started = GetTickCount();
		return;
	}
	if(!virtual_pad)
	{
		if(GetTickCount() - started < 800)
			return;
		for(int i = 0; i < SDL_NumJoysticks() && !virtual_pad; i++)
			if(SDL_JoystickIsVirtual(i))
				virtual_pad = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
		started = GetTickCount();
		return;
	}
	if(GetTickCount() - started < 500u * (step + 1) || !g.connected)
		return;
	CHIAKI_LOGI(&g.log, "[pad test] step %d", step);
	// Buttons in a virtual pad follow SDL's order: 0 A, 4 back, 6 start, 3 Y; axes 0 left x, 4 left trigger
	bool common = generic;
	int a = 0, back = common ? 6 : 4, start = common ? 7 : 6;
	if(step == 0)
		SDL_JoystickSetVirtualButton(virtual_pad, a, 1);
	if(step == 1)
	{
		SDL_JoystickSetVirtualButton(virtual_pad, a, 0);
		SDL_JoystickSetVirtualAxis(virtual_pad, 0, 20000);
		if(!common)
			SDL_JoystickSetVirtualAxis(virtual_pad, 4, 32767);
	}
	if(step == 2)
	{
		SDL_JoystickSetVirtualAxis(virtual_pad, 0, 0);
		if(!common)
			SDL_JoystickSetVirtualAxis(virtual_pad, 4, -32768);
		SDL_JoystickSetVirtualButton(virtual_pad, back, 1);
		SDL_JoystickSetVirtualButton(virtual_pad, start, 1);
	}
	if(step == 3)
	{
		SDL_JoystickSetVirtualButton(virtual_pad, back, 0);
		SDL_JoystickSetVirtualButton(virtual_pad, start, 0);
	}
	if(step == 4)
		SDL_JoystickSetVirtualButton(virtual_pad, start, 1);
	if(step == 5)
		SDL_JoystickSetVirtualButton(virtual_pad, start, 0);
	step++;
}
#endif

// ---------- DualSense ----------

// What a DualSense takes over USB or Bluetooth, laid out as in SDL's testgamecontroller.c (zlib license) and
// chiaki-ng. SDL adds what Bluetooth needs around it.
typedef struct {
	Uint8 enable1, enable2, rumble_right, rumble_left, volume[3], audio, mic_light, mute;
	Uint8 right_trigger[11], left_trigger[11];
	Uint8 unknown1[4], power, unknown2, enable3, unknown3[2], led_anim, led_brightness, pad_lights, led[3];
} Ds5Effects;
_Static_assert(sizeof(Ds5Effects) == 47, "the DualSense reads this by position");

#define DS5_TRIGGER_OFF 0x05

static SRWLOCK ds5_lock = SRWLOCK_INIT; // for the state below
static Uint8 ds5_left[11] = { DS5_TRIGGER_OFF }, ds5_right[11] = { DS5_TRIGGER_OFF };
static Uint8 ds5_power; // how much the vibration (low half) and triggers (high half) are held back, as set on the PS5
static bool ds5_haptics_off, ds5_triggers_off, ds5_triggers_logged;
static volatile LONG ds5_changed;

static void ds5_triggers_set(Uint8 left_type, const Uint8 *left, Uint8 right_type, const Uint8 *right)
{
	AcquireSRWLockExclusive(&ds5_lock);
	if(ds5_left[0] != left_type || ds5_right[0] != right_type || memcmp(ds5_left + 1, left, 10) != 0 || memcmp(ds5_right + 1, right, 10) != 0)
	{
		ds5_left[0] = left_type;
		ds5_right[0] = right_type;
		memcpy(ds5_left + 1, left, 10);
		memcpy(ds5_right + 1, right, 10);
		ds5_changed = 1;
	}
	bool first = !ds5_triggers_logged && (left_type != DS5_TRIGGER_OFF || right_type != DS5_TRIGGER_OFF);
	ds5_triggers_logged = ds5_triggers_logged || first;
	ReleaseSRWLockExclusive(&ds5_lock);
	if(first)
		CHIAKI_LOGI(&g.log, "The game uses the adaptive triggers (kinds %#x and %#x)", left_type, right_type);
}

// The strength set on the PS5 under Accessories, which it leaves to the controller to apply
static void ds5_intensity_set(bool triggers, ChiakiDualSenseEffectIntensity intensity)
{
	Uint8 held = intensity == Off ? 0xf : intensity == Weak ? (triggers ? 0x9 : 0x3) : intensity == Medium ? (triggers ? 0x6 : 0x2) : 0;
	AcquireSRWLockExclusive(&ds5_lock);
	if(triggers)
	{
		ds5_power = (Uint8)((ds5_power & 0x0f) | held << 4);
		ds5_triggers_off = intensity == Off;
	}
	else
	{
		ds5_power = (Uint8)((ds5_power & 0xf0) | held);
		ds5_haptics_off = intensity == Off;
	}
	ds5_changed = 1;
	ReleaseSRWLockExclusive(&ds5_lock);
}

static void ds5_reset(void)
{
	static const Uint8 none[10] = { 0 };
	ds5_triggers_set(DS5_TRIGGER_OFF, none, DS5_TRIGGER_OFF, none);
	ds5_intensity_set(true, Strong);
	ds5_intensity_set(false, Strong);
	ds5_triggers_logged = false;
}

static bool pad_is_ds5(SDL_GameController *pad)
{
	return SDL_GameControllerGetType(pad) == SDL_CONTROLLER_TYPE_PS5;
}

static bool ds5_send(SDL_GameController *pad)
{
	static const Uint8 off[11] = { DS5_TRIGGER_OFF };
	Ds5Effects e = { 0 };
	bool wanted = settings_get().pad_triggers != 0;
	e.enable1 = 0x04 | 0x08; // both triggers, and nothing else, so the light and a running rumble stay as they are
	e.enable2 = 0x40; // the power byte
	AcquireSRWLockShared(&ds5_lock);
	memcpy(e.left_trigger, ds5_triggers_off || !wanted ? off : ds5_left, 11);
	memcpy(e.right_trigger, ds5_triggers_off || !wanted ? off : ds5_right, 11);
	e.power = ds5_power;
	ReleaseSRWLockShared(&ds5_lock);
	return SDL_GameControllerSendEffect(pad, &e, sizeof(e)) == 0;
}

// On a cable a DualSense is also a sound device with four channels, and the last two are its vibration
// motors. The PS5 sends them as sound at 3000 Hz, and the device plays at 48000.
#define HAPTICS_UP 16
#define HAPTICS_PIECE_MAX 240
#define HAPTICS_LEAD_MS 20 // let in before the first piece, so one that comes a little late leaves no hole
#define HAPTICS_QUEUE_MAX_MS 80 // felt later than this, a vibration no longer fits the picture
#define HAPTICS_TRY_MS 3000
#define HAPTICS_TRIES 5
#define HAPTICS_BYTES_PER_MS (48 * 4 * (int)sizeof(int16_t))
static SRWLOCK haptics_lock = SRWLOCK_INIT; // for the device
static SDL_AudioDeviceID haptics_dev;
static int16_t haptics_last[2];
static volatile LONG haptics_opening, haptics_wanted;

// Up to 48000 Hz in straight lines from the piece before on, into the last two of four channels
static size_t haptics_make(const uint8_t *buf, size_t count, int16_t last[2], int16_t *out)
{
	for(size_t i = 0; i < count; i++)
	{
		int16_t next[2];
		memcpy(next, buf + i * sizeof(next), sizeof(next));
		for(int k = 1; k <= HAPTICS_UP; k++, out += 4)
		{
			out[0] = out[1] = 0; // its speaker
			for(int c = 0; c < 2; c++)
				out[2 + c] = (int16_t)(last[c] + (next[c] - last[c]) * k / HAPTICS_UP);
		}
		memcpy(last, next, sizeof(next));
	}
	return count * HAPTICS_UP * 4;
}

// False when there's no such device, and the vibration has to go out as rumble
static bool haptics_play(const uint8_t *buf, size_t count)
{
	static int16_t out[HAPTICS_PIECE_MAX * HAPTICS_UP * 4];
	static const int16_t lead[HAPTICS_LEAD_MS * 48 * 4];
	bool playing = false;
	int percent = settings_get().pad_rumble;
	AcquireSRWLockExclusive(&haptics_lock);
	if(haptics_dev && count <= HAPTICS_PIECE_MAX && SDL_GetAudioDeviceStatus(haptics_dev) != SDL_AUDIO_STOPPED)
	{
		playing = true;
		Uint32 queued = SDL_GetQueuedAudioSize(haptics_dev);
		if(!queued)
			SDL_QueueAudio(haptics_dev, lead, sizeof(lead));
		if(queued <= HAPTICS_QUEUE_MAX_MS * HAPTICS_BYTES_PER_MS)
		{
			size_t made = haptics_make(buf, count, haptics_last, out);
			for(size_t i = 0; i < made && percent != 100; i++)
			{
				int v = out[i] * percent / 100;
				out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
			}
			SDL_QueueAudio(haptics_dev, out, (Uint32)(made * sizeof(int16_t)));
		}
	}
	ReleaseSRWLockExclusive(&haptics_lock);
	return playing;
}

static void haptics_close(void)
{
	AcquireSRWLockExclusive(&haptics_lock);
	SDL_AudioDeviceID dev = haptics_dev;
	haptics_dev = 0;
	ReleaseSRWLockExclusive(&haptics_lock);
	if(dev)
		SDL_CloseAudioDevice(dev);
}

// On a thread of its own, as opening a sound device can take seconds and the pad's buttons can't wait
static DWORD WINAPI haptics_open_main(void *arg)
{
	(void)arg;
	const char *wanted = "Wireless Controller"; // "DualSense Wireless Controller", and without DualSense on older drivers
	bool any = false;
#ifdef PSSTREAM_TEST
	char test[128];
	if(GetEnvironmentVariableA("PSSTREAM_TEST_HAPTICS", test, sizeof(test)))
	{
		wanted = test;
		any = true;
	}
#endif
	SDL_AudioDeviceID dev = 0;
	int n = SDL_GetNumAudioDevices(0);
	for(int i = 0; i < n && !dev; i++)
	{
		char name[256];
		const char *found = SDL_GetAudioDeviceName(i, 0);
		snprintf(name, sizeof(name), "%s", found ? found : "");
		if(!strstr(name, wanted))
			continue;
		// A DualShock 4 has a like name but two channels, which would play the vibration as noise
		SDL_AudioSpec has = { 0 };
		if(!any && (SDL_GetAudioDeviceSpec(i, 0, &has) != 0 || has.channels != 4))
		{
			CHIAKI_LOGI(&g.log, "DualSense sound device has %d channels, not 4: vibration stays rumble", has.channels);
			continue;
		}
		SDL_AudioSpec want = { 0 };
		want.freq = 48000;
		want.format = AUDIO_S16SYS;
		want.channels = 4;
		want.samples = 480;
		dev = SDL_OpenAudioDevice(name, 0, &want, NULL, 0);
		if(dev)
			CHIAKI_LOGI(&g.log, "DualSense haptics on: %s", name);
		else
			CHIAKI_LOGW(&g.log, "DualSense haptics couldn't be opened: %s", SDL_GetError());
	}
	if(dev)
	{
		SDL_PauseAudioDevice(dev, 0);
		AcquireSRWLockExclusive(&haptics_lock);
		if(haptics_wanted && !haptics_dev)
		{
			haptics_dev = dev;
			memset(haptics_last, 0, sizeof(haptics_last));
			dev = 0;
		}
		ReleaseSRWLockExclusive(&haptics_lock);
		if(dev) // the pad or the session went away meanwhile
			SDL_CloseAudioDevice(dev);
	}
	InterlockedExchange(&haptics_opening, 0);
	return 0;
}

// Called at every poll: sends the triggers when they change, and keeps the haptics device open while there's
// a session and a DualSense. `fresh` says a pad was just opened.
static void ds5_update(SDL_GameController **pads, bool live, bool fresh)
{
	static bool was_live, told;
	static int tries;
	static DWORD tried_at;
	bool here = false;
	for(int i = 0; i < PAD_MAX; i++)
		here = here || (pads[i] && pad_is_ds5(pads[i]));
	if(was_live && !live)
		ds5_reset(); // a trigger left stiff would stay so in every other game
	if(live != was_live || fresh)
	{
		tries = 0;
		tried_at = GetTickCount() - HAPTICS_TRY_MS;
	}
	if(live && !was_live)
	{
		told = false;
		ds5_changed = 1; // also takes the motors back from rumble, which the haptics need
	}
	was_live = live;
	if(InterlockedExchange(&ds5_changed, 0) || (fresh && live))
		for(int i = 0; i < PAD_MAX; i++)
			if(pads[i] && pad_is_ds5(pads[i]))
			{
				bool sent = ds5_send(pads[i]);
				if(live && !told)
				{
					told = true;
					if(sent)
						CHIAKI_LOGI(&g.log, "Adaptive triggers ready on the DualSense");
					else
						CHIAKI_LOGW(&g.log, "Adaptive triggers don't work on this DualSense: %s", SDL_GetError());
				}
			}

	bool want = live && here;
	InterlockedExchange(&haptics_wanted, want);
	AcquireSRWLockShared(&haptics_lock);
	SDL_AudioDeviceID dev = haptics_dev;
	ReleaseSRWLockShared(&haptics_lock);
	if(dev && (!want || SDL_GetAudioDeviceStatus(dev) == SDL_AUDIO_STOPPED))
	{
		haptics_close();
		dev = 0;
	}
	// Windows lists the sound device a moment after the pad itself. On Bluetooth there is none.
	if(want && !dev && tries < HAPTICS_TRIES && GetTickCount() - tried_at >= HAPTICS_TRY_MS && !InterlockedExchange(&haptics_opening, 1))
	{
		tries++;
		tried_at = GetTickCount();
		HANDLE thread = CreateThread(NULL, 0, haptics_open_main, NULL, 0, NULL);
		if(thread)
			CloseHandle(thread);
		else
			InterlockedExchange(&haptics_opening, 0);
	}
}

static bool pad_is_playstation(SDL_GameController *pad)
{
	SDL_GameControllerType type = SDL_GameControllerGetType(pad);
	return type == SDL_CONTROLLER_TYPE_PS5 || type == SDL_CONTROLLER_TYPE_PS4;
}

// Where the fingers are on the touchpad of a DualSense or DualShock 4, for games that ask which side was pressed.
// Only while it is pressed down, unless the setting for swipes is on: in v1.5.0 a palm or thumb that brushed it was a swipe to the game, which
// opened its map by itself. The PS5 tells one touch from the next by its number, so each keeps its own
// until it ends.
#define TOUCH_W 1920
#define TOUCH_H 1079
typedef struct { bool down; float x, y; } PadFinger;
static void pad_touch_set(const PadFinger *fingers, bool swipe, ChiakiControllerState *state)
{
	static int8_t ids[CHIAKI_CONTROLLER_TOUCHES_MAX] = { -1, -1 };
	static uint8_t next;
	for(int i = 0; i < CHIAKI_CONTROLLER_TOUCHES_MAX; i++)
	{
		if(!fingers[i].down || !(swipe || state->buttons & CHIAKI_CONTROLLER_BUTTON_TOUCHPAD))
		{
			ids[i] = -1;
			continue;
		}
		if(ids[i] < 0)
		{
			ids[i] = (int8_t)next;
			next = (next + 1) & 0x7f;
		}
		state->touches[i].id = ids[i];
		state->touches[i].x = (uint16_t)(SDL_clamp(fingers[i].x, 0.0f, 1.0f) * TOUCH_W);
		state->touches[i].y = (uint16_t)(SDL_clamp(fingers[i].y, 0.0f, 1.0f) * TOUCH_H);
	}
}

static void pad_touch(SDL_GameController **pads, ChiakiControllerState *state)
{
	PadFinger fingers[CHIAKI_CONTROLLER_TOUCHES_MAX] = { 0 };
	SDL_GameController *pad = NULL;
	for(int i = 0; i < PAD_MAX && !pad; i++)
		if(pads[i] && SDL_GameControllerGetNumTouchpads(pads[i]) > 0)
			pad = pads[i];
	for(int i = 0; pad && i < CHIAKI_CONTROLLER_TOUCHES_MAX && i < SDL_GameControllerGetNumTouchpadFingers(pad, 0); i++)
	{
		Uint8 down = 0;
		fingers[i].down = SDL_GameControllerGetTouchpadFinger(pad, 0, i, &down, &fingers[i].x, &fingers[i].y, NULL) == 0 && down;
	}
	pad_touch_set(fingers, settings_get().touch_swipe != 0, state);
}

// The colour the game gives the controller's light, and a word when its battery runs low
static void pad_light_and_battery(SDL_GameController **pads, bool live, bool fresh)
{
	static bool was_live;
	static DWORD looked_at;
	static SDL_JoystickPowerLevel had[PAD_MAX];
	bool started = live && !was_live;
	// The game's colour stayed on after the session. This is the blue the pad starts with.
	if(was_live && !live && g.pad_light)
		for(int i = 0; i < PAD_MAX; i++)
			if(pads[i] && SDL_GameControllerHasLED(pads[i]))
				SDL_GameControllerSetLED(pads[i], 0, 0, 64);
	was_live = live;
	LONG light = g.pad_light;
	if((InterlockedExchange(&g.pad_light_new, 0) || started || fresh) && live && light)
		for(int i = 0; i < PAD_MAX; i++)
			if(pads[i] && SDL_GameControllerHasLED(pads[i]))
				SDL_GameControllerSetLED(pads[i], (Uint8)(light >> 16), (Uint8)(light >> 8), (Uint8)light);
	if(!fresh && GetTickCount() - looked_at < 5000)
		return;
	looked_at = GetTickCount();
	SDL_JoystickPowerLevel shown = SDL_JOYSTICK_POWER_UNKNOWN;
	for(int i = PAD_MAX - 1; i >= 0; i--)
		if(pads[i])
			shown = SDL_JoystickCurrentPowerLevel(SDL_GameControllerGetJoystick(pads[i]));
	EnterCriticalSection(&g.lock);
	g.pad_now.power = shown;
	LeaveCriticalSection(&g.lock);
	for(int i = 0; i < PAD_MAX; i++)
	{
		SDL_JoystickPowerLevel now = pads[i] ? SDL_JoystickCurrentPowerLevel(SDL_GameControllerGetJoystick(pads[i])) : SDL_JOYSTICK_POWER_UNKNOWN;
		bool low = now == SDL_JOYSTICK_POWER_LOW || now == SDL_JOYSTICK_POWER_EMPTY;
		if(low && had[i] != SDL_JOYSTICK_POWER_LOW && had[i] != SDL_JOYSTICK_POWER_EMPTY)
		{
			CHIAKI_LOGI(&g.log, "The gamepad's battery is low");
			set_status(L"Gamepad'in pili azaldı, şarja tak");
		}
		had[i] = now;
	}
}

static void hex_encode(const uint8_t *in, size_t n, char *out);
static bool hex_decode(const char *in, uint8_t *out, size_t n);
static void config_read(const wchar_t *section, const char *key, char *buf, DWORD size);
static void config_write(const wchar_t *section, const char *key, const char *value);
#include "pad_fix.c"

// Vibration and triggers tried on the gamepad page, without a PS5
enum { PAD_TRY_NONE, PAD_TRY_RUMBLE, PAD_TRY_TRIGGERS };
#define PAD_TRY_RUMBLE_MS 700
#define PAD_TRY_TRIGGERS_MS 4000
static void pad_try_run(SDL_GameController **pads, bool in_session, bool stop)
{
	static DWORD stiff_since;
	static bool stiff;
	LONG wanted = InterlockedExchange(&g.pad_try, PAD_TRY_NONE);
	if(stiff && (stop || in_session || GetTickCount() - stiff_since >= PAD_TRY_TRIGGERS_MS))
	{
		stiff = false;
		ds5_reset();
	}
	if(stop || in_session)
		return;
	Uint16 strength = pad_strength(180, settings_get().pad_rumble);
	for(int i = 0; i < PAD_MAX && wanted == PAD_TRY_RUMBLE; i++)
		if(pads[i])
			SDL_GameControllerRumble(pads[i], strength, strength, PAD_TRY_RUMBLE_MS);
	if(wanted == PAD_TRY_TRIGGERS)
	{
		// Kind 1 pushes back from a place on the way on, with a strength
		static const Uint8 push[10] = { 50, 220 };
		stiff = true;
		stiff_since = GetTickCount();
		ds5_triggers_set(0x01, push, 0x01, push);
	}
}

// Shows the page what the pad does, at most about 60 times a second
static void pad_show(const ChiakiControllerState *state, bool playstation, bool ds5)
{
	static DWORD posted_at;
	if(GetTickCount() - posted_at < 15)
		return;
	EnterCriticalSection(&g.lock);
	bool same = chiaki_controller_state_equals(&g.pad_now.state, (ChiakiControllerState *)state) && g.pad_now.playstation == playstation && g.pad_now.ds5 == ds5;
	g.pad_now.state = *state;
	g.pad_now.playstation = playstation;
	g.pad_now.ds5 = ds5;
	LeaveCriticalSection(&g.lock);
	if(same || !g.pad_view)
		return;
	posted_at = GetTickCount();
	PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
}

static DWORD WINAPI gamepad_main(void *arg)
{
	(void)arg;
	SDL_GameController *pads[PAD_MAX] = { 0 };
	bool sdl_on = false;
	int devices_logged = -1;
	SDL_JoystickID open_failed = -1; // tried again every few seconds, so the log isn't flooded every poll
	DWORD open_failed_at = 0;
	bool pad_known[PAD_MAX] = { 0 };
	while(!g.quit)
	{
		if(!settings_get().gamepad)
		{
			if(sdl_on)
			{
				pad_try_run(pads, false, true);
				ds5_update(pads, false, false);
				ChiakiControllerState idle;
				chiaki_controller_state_set_idle(&idle);
				pad_show(&idle, false, false);
				for(int i = 0; i < PAD_MAX; i++)
					if(pads[i])
						SDL_GameControllerClose(pads[i]);
				memset(pads, 0, sizeof(pads));
				EnterCriticalSection(&g.sdl_lock);
				SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
				LeaveCriticalSection(&g.sdl_lock);
				sdl_on = false;
				devices_logged = -1;
				open_failed = -1;
				pad_set_name("");
			}
			Sleep(250);
			continue;
		}
		if(!sdl_on)
		{
			// Without this, the pad stops reporting whenever another window has focus, like the game on the TV
			SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
			// XInput, DirectInput and HIDAPI cover every pad. This one adds about 150 MB and nothing else
			SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "0");
			// Without this, SDL only looks for pads at the moment Windows reports a new device. An Xbox
			// pad gets its XInput slot a moment later, so one plugged in or turned on while the app ran
			// was never found. SDL's own thread checks the slots every second.
			SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
			// On Bluetooth a DualSense and a DualShock 4 start in a plain mode that knows no triggers, light,
			// touchpad or rumble, and SDL only takes them out of it when asked to
			SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
			SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1");
			// By place, not by letter: a Nintendo pad has A where the PS5 has its circle
			SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
			EnterCriticalSection(&g.sdl_lock);
			bool ok = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0;
			LeaveCriticalSection(&g.sdl_lock);
			if(!ok)
			{
				CHIAKI_LOGE(&g.log, "SDL gamepad failed: %s", SDL_GetError());
				Sleep(2000);
				continue;
			}
			// State is read directly, so nothing would ever empty the event queue
			SDL_JoystickEventState(SDL_IGNORE);
			SDL_GameControllerEventState(SDL_IGNORE);
			sdl_on = true;
		}
		// SDL's device windows made on this thread only hear about new pads through its messages
		MSG msg;
		while(PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
			DispatchMessageW(&msg);
		SDL_GameControllerUpdate();
#ifdef PSSTREAM_TEST
		pad_test_script();
#endif
		if(SDL_NumJoysticks() != devices_logged)
		{
			devices_logged = SDL_NumJoysticks();
			CHIAKI_LOGI(&g.log, "Gamepad devices found: %d", devices_logged);
		}

		for(int i = 0; i < PAD_MAX; i++)
			if(pads[i] && !SDL_GameControllerGetAttached(pads[i]))
			{
				SDL_GameControllerClose(pads[i]);
				pads[i] = NULL;
			}
		bool fresh = false;
		for(int index = 0; index < SDL_NumJoysticks(); index++)
		{
			SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);
			bool known = false;
			for(int i = 0; i < PAD_MAX; i++)
				known = known || (pads[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[i])) == id);
			if(known || (id == open_failed && GetTickCount() - open_failed_at < PAD_REOPEN_MS))
				continue;
			bool known_pad = SDL_IsGameController(index);
			if(!known_pad)
				pad_add_generic_mapping(index);
			for(int i = 0; i < PAD_MAX; i++)
				if(!pads[i])
				{
					pads[i] = SDL_GameControllerOpen(index);
					fresh = true;
					pad_known[i] = known_pad;
					if(pads[i])
						drift_load(i, pads[i]);
					if(!pads[i])
					{
						open_failed_at = GetTickCount();
						if(open_failed != id)
							CHIAKI_LOGW(&g.log, "Gamepad %s couldn't be opened: %s", SDL_JoystickNameForIndex(index), SDL_GetError());
						open_failed = id;
					}
					break;
				}
		}

		// Everything plugged in acts as one controller. A pad can show up twice through remapping
		// tools like DS4Windows, and this way it doesn't matter which copy answers.
		ChiakiControllerState state;
		chiaki_controller_state_set_idle(&state);
		const char *name = "";
		bool chords = true, ds5 = false;
		int dead = settings_get().pad_dead;
		for(int i = 0; i < PAD_MAX; i++)
		{
			SDL_GameController *pad = pads[i];
			if(!pad)
				continue;
			if(!name[0])
				name = SDL_GameControllerName(pad) && SDL_GameControllerName(pad)[0] ? SDL_GameControllerName(pad) : "Gamepad";
			// Wheels, keyboards and the like can show up as a joystick with an axis resting at one end, which
			// held a stick to the side for good. One that isn't a known gamepad counts from its first press on.
			if(!pad_known[i])
			{
				uint32_t pressed_on_it = 0;
				pad_map_buttons(pad, &pressed_on_it);
				if(!pressed_on_it)
					continue;
				pad_known[i] = true;
			}
			if(pad_is_playstation(pad))
				chords = false;
			ds5 = ds5 || pad_is_ds5(pad);
			pad_map_buttons(pad, &state.buttons);
			int l2 = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) >> 7;
			int r2 = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) >> 7;
			state.l2_state = l2 > state.l2_state ? (uint8_t)l2 : state.l2_state;
			state.r2_state = r2 > state.r2_state ? (uint8_t)r2 : state.r2_state;
			int sx, sy, axes[4];
			pad_axes(pad, axes);
			for(int k = 0; k < 4; k++)
				axes[k] = drift_apply(axes[k], pad_drift[i].center[k]);
			pad_stick(axes[0], axes[1], dead, &sx, &sy);
			state.left_x = pad_stronger(state.left_x, sx);
			state.left_y = pad_stronger(state.left_y, sy);
			pad_stick(axes[2], axes[3], dead, &sx, &sy);
			state.right_x = pad_stronger(state.right_x, sx);
			state.right_y = pad_stronger(state.right_y, sy);
		}
		drift_update(pads);
		drift_show(pads);
		pad_apply_chords(&state.buttons, chords);
		pad_touch(pads, &state);
		pad_set_name(name);
		pad_show(&state, !chords, ds5);

		bool in_session = g.session_live && g.connected;
#ifdef PSSTREAM_TEST
		in_session = in_session || g.test_pad_live;
#endif
		pad_try_run(pads, in_session, false);
		static int triggers_were = 1;
		if(settings_get().pad_triggers != triggers_were)
		{
			triggers_were = !triggers_were;
			ds5_changed = 1;
		}
		ds5_update(pads, in_session, fresh);
		pad_light_and_battery(pads, in_session, fresh);
		int percent = settings_get().pad_rumble;
		if(InterlockedExchange(&g.rumble_new, 0))
			for(int i = 0; i < PAD_MAX; i++)
				if(pads[i])
					SDL_GameControllerRumble(pads[i], pad_strength(g.rumble_left, percent), pad_strength(g.rumble_right, percent), g.rumble_ms ? (Uint32)g.rumble_ms : PAD_RUMBLE_MS);

		// The session can end at any moment, and the library rejects a repeat of the same state itself
		bool live = false, sender = false;
		EnterCriticalSection(&g.pad_lock);
		if(g.session_live && g.connected)
		{
			chiaki_session_set_controller_state(&g.session, &state);
			live = true;
			sender = g.session.stream_connection.feedback_sender_active;
		}
		LeaveCriticalSection(&g.pad_lock);
		// Says once a session where a press went, so a pad that "does nothing" can be told apart from
		// one the PS5 never heard about
		static bool told;
		static uint32_t last_buttons;
		bool pressed = state.buttons & ~last_buttons;
		last_buttons = state.buttons;
		if(!live)
			told = false;
		else if(pressed && name[0])
		{
			InterlockedIncrement(&g.pad_presses);
			if(!told)
			{
				told = true;
				if(sender)
					CHIAKI_LOGI(&g.log, "Gamepad press sent to the PS5 (buttons %#x)", (unsigned)state.buttons);
				else
					CHIAKI_LOGW(&g.log, "Gamepad press not sent: this connection has no controller on the PS5");
			}
		}
		SDL_Delay(live ? PAD_POLL_MS : g.pad_view ? PAD_VIEW_POLL_MS : PAD_IDLE_POLL_MS);
	}
	pad_try_run(pads, false, true);
	ds5_update(pads, false, false);
	for(int waited = 0; haptics_opening && waited < 1500; waited += 10)
		Sleep(10); // SDL shuts down after this
	for(int i = 0; i < PAD_MAX; i++)
		if(pads[i])
			SDL_GameControllerClose(pads[i]);
	return 0;
}

// ---------- session ----------

static const Preset *preset_at(int i);
static void config_save_settings(const Settings *s);

// Automatic quality: which preset the next connection starts at, or -1 to stay. Only between connections,
// as a change means connecting again, and lowering it in the middle of a bad spell never helped in the
// sessions looked at. 360p is left out, as the PS5 repairs lost frames worst there, and so is 60 FPS,
// which asks more of the Wi-Fi than a session at 30 can tell.
#define AUTO_LOWEST 1
#define AUTO_HIGHEST 3
static int quality_next(const Settings *s, double minutes, double lost_a_minute, double fps)
{
	bool bad = minutes >= 1 && (lost_a_minute > 40 || fps < s->fps * 0.8), good = minutes >= 3 && lost_a_minute < 6 && fps > s->fps * 0.95;
	int lower = -1, higher = -1;
	for(int i = AUTO_LOWEST; i <= AUTO_HIGHEST; i++)
	{
		if(preset_at(i)->kbps < s->kbps)
			lower = i;
		if(higher < 0 && preset_at(i)->kbps > s->kbps)
			higher = i;
	}
	return bad ? lower : good ? higher : -1;
}

static void quality_auto(double minutes)
{
	Settings s = settings_get();
	if(!s.auto_quality || g.audio_only)
		return;
	int next = quality_next(&s, minutes, g.video_lost_total / minutes, g.video_frames_total / (minutes * 60));
	if(next < 0)
		return;
	const Preset *p = preset_at(next);
	CHIAKI_LOGI(&g.log, "Automatic quality: %s to %dp at %d kbps from the next connection", p->kbps < s.kbps ? "down" : "up", resolutions[p->res].height, p->kbps);
	EnterCriticalSection(&g.lock);
	g.settings.res = p->res;
	g.settings.fps = p->fps;
	g.settings.kbps = p->kbps;
	g.settings.h265 = p->h265;
	s = g.settings;
	LeaveCriticalSection(&g.lock);
	config_save_settings(&s);
	InterlockedExchange(&g.settings_moved, 1);
}

// One line per session with what the 30 s reports say piece by piece, so sessions and days can be
// compared at a glance. The 3-frame gaps are the loop that broke up the picture at low bitrates.
static void session_summary(void)
{
	if(!g.connected)
		return;
	double minutes = (GetTickCount() - g.connected_at) / 60000.0;
	if(minutes < 0.1)
		return;
	// The video receiver is freed by now; the stream connection kept its counts
	unsigned gaps = g.session.stream_connection.frame_gaps, gaps3 = g.session.stream_connection.frame_gaps3;
	char video[160] = "audio only";
	if(!g.audio_only)
		snprintf(video, sizeof(video), "%.1f fps, %.1f lost frames a minute, frames missing %u times (%u of them exactly 3 frames), %.1f Mbps on average",
				g.video_frames_total / (minutes * 60), g.video_lost_total / minutes, gaps, gaps3,
				g.sess_mbps_n ? g.sess_mbps_sum / g.sess_mbps_n : 0.0);
	char modem[64] = "";
	if(g.sess_modem_sent)
		snprintf(modem, sizeof(modem), ", modem ping lost %ld of %ld", (long)g.sess_modem_lost, (long)g.sess_modem_sent);
	CHIAKI_LOGI(&g.log, "Session summary: %.1f min, %s, %.2f audio dropouts a minute, longest sound gap %ld ms%s",
			minutes, video, g.audio_dropouts / minutes, (long)g.sess_gap_max, modem);
	quality_auto(minutes);
}

static void session_event_cb(ChiakiEvent *event, void *user)
{
	(void)user;
	switch(event->type)
	{
		case CHIAKI_EVENT_CONNECTED:
			g.connected_at = GetTickCount();
			g.last_rx = g.connected_at;
			g.connected = 1;
			SetEvent(g.wake);
			set_status(g.want_video ? L"Bağlandı. Görüntü açık" : L"Bağlandı. Ses açık");
			break;
		case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
			g.fatal = 1;
			set_status(L"PS5'te Remote Play giriş şifresi açık, kapatıp tekrar dene");
			g.ended = 1;
			SetEvent(g.wake);
			break;
		case CHIAKI_EVENT_RUMBLE:
			g.rumble_left = event->rumble.left;
			g.rumble_right = event->rumble.right;
			g.rumble_ms = PAD_RUMBLE_MS;
			g.rumble_new = 1;
			break;
		case CHIAKI_EVENT_LED_COLOR:
			g.pad_light = 1 << 24 | event->led_state[0] << 16 | event->led_state[1] << 8 | event->led_state[2];
			g.pad_light_new = 1;
			break;
		case CHIAKI_EVENT_TRIGGER_EFFECTS:
			ds5_triggers_set(event->trigger_effects.type_left, event->trigger_effects.left, event->trigger_effects.type_right, event->trigger_effects.right);
			break;
		case CHIAKI_EVENT_TRIGGER_INTENSITY:
		case CHIAKI_EVENT_HAPTIC_INTENSITY:
			ds5_intensity_set(event->type == CHIAKI_EVENT_TRIGGER_INTENSITY, event->intensity);
			break;
		case CHIAKI_EVENT_QUIT:
			g.quit_reason = event->quit.reason;
			CHIAKI_LOGI(&g.log, "Session quit: %s (%s)", chiaki_quit_reason_string(event->quit.reason),
					event->quit.reason_str ? event->quit.reason_str : "");
			session_summary();
			g.ended = 1;
			SetEvent(g.wake);
			break;
		default:
			break;
	}
}

static void profile_set(ChiakiConnectVideoProfile *p, int res, int fps, int kbps, ChiakiCodec codec, bool safe)
{
	if(safe && kbps < SAFE_KBPS)
		kbps = SAFE_KBPS;
	p->width = resolutions[res].width;
	p->height = resolutions[res].height;
	p->max_fps = fps;
	p->bitrate = kbps;
	p->codec = codec;
}

static void host_get(char *out, size_t size)
{
	EnterCriticalSection(&g.lock);
	snprintf(out, size, "%s", g.host);
	LeaveCriticalSection(&g.lock);
}

static void host_set(const char *host)
{
	EnterCriticalSection(&g.lock);
	snprintf(g.host, sizeof(g.host), "%s", host);
	LeaveCriticalSection(&g.lock);
}

// The haptics strength below which nothing is felt, as chiaki-ng uses it
#define HAPTICS_MIN_STRENGTH 100
// Each haptics piece covers 10 ms; a little longer keeps a steady vibration from stuttering
#define HAPTICS_RUMBLE_MS 60

// The PS5 blanks what it won't stream, like some cutscenes and menus, and says so. With nothing set
// for this, chiaki called an empty pointer and the app crashed (GTA 6, 2026-11-24 01:24).
static void cant_display_cb(void *user, bool cant_display)
{
	(void)user;
	CHIAKI_LOGI(&g.log, cant_display ? "The PS5 doesn't stream what it shows now" : "The PS5 streams the picture again");
	if(g.connected)
		set_status(cant_display ? L"PS5 şu an gösterdiğini yayınlamıyor (korumalı sahne). Geçince görüntü geri gelir"
			: (g.want_video ? L"Bağlandı. Görüntü açık" : L"Bağlandı. Ses açık"));
}

// A DualSense gets its vibration as a sound wave rather than rumble commands, and one on a cable plays it.
// An Xbox or other pad, or a DualSense on Bluetooth, can only rumble, so the wave's loudness on each side
// becomes the rumble strength, as chiaki-ng does it.
static void haptics_frame_cb(uint8_t *buf, size_t buf_size, void *user)
{
	(void)user;
	const size_t sample = 2 * sizeof(int16_t);
	if(buf_size < sample || buf_size % sample)
		return;
	size_t count = buf_size / sample;
	AcquireSRWLockShared(&ds5_lock);
	bool off = ds5_haptics_off;
	ReleaseSRWLockShared(&ds5_lock);
	if(off)
		return;
	if(haptics_play(buf, count))
		return;
	uint32_t sum_l = 0, sum_r = 0;
	for(size_t i = 0; i < count; i++)
	{
		int16_t l, r;
		memcpy(&l, buf + i * sample, sizeof(l));
		memcpy(&r, buf + i * sample + sizeof(l), sizeof(r));
		sum_l += (uint32_t)abs(l) * 2;
		sum_r += (uint32_t)abs(r) * 2;
	}
	uint32_t left = sum_l / count, right = sum_r / count;
	left = left > HAPTICS_MIN_STRENGTH ? (left > 65535 ? 65535 : left) : 0;
	right = right > HAPTICS_MIN_STRENGTH ? (right > 65535 ? 65535 : right) : 0;
	LONG l8 = (LONG)((left + 256) / 257), r8 = (LONG)((right + 256) / 257);
	// Quiet pieces only matter when they end a vibration
	if(!l8 && !r8 && !g.rumble_left && !g.rumble_right)
		return;
	if((l8 || r8) && !InterlockedExchange(&g.haptics_logged, 1))
		CHIAKI_LOGI(&g.log, "PS5 vibration reached the gamepad");
	g.rumble_left = l8;
	g.rumble_right = r8;
	g.rumble_ms = HAPTICS_RUMBLE_MS;
	g.rumble_new = 1;
}

static bool session_start(bool video, const Settings *s, bool safe)
{
	ChiakiCodec codec = s->h265 ? CHIAKI_CODEC_H265 : CHIAKI_CODEC_H264;
	// 360p H.265 is newer here than the connection that always worked, so a refusal goes back to that
	if(safe && s->res == RES_MIN)
		codec = CHIAKI_CODEC_H264;
	ChiakiConnectInfo info;
	memset(&info, 0, sizeof(info));
	info.ps5 = true;
	char host[256];
	host_get(host, sizeof(host));
	info.host = host;
	memcpy(info.regist_key, g.regist_key, sizeof(info.regist_key));
	memcpy(info.morning, g.morning, sizeof(info.morning));
	profile_set(&info.video_profile, s->res, s->fps, s->kbps, codec, safe);
	info.video_profile_auto_downgrade = true;
	info.packet_loss_max = s->loss_pct / 100.0;
	// A frame Wi-Fi left too broken to repair used to stop the picture until the PS5 sent a whole new
	// one. In the GTA 6 session of 2026-11-19 that happened 42 times, often for over a second and once
	// for 10 s. The frames after it are now decoded anyway: the PS5, told of the broken frame, mostly builds
	// the next ones on an undamaged one within 0.1 s, and the ones built on the broken frame are held
	// back for up to a second (see DAMAGED_HOLD_MS) while a whole picture is asked for.
	info.enable_idr_on_fec_failure = false;
	// Without a gamepad on the PC there's no virtual controller, so the DualSense stays connected to the PS5
	info.disable_controller = !s->gamepad;
	// PS5 games turn a DualShock 4 away ("PS5 games can't be played with a DUALSHOCK 4"), and that is
	// what the PS5 was told a PC pad is. Only the home screen and PS4 games took its presses. chiaki-ng
	// always says DualSense for a PS5.
	info.enable_dualsense = !info.disable_controller;
	info.audio_video_disabled = video ? 0 : CHIAKI_VIDEO_DISABLED;

	chiaki_opus_decoder_init(&g.opus, &g.log);
	chiaki_opus_decoder_set_cb(&g.opus, audio_settings_cb, audio_frame_cb, NULL);
	if(video && !video_start(codec, s->fps, s->hw != 0))
	{
		chiaki_opus_decoder_fini(&g.opus);
		return false;
	}

	g.connected = 0;
	g.ended = 0;
	g.audio_dropouts = 0;
	g.audio_only = !video;
	g.audio_rx_at = 0;
	g.video_fps10 = 0;
	g.video_made_fps10 = 0;
	g.video_lost_total = 0;
	g.video_frames_total = 0;
	g.sess_gap_max = 0;
	g.sess_modem_sent = 0;
	g.sess_modem_lost = 0;
	g.sess_mbps_sum = 0;
	g.sess_mbps_n = 0;
	ChiakiErrorCode err = chiaki_session_init(&g.session, &info, &g.log);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		CHIAKI_LOGE(&g.log, "Session init failed: %s", chiaki_error_string(err));
		goto error;
	}

	// The console keeps sending video even when the client ignores it, and chiaki_session_init
	// forces 2 Mbps when video is disabled, so the smallest stream has to be set afterwards.
	if(!video)
		profile_set(&g.session.connect_info.video_profile, RES_MIN, 30, s->ao_kbps, CHIAKI_CODEC_H264, safe);

	chiaki_session_set_event_cb(&g.session, session_event_cb, NULL);
	ChiakiCtrlDisplaySink display = { 0 };
	display.cantdisplay_cb = cant_display_cb;
	chiaki_session_ctrl_set_display_sink(&g.session, &display);
	ChiakiAudioSink sink;
	chiaki_opus_decoder_get_sink(&g.opus, &sink);
	chiaki_session_set_audio_sink(&g.session, &sink);
	if(info.enable_dualsense)
	{
		g.haptics_logged = 0;
		ChiakiAudioSink haptics = { 0 };
		haptics.frame_cb = haptics_frame_cb;
		chiaki_session_set_haptics_sink(&g.session, &haptics);
	}
	if(video)
		chiaki_session_set_video_sample_cb(&g.session, video_sample_cb, &g.decoder);

	err = chiaki_session_start(&g.session);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		CHIAKI_LOGE(&g.log, "Session start failed: %s", chiaki_error_string(err));
		chiaki_session_fini(&g.session);
		goto error;
	}
	InterlockedExchange(&g.session_live, 1);
	CHIAKI_LOGI(&g.log, "Session started: %ux%u@%u %u kbps, video %s, controller %s%s",
			g.session.connect_info.video_profile.width, g.session.connect_info.video_profile.height,
			g.session.connect_info.video_profile.max_fps, g.session.connect_info.video_profile.bitrate, video ? "on" : "off", info.disable_controller ? "hidden" : "announced", info.enable_dualsense ? " as a DualSense" : "");
	return true;

error:
	if(video)
		video_stop();
	chiaki_opus_decoder_fini(&g.opus);
	return false;
}

static void session_stop(bool video)
{
	// The next session, even after a restart, starts from the buffer this one settled on
	static int saved_target;
	if(g.audio_target_ms && g.audio_target_ms != saved_target)
	{
		config_set_int("audio_target", g.audio_target_ms);
		saved_target = g.audio_target_ms;
	}
	EnterCriticalSection(&g.pad_lock);
	g.session_live = 0;
	LeaveCriticalSection(&g.pad_lock);
	chiaki_session_stop(&g.session);
	chiaki_session_join(&g.session);
	chiaki_session_fini(&g.session);
	g.connected = 0;
	if(video)
		video_stop();
	chiaki_opus_decoder_fini(&g.opus);
	AcquireSRWLockExclusive(&audio_lock);
	if(g.audio_dev)
	{
		SDL_PauseAudioDevice(g.audio_dev, 1);
		SDL_ClearQueuedAudio(g.audio_dev);
		g.audio_waiting = true;
	}
	ReleaseSRWLockExclusive(&audio_lock);
}

static const wchar_t *quit_reason_text(ChiakiQuitReason reason)
{
	switch(reason)
	{
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE:
			return L"PS5 başka bir Remote Play bağlantısında, tekrar deneniyor...";
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_CRASH:
			return L"PS5'te Remote Play hata verdi, tekrar deneniyor...";
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_VERSION_MISMATCH:
			return L"PS5 yazılımı bu sürümle uyumsuz";
		case CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN:
			return L"PS5 kapandı, açılması bekleniyor...";
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_CONNECTION_REFUSED:
		case CHIAKI_QUIT_REASON_CTRL_CONNECTION_REFUSED:
			return L"PS5 bağlantıyı reddetti, tekrar deneniyor...";
		default:
			return L"Bağlantı yok, tekrar deneniyor...";
	}
}

static bool quit_reason_is_final(ChiakiQuitReason reason)
{
	return reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_VERSION_MISMATCH;
}

// Only a console that accepted the session and then ended the stream may be refusing the
// bitrate. A console that's off or still busy says nothing about it.
static bool quit_reason_refused_stream(ChiakiQuitReason reason)
{
	// Only a console that hangs up on purpose. An unknown stream error is usually the handshake
	// lost on weak Wi-Fi, and raising the bitrate for that only made the next try heavier.
	return reason == CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_DISCONNECTED;
}

// Stops Windows' periodic Wi-Fi scans, which stall traffic for moments, and asks the driver for
// streaming mode. No admin rights needed; Windows undoes both when the handle closes.
#define WIFI_UNKNOWN -1
#define WIFI_NONE -2
#define WIFI_REFRESH_MS 10000
#define WIFI_OTHER_NET_RECENT_MS 600000

static void config_read(const wchar_t *section, const char *key, char *buf, DWORD size);
static void config_write(const wchar_t *section, const char *key, const char *value);

// Routers left on "auto channel" move their Wi-Fi to another channel now and then, and every device
// on it loses the connection for a few seconds up to a minute. That looks exactly like an app choking
// the internet, so the log says when it happens. The last channel is kept, so a move while the app
// was closed shows too. live: seen during a session, so it explains a dropout happening now.
static void wifi_note_channel(const DOT11_MAC_ADDRESS bssid, const DOT11_SSID *ssid, ULONG channel, bool live)
{
	if(!channel)
		return;
	// The network a session ran on is the PS5's. Its name stays in memory only, so the log doesn't carry it.
	static char home[DOT11_SSID_MAX_LENGTH + 1];
	char name[DOT11_SSID_MAX_LENGTH + 1] = "";
	ULONG name_len = ssid->uSSIDLength < DOT11_SSID_MAX_LENGTH ? ssid->uSSIDLength : DOT11_SSID_MAX_LENGTH;
	memcpy(name, ssid->ucSSID, name_len);
	name[name_len] = 0;
	if(live && g.connected)
		strcpy(home, name);
	bool other_net = home[0] && strcmp(home, name) != 0;
	if(!other_net && g.wifi_other_net_at)
	{
		InterlockedExchange(&g.wifi_other_net_at, 0);
		CHIAKI_LOGI(&g.log, "This PC's Wi-Fi is back on the PS5's network");
	}
	char ap[16], seen[32], before[32] = "";
	snprintf(ap, sizeof(ap), "%02x%02x%02x%02x%02x%02x", bssid[0], bssid[1], bssid[2], bssid[3], bssid[4], bssid[5]);
	snprintf(seen, sizeof(seen), "%s/%lu", ap, channel);
	config_read(L"wifi", "router", before, sizeof(before));
	if(strcmp(before, seen) == 0)
		return;
	config_write(L"wifi", "router", seen);
	// Another router or access point is a different network, not a move. On 2026-12-14 00:34 this PC
	// went from channel 5 at 144 Mbps to channel 1 at 72 Mbps and the PS5 was out of reach for 4 minutes,
	// and nothing in the log said which.
	size_t ap_len = strlen(ap);
	if(strncmp(before, ap, ap_len) != 0 || before[ap_len] != '/')
	{
		if(other_net && !g.wifi_other_net_at)
		{
			CHIAKI_LOGW(&g.log, "This PC's Wi-Fi joined another network than the PS5's, on channel %lu", channel);
			InterlockedExchange(&g.wifi_other_net_at, (LONG)(GetTickCount() | 1));
		}
		else if(before[0] && !other_net)
			CHIAKI_LOGI(&g.log, "This PC's Wi-Fi moved to another access point%s, on channel %lu", home[0] ? " of the PS5's network" : "", channel);
		return;
	}
	if(live)
	{
		InterlockedExchange(&g.wifi_moved_at, (LONG)(GetTickCount() | 1));
		CHIAKI_LOGW(&g.log, "The router moved its Wi-Fi from channel %s to %lu just now. Every device on it loses the connection for a moment when that happens",
				before + ap_len + 1, channel);
	}
	else
		CHIAKI_LOGW(&g.log, "The router moved its Wi-Fi from channel %s to %lu since the last connection. Every device on it loses the connection for a moment when that happens",
				before + ap_len + 1, channel);
}

// Signal and channel of the Wi-Fi this PC is on. Measured once when connecting, it missed the signal
// sinking mid-game, which on weak Wi-Fi is the first thing worth knowing about a dropout.
static void wifi_read_link(void)
{
	WLAN_INTERFACE_INFO_LIST *list = NULL;
	if(!g.wlan || WlanEnumInterfaces(g.wlan, NULL, &list) != ERROR_SUCCESS)
		return;
	LONG signal = WIFI_NONE, channel_number = 0;
	for(DWORD i = 0; i < list->dwNumberOfItems; i++)
	{
		if(list->InterfaceInfo[i].isState != wlan_interface_state_connected)
			continue;
		const GUID *id = &list->InterfaceInfo[i].InterfaceGuid;
		DWORD size = 0;
		WLAN_CONNECTION_ATTRIBUTES *link = NULL;
		ULONG *channel = NULL;
		if(WlanQueryInterface(g.wlan, id, wlan_intf_opcode_current_connection, NULL, &size, (void **)&link, NULL) == ERROR_SUCCESS && link)
			signal = (LONG)link->wlanAssociationAttributes.wlanSignalQuality;
		if(WlanQueryInterface(g.wlan, id, wlan_intf_opcode_channel_number, NULL, &size, (void **)&channel, NULL) == ERROR_SUCCESS && channel)
			channel_number = (LONG)*channel;
		if(link && channel)
			wifi_note_channel(link->wlanAssociationAttributes.dot11Bssid, &link->wlanAssociationAttributes.dot11Ssid, *channel, true);
		if(link)
			WlanFreeMemory(link);
		if(channel)
			WlanFreeMemory(channel);
		break;
	}
	WlanFreeMemory(list);
	if(signal == WIFI_NONE && g.wifi_signal >= 0)
		CHIAKI_LOGW(&g.log, "Wi-Fi connection lost");
	else if(signal >= 0 && g.wifi_signal == WIFI_NONE)
		CHIAKI_LOGI(&g.log, "Wi-Fi connection back, signal %ld%% on channel %ld", (long)signal, (long)channel_number);
	g.wifi_signal = signal;
	g.wifi_channel = channel_number;
}

static void wifi_tune(bool on)
{
	if(!on)
	{
		if(g.wlan)
		{
			WlanCloseHandle(g.wlan, NULL);
			g.wlan = NULL;
			g.wifi_signal = WIFI_UNKNOWN;
			CHIAKI_LOGI(&g.log, "Wi-Fi low latency off");
		}
		return;
	}
	if(g.wlan)
		return;
	DWORD version;
	if(WlanOpenHandle(2, NULL, &version, &g.wlan) != ERROR_SUCCESS)
	{
		g.wlan = NULL;
		return;
	}
	WLAN_INTERFACE_INFO_LIST *list = NULL;
	if(WlanEnumInterfaces(g.wlan, NULL, &list) != ERROR_SUCCESS)
		return;
	for(DWORD i = 0; i < list->dwNumberOfItems; i++)
	{
		if(list->InterfaceInfo[i].isState != wlan_interface_state_connected)
			continue;
		const GUID *id = &list->InterfaceInfo[i].InterfaceGuid;
		BOOL off = FALSE, enable = TRUE;
		DWORD scan = WlanSetInterface(g.wlan, id, wlan_intf_opcode_background_scan_enabled, sizeof(off), &off, NULL);
		DWORD stream = WlanSetInterface(g.wlan, id, wlan_intf_opcode_media_streaming_mode, sizeof(enable), &enable, NULL);
		DWORD size = 0;
		BOOL *active = NULL;
		bool confirmed = WlanQueryInterface(g.wlan, id, wlan_intf_opcode_media_streaming_mode, NULL, &size, (void **)&active, NULL) == ERROR_SUCCESS && active && *active;
		if(active)
			WlanFreeMemory(active);
		CHIAKI_LOGI(&g.log, "Wi-Fi low latency on: scan result %lu, streaming result %lu, streaming active %d", scan, stream, confirmed);
		g.wifi_signal = WIFI_NONE;
		// Connection problems usually come down to these, so the log should say them
		WLAN_CONNECTION_ATTRIBUTES *link = NULL;
		ULONG *channel = NULL;
		bool have_link = WlanQueryInterface(g.wlan, id, wlan_intf_opcode_current_connection, NULL, &size, (void **)&link, NULL) == ERROR_SUCCESS && link;
		bool have_channel = WlanQueryInterface(g.wlan, id, wlan_intf_opcode_channel_number, NULL, &size, (void **)&channel, NULL) == ERROR_SUCCESS && channel;
		g.wifi_channel = have_channel ? (LONG)*channel : 0;
		if(have_link)
			g.wifi_signal = (LONG)link->wlanAssociationAttributes.wlanSignalQuality;
		if(have_link && have_channel)
			wifi_note_channel(link->wlanAssociationAttributes.dot11Bssid, &link->wlanAssociationAttributes.dot11Ssid, *channel, false);
		if(have_link)
			CHIAKI_LOGI(&g.log, "Wi-Fi link: signal %lu%%, receive %lu Mbps, send %lu Mbps, channel %lu",
					link->wlanAssociationAttributes.wlanSignalQuality, link->wlanAssociationAttributes.ulRxRate / 1000,
					link->wlanAssociationAttributes.ulTxRate / 1000, have_channel ? *channel : 0);
		if(link)
			WlanFreeMemory(link);
		if(channel)
			WlanFreeMemory(channel);
	}
	WlanFreeMemory(list);
}

static uint32_t sweep_next = 1; // next host part the sweep asks
static DWORD sweep_done_at; // when the last full sweep ended, 0 before one has
static bool sweep_ever_done;

// Asks for the console on the known address first, then on the whole network, so a PS5 that got a
// new address from the router is found again. sweep_per_round addresses of each network are also
// asked one by one each round, 0 for none. Returns false if no PS5 answered.
static bool ps5_search(const char *prefer, int rounds, int sweep_per_round, char *ip, size_t ip_size, bool *standby, char *host_id, size_t host_id_size)
{
	SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if(s == INVALID_SOCKET)
		return false;
	BOOL on = TRUE;
	DWORD timeout = 400;
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, (char *)&on, sizeof(on));
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&timeout, sizeof(timeout));

	uint32_t targets[17];
	int target_count = 0;
	uint32_t prefer_addr = prefer && prefer[0] ? inet_addr(prefer) : INADDR_NONE;
	if(prefer_addr != INADDR_NONE)
		targets[target_count++] = prefer_addr;
	targets[target_count++] = INADDR_BROADCAST;
	static char table_buf[4096];
	MIB_IPADDRTABLE *table = (MIB_IPADDRTABLE *)table_buf;
	ULONG table_size = sizeof(table_buf);
	if(GetIpAddrTable(table, &table_size, FALSE) == NO_ERROR)
		for(DWORD i = 0; i < table->dwNumEntries && target_count < 17; i++)
			if(table->table[i].dwAddr && table->table[i].dwAddr != htonl(INADDR_LOOPBACK))
				targets[target_count++] = table->table[i].dwAddr | ~table->table[i].dwMask;

	static const char msg[] = "SRCH * HTTP/1.1\ndevice-discovery-protocol-version:00030010\n";
	bool found = false;
	for(int round = 0; round < rounds && !g.quit; round++)
	{
		for(int i = 0; i < target_count; i++)
		{
			struct sockaddr_in to = { 0 };
			to.sin_family = AF_INET;
			to.sin_port = htons(9302);
			to.sin_addr.s_addr = targets[i];
			sendto(s, msg, sizeof(msg) - 1, 0, (struct sockaddr *)&to, sizeof(to));
		}
		// Many routers drop broadcasts between Wi-Fi devices, but pass a message sent to one address
		for(int k = 0; k < sweep_per_round; k++)
		{
			for(DWORD i = 0; i < table->dwNumEntries; i++)
			{
				uint32_t addr = ntohl(table->table[i].dwAddr);
				if(!addr || (addr >> 24) == 127 || (addr >> 16) == 0xA9FE)
					continue;
				struct sockaddr_in to = { 0 };
				to.sin_family = AF_INET;
				to.sin_port = htons(9302);
				to.sin_addr.s_addr = htonl((addr & 0xFFFFFF00) | sweep_next);
				sendto(s, msg, sizeof(msg) - 1, 0, (struct sockaddr *)&to, sizeof(to));
			}
			if(++sweep_next == 255)
			{
				sweep_next = 1;
				sweep_done_at = GetTickCount();
				sweep_ever_done = true;
			}
			Sleep(SWEEP_GAP_MS);
		}
		// Read every answer of this round, so a second PS5 at home can't win over the known one
		while(true)
		{
			char buf[1024];
			struct sockaddr_in from;
			int from_len = sizeof(from);
			int n = recvfrom(s, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &from_len);
			if(n <= 0)
				break;
			buf[n] = 0;
			if(!strstr(buf, "host-type:PS5"))
				continue;
			bool preferred = from.sin_addr.s_addr == prefer_addr;
			if(!found || preferred)
			{
				snprintf(ip, ip_size, "%s", inet_ntoa(from.sin_addr));
				*standby = strstr(buf, "HTTP/1.1 620") != NULL;
				const char *id = strstr(buf, "host-id:");
				if(host_id && id)
				{
					id += 8;
					snprintf(host_id, host_id_size, "%.*s", (int)strcspn(id, "\r\n"), id);
				}
			}
			found = true;
			if(preferred)
				break;
		}
		if(found)
			break;
	}
	closesocket(s);
	return found;
}

// Discovery answers get lost while Wi-Fi or Windows' firewall are still settling after startup,
// but the console's Remote Play port answers or it doesn't.
static bool ps5_port_open(const char *host, long timeout_ms)
{
	struct sockaddr_in to = { 0 };
	to.sin_family = AF_INET;
	to.sin_port = htons(9295);
	to.sin_addr.s_addr = inet_addr(host);
	if(to.sin_addr.s_addr == INADDR_NONE)
		return false;
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if(s == INVALID_SOCKET)
		return false;
	u_long nonblocking = 1;
	ioctlsocket(s, FIONBIO, &nonblocking);
	connect(s, (struct sockaddr *)&to, sizeof(to));
	fd_set writable, failed;
	FD_ZERO(&writable);
	FD_ZERO(&failed);
	FD_SET(s, &writable);
	FD_SET(s, &failed);
	struct timeval timeout = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
	bool open = select(0, NULL, &writable, &failed, &timeout) > 0 && FD_ISSET(s, &writable);
	closesocket(s);
	return open;
}

// A network coming up is the best moment to try again, so don't wait for the next retry.
static DWORD WINAPI network_watch_main(void *arg)
{
	(void)arg;
	while(!g.quit && NotifyAddrChange(NULL, NULL) == NO_ERROR)
	{
		g.network_changed = 1;
		SetEvent(g.wake);
	}
	return 0;
}

#define MODEM_PING_MS 1000
#define MODEM_PING_TIMEOUT_MS 500

// While connected, pings the modem once a second. The stream crosses Wi-Fi twice, PS5 to modem and
// modem to PC; Discord on the same PC kept working while the stream fell apart, and only this tells
// those two legs apart. A ping is 32 bytes, nothing next to the stream.
static void ping_once(HANDLE icmp, IPAddr to, volatile LONG *sent, volatile LONG *lost, volatile LONG *answers, volatile LONG *max_ms, volatile LONG *last)
{
	char data[32] = "Steadcast";
	char reply[sizeof(ICMP_ECHO_REPLY) + sizeof(data) + 8];
	DWORD n = IcmpSendEcho(icmp, to, data, sizeof(data), NULL, reply, sizeof(reply), MODEM_PING_TIMEOUT_MS);
	ICMP_ECHO_REPLY *r = (ICMP_ECHO_REPLY *)reply;
	InterlockedIncrement(sent);
	if(!n || r->Status != IP_SUCCESS)
	{
		InterlockedIncrement(lost);
		return;
	}
	InterlockedIncrement(answers);
	LONG ms = (LONG)r->RoundTripTime, old;
	if(last)
		*last = ms;
	while(ms > (old = *max_ms) && InterlockedCompareExchange(max_ms, ms, old) != old)
		;
}

static void host_get(char *out, size_t size);

static DWORD WINAPI modem_ping_main(void *arg)
{
	(void)arg;
	HANDLE icmp = IcmpCreateFile();
	if(icmp == INVALID_HANDLE_VALUE)
		return 0;
	IPAddr gateway = 0;
	bool was_live = false;
	while(!g.quit)
	{
		bool live = (g.want_audio || g.want_video) && g.connected;
		if(!live)
		{
			was_live = false;
			Sleep(MODEM_PING_MS);
			continue;
		}
		if(!was_live)
		{
			// The route to any internet address leaves through the modem; no packet is sent to find it
			MIB_IPFORWARDROW route;
			gateway = GetBestRoute(inet_addr("1.1.1.1"), 0, &route) == NO_ERROR ? route.dwForwardNextHop : 0;
			InterlockedExchange(&g.modem_answers, 0);
			InterlockedExchange(&g.ps5_answers, 0);
			InterlockedExchange(&g.ps5_ping_ms, -1);
			struct in_addr a = { .s_addr = gateway };
			CHIAKI_LOGI(&g.log, "Modem checks: %s", gateway ? inet_ntoa(a) : "no modem address found");
			was_live = true;
		}
		DWORD t0 = GetTickCount();
		if(gateway)
			ping_once(icmp, gateway, &g.modem_sent, &g.modem_lost, &g.modem_answers, &g.modem_max_ms, NULL);
		char host[256];
		host_get(host, sizeof(host));
		IPAddr ps5 = inet_addr(host);
		if(ps5 != INADDR_NONE && ps5 != gateway)
			ping_once(icmp, ps5, &g.ps5_sent, &g.ps5_lost, &g.ps5_answers, &g.ps5_max_ms, &g.ps5_ping_ms);
		DWORD spent = GetTickCount() - t0;
		if(spent < MODEM_PING_MS)
			Sleep(MODEM_PING_MS - spent);
	}
	IcmpCloseHandle(icmp);
	return 0;
}

static bool ps5_wake_send(void);
static void config_set(const char *key, const char *value);

static bool stream_changed(const Settings *a, const Settings *b, bool video)
{
	if(a->loss_pct != b->loss_pct || a->gamepad != b->gamepad)
		return true;
	if(!video)
		return a->ao_kbps != b->ao_kbps;
	return a->res != b->res || a->fps != b->fps || a->kbps != b->kbps || a->h265 != b->h265 || a->hw != b->hw;
}

// All session start/stop happens here because stopping can block for seconds.
static DWORD WINAPI worker_main(void *arg)
{
	(void)arg;
	bool running = false, run_video = false, safe = false, waiting = false, hold_status = false;
	bool video_shown = false; // the video window of a connection with video is showing, not hidden
	int fails = 0;
	Settings run = { 0 };
	DWORD retry_at = 0, trying_since = 0, wake_at = 0;
	DWORD dropped_at = 0; // a connection dropped with "Auto reconnect" off, and is being tried again
	DWORD hidden_base_at = 0; // video hidden on a connection with video: dropouts counted from here
	LONG hidden_base_drops = 0;
	int probes = 0, wake_tries = 0;
	bool may_wake = true, id_checked = false;
	bool unanswered = false; // the port opened last time, but the request to it got no answer
	CloseHandle(CreateThread(NULL, 0, network_watch_main, NULL, 0, NULL));
	CloseHandle(CreateThread(NULL, 0, modem_ping_main, NULL, 0, NULL));
	while(true)
	{
		DWORD timeout = INFINITE;
		if(waiting)
		{
			LONG left = (LONG)(retry_at - GetTickCount());
			timeout = left > 0 ? (DWORD)left : 0;
		}
		else if(running && g.connected)
			timeout = 1000; // to notice a stream that went quiet
		WaitForSingleObject(g.wake, timeout);
		if(InterlockedExchange(&g.network_changed, 0))
		{
			// Reconnecting Wi-Fi forgets the low latency settings, so they're applied again below
			wifi_tune(false);
			if(waiting && !running)
			{
				CHIAKI_LOGI(&g.log, "Network changed, trying again soon");
				trying_since = GetTickCount();
				retry_at = trying_since + 1000;
			}
			else if(running)
				// Wi-Fi dropping and coming back mid-game shows up here, which explains a gap that follows
				CHIAKI_LOGI(&g.log, "Network changed during the session");
		}

		bool want_video = g.want_video != 0;
		bool want_any = !g.quit && (g.want_audio || want_video);
		Settings s = settings_get();
		// Only while connected, so a PS5 that's off doesn't keep the PC awake or its Wi-Fi tuned
		bool live = want_any && g.connected;
		// Connecting has to survive the same Wi-Fi stalls as playing
		wifi_tune((live || (running && want_any)) && s.wifi_opt);
		// The PC often sits untouched while the game plays on the TV
		SetThreadExecutionState(ES_CONTINUOUS | (live ? ES_SYSTEM_REQUIRED : 0) | (live && want_video ? ES_DISPLAY_REQUIRED : 0));
		if(live)
		{
			fails = 0;
			trying_since = 0;
			dropped_at = 0;
			probes = 0;
			wake_tries = 0;
			g.ps5_standby = 0;
			// A connected PS5 was on purpose or was already on. If it goes away from here, someone
			// probably turned it off, and it must not come back by itself.
			may_wake = false;
			static DWORD device_looked_at;
			if(GetTickCount() - device_looked_at >= AUDIO_CHOSEN_LOOK_MS)
			{
				device_looked_at = GetTickCount();
				audio_chosen_back();
			}
			static DWORD wifi_read_at;
			if(g.wlan && GetTickCount() - wifi_read_at >= WIFI_REFRESH_MS)
			{
				wifi_read_at = GetTickCount();
				wifi_read_link();
			}
			if(!id_checked && !g.host_id[0])
			{
				// Remembers which console this is, so a second one at home can't take its place
				char host[256], ip[64] = "", id[16] = "";
				bool standby = false;
				host_get(host, sizeof(host));
				if(ps5_search(host, 2, 0, ip, sizeof(ip), &standby, id, sizeof(id)) && strcmp(ip, host) == 0 && id[0])
				{
					snprintf(g.host_id, sizeof(g.host_id), "%s", id);
					config_set("host_id", id);
				}
			}
			id_checked = true;
		}

		if(running)
		{
			// Signed, as something can arrive between reading the two times
			if(g.connected && (LONG)(GetTickCount() - g.last_rx) > STALL_MS && !g.ended)
			{
				CHIAKI_LOGI(&g.log, "Nothing from the PS5 for %d s, connecting again", STALL_MS / 1000);
				g.quit_reason = CHIAKI_QUIT_REASON_STREAM_CONNECTION_UNKNOWN;
				g.ended = 1;
			}
			bool ended = InterlockedExchange(&g.ended, 0) != 0;
			bool changed = stream_changed(&s, &run, run_video);
			bool restart = InterlockedExchange(&g.restart_wanted, 0) && g.connected && !ended && want_any;
			bool lighten = false;
			if(running && run_video && !video_shown && hidden_base_at && g.connected && !ended && want_any && !want_video)
			{
				if(g.audio_dropouts - hidden_base_drops >= HIDDEN_LIGHTEN_DROPS)
				{
					lighten = true;
					CHIAKI_LOGI(&g.log, "Video hidden and the sound broke up %ld times, connecting again with sound only",
						(long)(g.audio_dropouts - hidden_base_drops));
				}
				else if(GetTickCount() - hidden_base_at > HIDDEN_LIGHTEN_WINDOW_MS)
				{
					hidden_base_at = GetTickCount();
					hidden_base_drops = g.audio_dropouts;
				}
			}
			// Turning video off keeps a connection that has video: its window only hides and the sound
			// goes on, so turning it back on is instant. Reconnecting took 7 to 21 s each way in the
			// user's sessions, as the PS5 says "in use" for a while after the last connection.
			if(running && run_video && want_video != video_shown && !ended && want_any && !changed)
			{
				video_shown = want_video;
				CHIAKI_LOGI(&g.log, "Video %s, the connection stays", want_video ? "shown again" : "hidden");
				hidden_base_at = want_video ? 0 : GetTickCount();
				hidden_base_drops = g.audio_dropouts;
				if(g.connected)
					set_status(want_video ? L"Bağlandı. Görüntü açık" : L"Bağlandı. Ses açık, görüntü gizli (açınca anında gelir)");
			}
			if(ended || !want_any || (want_video && !run_video) || changed || lighten || restart)
			{
				hidden_base_at = 0;
				bool was_connected = g.connected != 0;
				ChiakiQuitReason reason = g.quit_reason;
				session_stop(run_video);
				running = false;
				waiting = true;
				if(changed)
					safe = false;
				if(ended && want_any)
				{
					if(!was_connected && quit_reason_refused_stream(reason) && !safe)
					{
						safe = true;
						CHIAKI_LOGI(&g.log, "The PS5 refused the stream, trying again with at least %d kbps", SAFE_KBPS);
					}
					// "Auto reconnect" is about a connection that dropped. Getting connected in the first place
					// is always retried: with the setting off, the PS5's "in use" for a few seconds after
					// the previous connection turned everything off, and from 2026-11-27 to 12-03 the user
					// clicked again and restarted the app over and over instead.
					if(!s.reconnect && was_connected && reason != CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN)
					{
						dropped_at = GetTickCount();
						CHIAKI_LOGI(&g.log, "Connection dropped (%s), trying again for %d s although auto reconnect is off",
							chiaki_quit_reason_string(reason), DROP_RETRY_MS / 1000);
					}
					bool give_up = !s.reconnect && (was_connected ? !dropped_at : dropped_at && GetTickCount() - dropped_at > DROP_RETRY_MS);
					if(g.fatal || quit_reason_is_final(reason) || give_up)
					{
						CHIAKI_LOGI(&g.log, "Connection ended (%s), not trying again: %s", chiaki_quit_reason_string(reason),
							g.fatal ? "needs the user" : quit_reason_is_final(reason) ? "can't work" : "auto reconnect is off");
						if(!g.fatal)
							set_status(quit_reason_is_final(reason) ? quit_reason_text(reason) : L"Bağlantı koptu");
						g.fatal = 0;
						dropped_at = 0;
						// Keep the reason on screen instead of replacing it with "off"
						hold_status = true;
						g.want_audio = 0;
						g.want_video = 0;
						PostMessageW(g.hwnd, WM_APP_ALL_OFF, 0, 0);
						waiting = false;
						continue;
					}
					if(!was_connected)
						fails++;
					unanswered = !was_connected && reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN;
					if(!trying_since)
						trying_since = GetTickCount();
					// Right after startup the network needs a moment, so keep trying quickly and quietly
					bool early = GetTickCount() - trying_since < RETRY_FAST_WINDOW_MS;
					int delay = early ? RETRY_FAST_MS : RETRY_MAX_MS;
					if(reason == CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN && delay < RETRY_AFTER_SHUTDOWN_MS)
						delay = RETRY_AFTER_SHUTDOWN_MS;
					// A request that got no answer at all while the PS5 still lets go of our last connection
					// is the same wait: on 2026-12-06 one came between two "in use" answers
					if((reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE || reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN)
						&& GetTickCount() - trying_since < IN_USE_QUIET_MS)
						delay = RETRY_IN_USE_MS;
					retry_at = GetTickCount() + delay;
					const wchar_t *text = quit_reason_text(reason);
					if(wcscmp(text, L"Bağlantı yok, tekrar deneniyor...") == 0)
						text = early ? L"PS5'e bağlanılıyor..." : L"PS5'e ulaşılamıyor. Açık mı? Denemeye devam ediyorum";
					// The PS5 stays "in use" for seconds after our own previous connection
					if(reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE)
						text = GetTickCount() - trying_since < IN_USE_QUIET_MS ? L"PS5'e bağlanılıyor..."
							// Longer than our own leftover connection lasts: Chiaki or PS Remote Play has it
							: L"PS5 başka bir uygulamada açık (Chiaki, PS Remote Play?). Onu kapatınca bağlanacağım";
					if(dropped_at && reason != CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE)
						text = L"Bağlantı koptu, tekrar bağlanıyor...";
					else if(dropped_at)
						text = L"PS5'e bağlanılıyor...";
					set_status(text);
					CHIAKI_LOGI(&g.log, "Connection attempt failed (%s), %d in a row, next in %d ms", chiaki_quit_reason_string(reason), fails, delay);
				}
				else
				{
					retry_at = GetTickCount() + RECONNECT_MS;
					if(lighten)
						set_status(L"Ses kesiliyordu, sadece sesle yeniden bağlanıyor...");
					else if(restart)
						set_status(L"Görüntü takılıyordu, yeniden bağlanıyor...");
					else if(want_any)
						set_status(L"Yeni ayarlarla yeniden bağlanıyor...");
				}
			}
		}
		if(g.quit)
			break;
		if(!want_any)
		{
			if(hold_status)
				hold_status = false;
			else if(waiting || !running)
				set_status(g.paired ? L"Kapalı. Başlamak için Ses veya Görüntü'ye bas" : L"Önce Eşleştirme sayfasından PS5'i bağla");
			waiting = false;
			safe = false;
			fails = 0;
			trying_since = 0;
			dropped_at = 0;
			probes = 0;
			wake_tries = 0;
			may_wake = true;
			id_checked = false;
			g.ps5_standby = 0;
			continue;
		}
		hold_status = false;
		if(!running && (!waiting || (LONG)(retry_at - GetTickCount()) <= 0))
		{
			waiting = false;
			if(!trying_since)
				trying_since = GetTickCount();
			{
				char host[256], ip[64] = "";
				bool standby = false;
				host_get(host, sizeof(host));
				// A full attempt takes 5 s to give up on a PS5 that's away. This takes a moment, so
				// connecting can begin the moment the console is back.
				probes++;
				// A name instead of an address can't be checked this way, so it goes straight to connecting.
				// The longer wait now and then covers a link too slow to answer in the usual time.
				bool open = inet_addr(host) == INADDR_NONE
					|| ps5_port_open(host, probes % PROBES_PER_LONG_WAIT == 0 ? PROBE_LONG_TIMEOUT_MS : PROBE_TIMEOUT_MS);
				if(!open)
				{
					char id[16] = "";
					bool sweep = probes >= SWEEP_AFTER_PROBES && (!sweep_ever_done || GetTickCount() - sweep_done_at >= SWEEP_REST_MS);
					bool answered = ps5_search(host, 1, sweep ? SWEEP_SLOW_PER_ROUND : 0, ip, sizeof(ip), &standby, id, sizeof(id));
					if(answered && strcmp(ip, host) != 0)
					{
						if(g.host_id[0] && id[0] && _stricmp(g.host_id, id) != 0)
						{
							if(probes % 30 == 1)
								CHIAKI_LOGI(&g.log, "A different PS5 answered, ignoring it");
							answered = false;
							standby = false;
						}
						else
						{
							CHIAKI_LOGI(&g.log, "PS5 moved to a new address");
							host_set(ip);
							PostMessageW(g.hwnd, WM_APP_HOST_CHANGED, 0, 0);
							open = !standby;
						}
					}
					g.ps5_standby = answered && standby;
					// A resting PS5 may not answer the search at all, so try waking it either way
					if(s.auto_wake && may_wake && g.paired && wake_tries < WAKE_MAX_TRIES && (LONG)(GetTickCount() - wake_at) >= 0)
					{
						wake_tries++;
						wake_at = GetTickCount() + WAKE_REPEAT_MS;
						ps5_wake_send();
					}
					if(probes % 30 == 1)
						CHIAKI_LOGI(&g.log, "PS5 check %d: port closed, search %s", probes, !answered ? "no answer" : standby ? "rest mode" : "on");
				}
				// A PS5 waking up opens the port, says nothing on it and drops off the network again. Each try at
				// that moment waited its full 5 s: on 2026-12-23 two of them put 25 s before the game.
				if(open && unanswered)
				{
					Sleep(PROBE_AGAIN_MS);
					open = ps5_port_open(host, PROBE_LONG_TIMEOUT_MS);
				}
				// Starting a session connects to this same port, so with it closed there's no point
				if(!open)
				{
					DWORD waited = GetTickCount() - trying_since;
					if(g.ps5_standby)
						set_status(s.auto_wake && may_wake ? L"PS5 uyanıyor..." : L"PS5 uyku modunda. Uyandırabilir veya PS5'i açabilirsin");
					else if(g.wifi_other_net_at && GetTickCount() - (DWORD)g.wifi_other_net_at < WIFI_OTHER_NET_RECENT_MS)
						set_status(L"Bilgisayar başka bir Wi-Fi ağına geçti, PS5'e oradan ulaşılamıyor. Windows'un Wi-Fi menüsünden PS5'in olduğu ağa bağlan");
					else
						set_status(waited < RETRY_FAST_WINDOW_MS ? L"PS5'e bağlanılıyor..." : L"PS5'e ulaşılamıyor. Açık mı? Denemeye devam ediyorum");
					waiting = true;
					retry_at = GetTickCount() + (waited >= PROBE_SLOW_AFTER_MS ? PROBE_SLOW_DELAY_MS : g.ps5_standby ? PROBE_STANDBY_DELAY_MS : PROBE_DELAY_MS);
					continue;
				}
				if(open)
					CHIAKI_LOGI(&g.log, "PS5 port open after %d checks", probes);
				g.ps5_standby = 0;
			}
			set_status(L"Bağlanıyor...");
			video_shown = want_video;
			if(session_start(want_video, &s, safe))
			{
				running = true;
				run_video = want_video;
				run = s;
			}
			else
			{
				set_status(L"Bağlantı başlatılamadı, tekrar deneniyor...");
				fails++;
				waiting = true;
				retry_at = GetTickCount() + RETRY_MS;
			}
		}
	}
	return 0;
}

// ---------- config ----------

static void hex_encode(const uint8_t *in, size_t n, char *out)
{
	for(size_t i = 0; i < n; i++)
		sprintf(out + i * 2, "%02x", in[i]);
}

static bool hex_decode(const char *in, uint8_t *out, size_t n)
{
	if(strlen(in) != n * 2)
		return false;
	for(size_t i = 0; i < n; i++)
	{
		unsigned int v;
		if(sscanf(in + i * 2, "%2x", &v) != 1)
			return false;
		out[i] = (uint8_t)v;
	}
	return true;
}

static void config_read(const wchar_t *section, const char *key, char *buf, DWORD size)
{
	wchar_t k[64], v[1024];
	MultiByteToWideChar(CP_UTF8, 0, key, -1, k, 64);
	GetPrivateProfileStringW(section, k, L"", v, 1024, g.config_path);
	if(!WideCharToMultiByte(CP_UTF8, 0, v, -1, buf, size, NULL, NULL))
		buf[0] = 0;
}

static void config_write(const wchar_t *section, const char *key, const char *value)
{
	wchar_t k[64], v[1024];
	MultiByteToWideChar(CP_UTF8, 0, key, -1, k, 64);
	MultiByteToWideChar(CP_UTF8, 0, value, -1, v, 1024);
	WritePrivateProfileStringW(section, k, v, g.config_path);
}

static void config_get(const char *key, char *buf, DWORD size)
{
	config_read(L"ps5", key, buf, size);
}

static void config_set(const char *key, const char *value)
{
	config_write(L"ps5", key, value);
}

static int config_int(const char *key, int fallback, int min, int max)
{
	wchar_t k[64];
	MultiByteToWideChar(CP_UTF8, 0, key, -1, k, 64);
	int v = GetPrivateProfileIntW(L"settings", k, fallback, g.config_path);
	return v < min || v > max ? fallback : v;
}

static void config_set_int(const char *key, int value)
{
	char v[16];
	snprintf(v, sizeof(v), "%d", value);
	config_write(L"settings", key, v);
}

#define RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
// The app was called PS Stream until 2.0. This value, the exe, the zip and the data folder keep that
// name: older versions look for them when they update, and settings and pairing stay where they are.
#define RUN_VALUE L"PS Stream"

static bool win_start_get(void)
{
	return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE, RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}

static void win_start_set(bool on)
{
	if(!on)
	{
		RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE);
		return;
	}
	wchar_t exe[MAX_PATH], line[MAX_PATH + 16];
	GetModuleFileNameW(NULL, exe, MAX_PATH);
	swprintf(line, MAX_PATH + 16, L"\"%ls\" --tray", exe);
	RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE, REG_SZ, line, (DWORD)((wcslen(line) + 1) * sizeof(wchar_t)));
}

static int hotkey_load(const char *key, int fallback)
{
	int hotkey = config_int(key, fallback, 0, 0xffff);
	int vk = LOBYTE(hotkey), f = HIBYTE(hotkey);
	// An older version allowed a bare ordinary key, which takes it away from every other program
	if(vk && !(f & (HOTKEYF_CONTROL | HOTKEYF_ALT)) && !(vk >= VK_F1 && vk <= VK_F24))
		return fallback;
	return hotkey;
}

// H.265 gives the same picture as H.264 in about 60% of the data, and on weak Wi-Fi less data means
// less lost. So every preset uses it wherever the graphics card decodes it, and falls back to
// H.264 where it doesn't. 360p needs it for more than the saving: chiaki can only point a frame whose
// reference was lost at another one in H.265, and in H.264 one lost frame stopped the picture until
// the PS5 sent a whole new one (2683 of 2683 such frames in the session of 2026-11-22 01:30).
// The caps are the same as above, from the same sessions, which all ran in H.265. At 6 Mbps the PS5 had
// no room for the frame it sends to repair a lost one, and the frames behind it got lost too: 1852 times
// in 38 minutes on 2026-12-01, 3 frames each, against none at 28.5 Mbps the same night.
static const Preset presets_hevc[] = {
	{ 1, 30, 3000, 1 },
	{ 2, 30, 8000, 1 },
	{ 3, 30, 28500, 1 },
	{ 4, 30, 30000, 1 },
	{ 4, 60, 50000, 1 },
};

// What the presets were up to 1.3.20, in both codecs, so settings left on one move to the new one
static const Preset presets_old[][5] = {
	{ { 1, 30, 500, 0 }, { 1, 30, 2000, 0 }, { 3, 30, 6000, 0 }, { 4, 60, 20000, 0 }, { 4, 60, 50000, 1 } },
	{ { 1, 30, 500, 1 }, { 1, 30, 2000, 1 }, { 3, 30, 15000, 1 }, { 4, 60, 12000, 1 }, { 4, 60, 50000, 1 } },
	// Balanced as 1.2.0 to 1.3.0 and 1.3.1 to 1.3.12 had it
	{ { 0 }, { 0 }, { 3, 30, 3500, 1 }, { 0 }, { 0 } },
	{ { 0 }, { 0 }, { 3, 30, 6000, 1 }, { 0 }, { 0 } },
};

static const Preset *preset_at(int i)
{
	return g.hevc_hw ? &presets_hevc[i] : &presets[i];
}

// Whether the graphics card that decodes video can decode H.265 itself
static bool hevc_hw_supported(void)
{
	static const GUID hevc_main = { 0x5b11d51b, 0x2f4c, 0x4452, { 0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0 } };
	ID3D11Device *dev = NULL;
	ID3D11VideoDevice *vdev = NULL;
	BOOL ok = FALSE;
	if(SUCCEEDED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, NULL))
		&& SUCCEEDED(ID3D11Device_QueryInterface(dev, &IID_ID3D11VideoDevice, (void **)&vdev)))
	{
		if(FAILED(ID3D11VideoDevice_CheckVideoDecoderFormat(vdev, &hevc_main, DXGI_FORMAT_NV12, &ok)))
			ok = FALSE;
	}
	if(vdev)
		ID3D11VideoDevice_Release(vdev);
	if(dev)
		ID3D11Device_Release(dev);
	return ok;
}

// The first card, which is the one FFmpeg decodes on
static UINT gpu_vendor(void)
{
	IDXGIFactory *factory = NULL;
	IDXGIAdapter *adapter = NULL;
	DXGI_ADAPTER_DESC desc = { 0 };
	if(SUCCEEDED(CreateDXGIFactory(&IID_IDXGIFactory, (void **)&factory)) && SUCCEEDED(IDXGIFactory_EnumAdapters(factory, 0, &adapter))
		&& FAILED(IDXGIAdapter_GetDesc(adapter, &desc)))
		desc.VendorId = 0;
	FG_RELEASE(adapter);
	FG_RELEASE(factory);
	return desc.VendorId;
}

static bool preset_is(const Preset *p, const Settings *s)
{
	return p->kbps && p->res == s->res && p->fps == s->fps && p->kbps == s->kbps && p->h265 == s->h265;
}

// Settings left on a preset follow it to the codec this PC can decode, both ways, so a preset picked
// before H.265 presets existed, or on another graphics card, still reads as that preset. A preset as
// an older version had it moves to today's. Settings picked by hand stay.
static void presets_follow_codec(Settings *s)
{
	for(int i = 0; i < PRESET_COUNT; i++)
	{
		const Preset *now = preset_at(i);
		bool was = preset_is(g.hevc_hw ? &presets[i] : &presets_hevc[i], s);
		for(size_t k = 0; k < sizeof(presets_old) / sizeof(presets_old[0]); k++)
			was |= preset_is(&presets_old[k][i], s);
		if(was && !preset_is(now, s))
		{
			CHIAKI_LOGI(&g.log, "Quality preset %d moves to %dp%s %s at %d kbps", i, resolutions[now->res].height,
					now->fps == 60 ? " 60" : "", now->h265 ? "H.265" : "H.264", now->kbps);
			s->res = now->res;
			s->fps = now->fps;
			s->kbps = now->kbps;
			s->h265 = now->h265;
			config_set_int("res", s->res);
			config_set_int("fps", s->fps);
			config_set_int("kbps", s->kbps);
			config_set_int("h265", s->h265);
			return;
		}
	}
}

static void config_load(void)
{
	char regist[64], morning[64];
	config_get("host", g.host, sizeof(g.host));
	config_get("host_id", g.host_id, sizeof(g.host_id));
	config_get("regist_key", regist, sizeof(regist));
	config_get("morning", morning, sizeof(morning));
	g.paired = hex_decode(regist, (uint8_t *)g.regist_key, sizeof(g.regist_key))
		&& hex_decode(morning, g.morning, sizeof(g.morning));

	Settings *s = &g.settings;
	const Preset *p = &presets[PRESET_DEFAULT]; // H.264 values here; presets_follow_codec moves them once hw is known
	s->res = config_int("res", p->res, RES_MIN, RES_COUNT - 1);
	s->fps = config_int("fps", p->fps, 30, 60) == 60 ? 60 : 30;
	s->kbps = config_int("kbps", p->kbps, 500, 100000);
	s->h265 = config_int("h265", p->h265, 0, 1);
	s->hw = config_int("hw", 1, 0, 1);
	g.hevc_hw = s->hw && hevc_hw_supported();
	g.gpu_vendor = gpu_vendor();
	s->framegen = config_int("framegen", 0, 0, FG_MADE_MAX);
	s->framegen_last = config_int("framegen_last", s->framegen ? s->framegen : 1, 1, FG_MADE_MAX);
	s->sharpen = config_int("sharpen", SHARPEN_DEFAULT, 0, 100);
	s->vivid = config_int("vivid", 0, 0, 100);
	s->auto_quality = config_int("auto_quality", 0, 0, 1);
	// RTX Video Super Resolution was always on where there is one, before there was a choice
	s->upscale = config_int("upscale", g.gpu_vendor == VENDOR_NVIDIA ? UPSCALE_RTX : UPSCALE_PLAIN, UPSCALE_PLAIN, UPSCALE_AI);
	// FSR was the only choice on other cards before the app had a network of its own
	if(config_int("upscale_v", 0, 0, 9) < 1)
	{
		if(s->upscale == UPSCALE_FSR && g.gpu_vendor != VENDOR_NVIDIA)
			s->upscale = UPSCALE_AI;
		config_set_int("upscale", s->upscale);
		config_set_int("upscale_v", 1);
	}
	if(s->upscale == UPSCALE_RTX && g.gpu_vendor != VENDOR_NVIDIA)
		s->upscale = UPSCALE_AI;
	CHIAKI_LOGI(&g.log, "H.265 hardware decoding %s", g.hevc_hw ? "available, presets use it" : "not available, presets use H.264");
	presets_follow_codec(s);
	s->ao_kbps = config_int("ao_kbps", 500, 100, 2000);
	s->volume = config_int("volume", 100, 0, 200);
	s->buffer_ms = config_int("buffer_ms", AUDIO_BUFFER_DEFAULT_MS, 40, 500);
	// Up to v0.1.40 the buffer never passed 100 ms whatever this was set to, so the old default of
	// 150 moves to the new one once. A value someone picked themselves stays.
	if(config_int("buffer_v", 0, 0, 9) < 1)
	{
		if(s->buffer_ms == 150)
			s->buffer_ms = AUDIO_BUFFER_DEFAULT_MS;
		config_set_int("buffer_ms", s->buffer_ms);
		config_set_int("buffer_v", 1);
	}
	// Starting at the smallest buffer meant crackling for the first seconds of every session until it
	// grew back. One step under what the last session needed lets it shrink again if the link got better,
	// and no more than AUDIO_START_MAX_MS, so one bad moment last time doesn't delay the sound from the start.
	int learned = config_int("audio_target", 0, AUDIO_TARGET_MIN_MS, AUDIO_ONLY_TARGET_MAX_MS);
	g.audio_target_ms = learned - AUDIO_TARGET_STEP_MS > AUDIO_TARGET_MIN_MS ? learned - AUDIO_TARGET_STEP_MS : AUDIO_TARGET_MIN_MS;
	if(g.audio_target_ms > AUDIO_START_MAX_MS)
		g.audio_target_ms = AUDIO_START_MAX_MS;
	s->loss_pct = config_int("loss_pct", 5, 1, 20);
	s->reconnect = config_int("reconnect", 1, 0, 1);
	s->gamepad = config_int("gamepad", 0, 0, 1);
	s->touch_swipe = config_int("touch_swipe", 0, 0, 1);
	s->pad_rumble = config_int("pad_rumble", 100, 0, 200);
	s->pad_dead = config_int("pad_dead", 5, 0, 30);
	s->pad_triggers = config_int("pad_triggers", 1, 0, 1);
	s->wifi_opt = config_int("wifi_opt", 1, 0, 1);
	// Once, with 1.3.21's presets. Sound only asks the PS5 for a picture nobody sees, and at 2 Mbps it took
	// four times the Wi-Fi time of the default for nothing. "Low latency" was off on the PC this is made
	// for since 2026-12-05, and Windows' Wi-Fi scans it stops cut the sound for 100 to 300 ms each.
	if(config_int("tune_v", 0, 0, 9) < 1)
	{
		CHIAKI_LOGI(&g.log, "Settings set to the recommended ones once: sound only %d to %d kbps, low latency %s",
				s->ao_kbps, s->ao_kbps > 500 ? 500 : s->ao_kbps, s->wifi_opt ? "stays on" : "on");
		if(s->ao_kbps > 500)
			s->ao_kbps = 500;
		s->wifi_opt = 1;
		config_set_int("ao_kbps", s->ao_kbps);
		config_set_int("wifi_opt", s->wifi_opt);
		config_set_int("tune_v", 1);
	}
	s->autostart_audio = config_int("autostart_audio", 1, 0, 1);
	s->win_start = win_start_get();
	s->tray = config_int("tray", 1, 0, 1);
	s->auto_wake = config_int("auto_wake", 1, 0, 1);
	s->hotkey_audio = hotkey_load("hotkey_audio", MAKEWORD(VK_F9, HOTKEYF_CONTROL | HOTKEYF_ALT));
	s->hotkey_video = hotkey_load("hotkey_video", MAKEWORD(VK_F10, HOTKEYF_CONTROL | HOTKEYF_ALT));
	s->hotkey_mute = hotkey_load("hotkey_mute", MAKEWORD(VK_F8, HOTKEYF_CONTROL | HOTKEYF_ALT));
	s->hotkey_mini = hotkey_load("hotkey_mini", MAKEWORD(VK_F11, HOTKEYF_CONTROL | HOTKEYF_ALT));
	char device_hex[sizeof(s->device) * 2 + 1];
	config_read(L"settings", "device_hex", device_hex, sizeof(device_hex));
	size_t device_len = strlen(device_hex) / 2;
	memset(s->device, 0, sizeof(s->device));
	if(!device_len || device_len >= sizeof(s->device) || !hex_decode(device_hex, (uint8_t *)s->device, device_len))
		config_read(L"settings", "device", s->device, sizeof(s->device));
}

static void config_save_settings(const Settings *s)
{
	config_set_int("res", s->res);
	config_set_int("fps", s->fps);
	config_set_int("kbps", s->kbps);
	config_set_int("h265", s->h265);
	config_set_int("hw", s->hw);
	config_set_int("framegen", s->framegen);
	config_set_int("framegen_last", s->framegen ? s->framegen : s->framegen_last);
	config_set_int("sharpen", s->sharpen);
	config_set_int("vivid", s->vivid);
	config_set_int("auto_quality", s->auto_quality);
	config_set_int("upscale", s->upscale);
	config_set_int("ao_kbps", s->ao_kbps);
	config_set_int("volume", s->volume);
	config_set_int("buffer_ms", s->buffer_ms);
	config_set_int("loss_pct", s->loss_pct);
	config_set_int("reconnect", s->reconnect);
	config_set_int("gamepad", s->gamepad);
	config_set_int("touch_swipe", s->touch_swipe);
	config_set_int("pad_rumble", s->pad_rumble);
	config_set_int("pad_dead", s->pad_dead);
	config_set_int("pad_triggers", s->pad_triggers);
	config_set_int("wifi_opt", s->wifi_opt);
	config_set_int("autostart_audio", s->autostart_audio);
	config_set_int("tray", s->tray);
	config_set_int("auto_wake", s->auto_wake);
	config_set_int("hotkey_audio", s->hotkey_audio);
	config_set_int("hotkey_video", s->hotkey_video);
	config_set_int("hotkey_mute", s->hotkey_mute);
	config_set_int("hotkey_mini", s->hotkey_mini);
	// Device names can hold any language, and an old INI file only stores its own code page
	char device_hex[sizeof(s->device) * 2 + 1];
	hex_encode((const uint8_t *)s->device, strlen(s->device), device_hex);
	device_hex[strlen(s->device) * 2] = 0;
	config_write(L"settings", "device_hex", device_hex);
}

// ---------- pairing ----------

static void get_text(int id, char *buf, int size)
{
	wchar_t w[1024];
	GetDlgItemTextW(g.hwnd, id, w, 1024);
	if(!WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, size, NULL, NULL))
		buf[0] = 0;
}

static volatile LONG finding;

// Wi-Fi drops single broadcasts, and the console can take seconds to answer, so keep asking for a while.
static DWORD WINAPI find_ps5_thread(void *arg)
{
	(void)arg;
	char typed[64], ip[64] = "";
	bool standby = false;
	get_text(ID_HOST, typed, sizeof(typed));
	set_status(L"PS5 aranıyor...");
	bool found = false;
	if(typed[0] && ps5_port_open(typed, 1500))
	{
		found = true;
		snprintf(ip, sizeof(ip), "%s", typed);
	}
	else
		found = ps5_search(typed, 50, SWEEP_FAST_PER_ROUND, ip, sizeof(ip), &standby, NULL, 0);
	if(found)
	{
		SetDlgItemTextA(g.hwnd, ID_HOST, ip);
		set_status(standby ? L"PS5 bulundu ama uyku modunda, PS5'i aç" : L"PS5 bulundu");
	}
	else
		set_status(L"PS5 bulunamadı. PS5 açık mı, aynı ağda mı?");
	CHIAKI_LOGI(&g.log, "PS5 search: %s", found ? "found" : "not found");
	finding = 0;
	PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
	return 0;
}

// Needs the console's rest mode to allow turning on over the network.
static bool ps5_wake_send(void)
{
	char key[CHIAKI_SESSION_AUTH_SIZE + 1], host[256];
	memcpy(key, g.regist_key, CHIAKI_SESSION_AUTH_SIZE);
	key[CHIAKI_SESSION_AUTH_SIZE] = 0;
	host_get(host, sizeof(host));
	ChiakiErrorCode err = chiaki_discovery_wakeup(&g.log, NULL, host, strtoull(key, NULL, 16), true);
	CHIAKI_LOGI(&g.log, "PS5 wake-up sent: %s", chiaki_error_string(err));
	return err == CHIAKI_ERR_SUCCESS;
}

static DWORD WINAPI ps5_wake_thread(void *arg)
{
	(void)arg;
	set_status(ps5_wake_send() ? L"Uyandırma sinyali gönderildi, PS5 açılıyor olabilir" : L"Uyandırma sinyali gönderilemedi");
	return 0;
}

static void find_ps5(void)
{
	if(InterlockedExchange(&finding, 1))
		return;
	CloseHandle(CreateThread(NULL, 0, find_ps5_thread, NULL, 0, NULL));
}

typedef struct {
	char data[65536];
	size_t size;
} HttpBody;

static size_t http_write(char *ptr, size_t size, size_t nmemb, void *user)
{
	HttpBody *body = user;
	size_t n = size * nmemb;
	if(body->size + n >= sizeof(body->data))
		return 0;
	memcpy(body->data + body->size, ptr, n);
	body->size += n;
	body->data[body->size] = 0;
	return n;
}

static bool psn_request(const char *url, const char *post, HttpBody *body)
{
	CURL *curl = curl_easy_init();
	if(!curl)
		return false;
	body->size = 0;
	body->data[0] = 0;
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_USERPWD, PSN_CLIENT_ID ":" PSN_CLIENT_SECRET);
	curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, http_write);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, body);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
	if(post)
		curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post);
	CURLcode res = curl_easy_perform(curl);
	long status = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
	curl_easy_cleanup(curl);
	// Failure bodies carry only Sony's error text; success bodies hold tokens and are never logged
	if(res != CURLE_OK)
		CHIAKI_LOGE(&g.log, "PSN %s failed: %s", post ? "token request" : "account request", curl_easy_strerror(res));
	else if(status != 200)
		CHIAKI_LOGE(&g.log, "PSN %s failed: HTTP %ld: %.300s", post ? "token request" : "account request", status, body->data);
	return res == CURLE_OK && status == 200;
}

static bool json_get(const char *json, const char *key, char *out, size_t size)
{
	struct json_object *root = json_tokener_parse(json);
	struct json_object *value;
	bool ok = root && json_object_object_get_ex(root, key, &value);
	if(ok)
		snprintf(out, size, "%s", json_object_get_string(value));
	json_object_put(root);
	return ok;
}

// Turns the address Sony redirects to after login into the account ID. The token is used once and never stored.
static bool account_id_from_url(const char *url, char *out, size_t out_size)
{
	const char *code = strstr(url, "code=");
	if(!code)
		return false;
	code += 5;
	size_t code_len = strcspn(code, "&#\"\\ ");
	static HttpBody body;
	char request[2048], token[1024], user_id[64];
	snprintf(request, sizeof(request), "grant_type=authorization_code&code=%.*s&scope=%s&redirect_uri=" PSN_REDIRECT_URL "&", (int)code_len, code, PSN_SCOPE);
	if(!psn_request(PSN_TOKEN_URL, request, &body) || !json_get(body.data, "access_token", token, sizeof(token)))
		return false;
	snprintf(request, sizeof(request), PSN_TOKEN_URL "/%s", token);
	if(!psn_request(request, NULL, &body) || !json_get(body.data, "user_id", user_id, sizeof(user_id)))
		return false;
	uint64_t id = strtoull(user_id, NULL, 10);
	if(!id)
		return false;
	return chiaki_base64_encode((const uint8_t *)&id, sizeof(id), out, out_size) == CHIAKI_ERR_SUCCESS;
}

static int version_number(const char *v)
{
	int a = 0, b = 0, c = 0;
	if(*v == 'v')
		v++;
	sscanf(v, "%d.%d.%d", &a, &b, &c);
	return a * 1000000 + b * 1000 + c;
}

// ---------- update ----------

// The file list of a release, and which of its files the update takes.
static void update_asset_find(const char *json, const char *tag)
{
	const char *prefix = UPDATE_DOWNLOAD_PREFIX;
#ifdef PSSTREAM_TEST
	static char test_prefix[256];
	if(GetEnvironmentVariableA("PSSTREAM_TEST_UPDATE_PREFIX", test_prefix, sizeof(test_prefix)))
		prefix = test_prefix;
#endif
	char wanted[96];
	snprintf(wanted, sizeof(wanted), "PS-Stream-%s-windows-x64.zip", tag);
	struct json_object *root = json_tokener_parse(json), *assets;
	if(root && json_object_object_get_ex(root, "assets", &assets) && json_object_is_type(assets, json_type_array))
	{
		for(size_t i = 0; i < json_object_array_length(assets); i++)
		{
			struct json_object *asset = json_object_array_get_idx(assets, i), *name, *url, *digest;
			if(!json_object_object_get_ex(asset, "name", &name) || !json_object_object_get_ex(asset, "browser_download_url", &url)
				|| !json_object_object_get_ex(asset, "digest", &digest) || strcmp(json_object_get_string(name), wanted) != 0)
				continue;
			const char *url_text = json_object_get_string(url), *digest_text = json_object_get_string(digest);
			if(digest_text && strncmp(url_text, prefix, strlen(prefix)) == 0 && strncmp(digest_text, "sha256:", 7) == 0 && strlen(digest_text) == 71)
			{
				snprintf(g.update_url, sizeof(g.update_url), "%s", url_text);
				snprintf(g.update_digest, sizeof(g.update_digest), "%s", digest_text + 7);
			}
		}
	}
	json_object_put(root);
}

// Held while a version swaps its files for the next. Starting the app right then used to make that
// copy the one that ran: it deleted the files kept for going back, the updater saw its own copy quit
// and went back, and the launcher and license files were gone. The launcher checks it too.
#ifdef PSSTREAM_TEST
#define UPDATE_MUTEX L"PSStreamTestUpdating"
#else
#define UPDATE_MUTEX L"PSStreamUpdating"
#endif
#define UPDATE_SWAP_WAIT_MS 180000
#define UPDATE_SINGLE_WAIT_MS 10000

// Whether an update is still swapping files after waiting this long for it
static bool update_running(DWORD wait_ms)
{
	HANDLE updating = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, UPDATE_MUTEX);
	if(!updating)
		return false;
	bool busy = WaitForSingleObject(updating, wait_ms) == WAIT_TIMEOUT;
	if(!busy)
		ReleaseMutex(updating);
	CloseHandle(updating);
	return busy;
}

// The folder holding the launcher and dist, or false when the app wasn't installed from the zip.
// A missing launcher doesn't count against it: updates stopped for good when it was, and it is the
// update that puts it back.
static bool update_install_root(wchar_t *root)
{
	GetModuleFileNameW(NULL, root, MAX_PATH);
	wchar_t *slash = wcsrchr(root, L'\\');
	if(!slash || _wcsicmp(slash + 1, L"PS Stream.exe") != 0)
		return false;
	*slash = 0;
	wchar_t sdl[MAX_PATH + 16];
	swprintf(sdl, MAX_PATH + 16, L"%ls\\SDL2.dll", root);
	if(GetFileAttributesW(sdl) == INVALID_FILE_ATTRIBUTES)
		return false;
	slash = wcsrchr(root, L'\\');
	if(!slash || _wcsicmp(slash + 1, L"dist") != 0)
		return false;
	*slash = 0;
	return true;
}

static bool update_available_here(void)
{
	wchar_t root[MAX_PATH];
	return g.update_url[0] && !g.update_failed && update_install_root(root);
}

static void update_temp_dir(wchar_t *dir)
{
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	swprintf(dir, MAX_PATH, L"%lsPSStreamUpdate", temp);
}

static void dir_delete(const wchar_t *dir)
{
	wchar_t pattern[MAX_PATH + 8], path[MAX_PATH + 300];
	swprintf(pattern, MAX_PATH + 8, L"%ls\\*", dir);
	WIN32_FIND_DATAW found;
	HANDLE find = FindFirstFileW(pattern, &found);
	if(find == INVALID_HANDLE_VALUE)
		return;
	do
	{
		if(wcscmp(found.cFileName, L".") == 0 || wcscmp(found.cFileName, L"..") == 0)
			continue;
		swprintf(path, MAX_PATH + 300, L"%ls\\%ls", dir, found.cFileName);
		if((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
			dir_delete(path);
		else
			DeleteFileW(path);
	} while(FindNextFileW(find, &found));
	FindClose(find);
	RemoveDirectoryW(dir);
}

static bool file_sha256(const wchar_t *path, char *hex)
{
	FILE *f = _wfopen(path, L"rb");
	if(!f)
		return false;
	BCRYPT_ALG_HANDLE alg = NULL;
	BCRYPT_HASH_HANDLE hash = NULL;
	uint8_t digest[32];
	bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0))
		&& BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0));
	static uint8_t chunk[65536];
	size_t n;
	while(ok && (n = fread(chunk, 1, sizeof(chunk), f)) > 0)
		ok = BCRYPT_SUCCESS(BCryptHashData(hash, chunk, (ULONG)n, 0));
	ok = ok && BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, sizeof(digest), 0));
	if(hash)
		BCryptDestroyHash(hash);
	if(alg)
		BCryptCloseAlgorithmProvider(alg, 0);
	fclose(f);
	if(ok)
	{
		hex_encode(digest, sizeof(digest), hex);
		hex[64] = 0;
	}
	return ok;
}

static int update_progress_cb(void *user, curl_off_t total, curl_off_t now, curl_off_t ul_total, curl_off_t ul_now)
{
	(void)ul_total;
	(void)ul_now;
	int *last = user;
	int percent = total > 0 ? (int)(now * 100 / total) : 0;
	g.update_percent = percent;
	if(percent != *last)
	{
		*last = percent;
		wchar_t text[128];
		swprintf(text, 128, tr(L"Güncelleme indiriliyor... %%%d"), percent);
		set_status(text);
	}
	return g.quit != 0;
}

static void update_fail(const wchar_t *text, const char *why)
{
	if(g.quit)
		CHIAKI_LOGI(&g.log, "Update left for the next start, as the app is closing");
	else
		CHIAKI_LOGE(&g.log, "Update failed: %s", why);
	wchar_t dir[MAX_PATH];
	update_temp_dir(dir);
	dir_delete(dir);
	g.update_failed = 1;
	g.update_busy = 0;
	// Closing the app while it downloads is no failure: three of those stopped it from updating itself for good
	if(!g.quit)
		config_set_int("update_fails", config_int("update_fails", 0, 0, 100) + 1);
	set_status(text);
}

static void update_begin(void);

static void update_auto(void)
{
	if(!g.update_ready || g.update_busy || g.fix_running || !update_available_here())
		return;
	// The limit on failed tries is for the version that failed. After v0.1.39 couldn't start, v0.1.40
	// had to be installed by hand, because the count stood in the way of every version after it.
	static char checked_tag[32];
	if(strcmp(checked_tag, g.update_tag) != 0)
	{
		snprintf(checked_tag, sizeof(checked_tag), "%s", g.update_tag);
		char tried[32] = "";
		config_read(L"settings", "update_tried", tried, sizeof(tried));
		if(strcmp(tried, g.update_tag) != 0 && config_int("update_fails", 0, 0, 100))
		{
			CHIAKI_LOGI(&g.log, "%s didn't install before, %s gets its own tries", tried[0] ? tried : "An update", g.update_tag);
			config_set_int("update_fails", 0);
		}
	}
	if(config_int("update_fails", 0, 0, 100) >= UPDATE_AUTO_MAX_FAILS)
		return;
	// Just updated and still not the newest means the release itself is wrong. Installing it again
	// would loop, so this counts as a failed try instead.
	static bool counted;
	if(g.relaunched)
	{
		if(!counted)
			config_set_int("update_fails", config_int("update_fails", 0, 0, 100) + 1);
		counted = true;
		return;
	}
	if((g.want_audio || g.want_video) && GetTickCount() - g.started_at > UPDATE_AUTO_GRACE_MS)
		return;
	CHIAKI_LOGI(&g.log, "Installing %s by itself", g.update_tag);
	update_begin();
	set_status(L"Yeni sürüm yükleniyor. Uygulama birazdan kendiliğinden yeniden açılacak");
}

static DWORD WINAPI update_download_main(void *arg)
{
	(void)arg;
	wchar_t dir[MAX_PATH], zip[MAX_PATH + 16], command[MAX_PATH * 3], tar[MAX_PATH], staged[MAX_PATH + 48];
	update_temp_dir(dir);
	dir_delete(dir);
	CreateDirectoryW(dir, NULL);
	swprintf(zip, MAX_PATH + 16, L"%ls\\update.zip", dir);
	FILE *f = _wfopen(zip, L"wb");
	CURL *curl = f ? curl_easy_init() : NULL;
	if(!curl)
	{
		if(f)
			fclose(f);
		update_fail(L"Güncelleme indirilemedi. Yeni sürümü sayfasından indirebilirsin", "couldn't create the temp file");
		return 0;
	}
	int last_percent = -1;
	curl_easy_setopt(curl, CURLOPT_URL, g.update_url);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "PS-Stream/" APP_VERSION);
	curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, f);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, update_progress_cb);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &last_percent);
#ifndef PSSTREAM_TEST
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#endif
	CURLcode res = curl_easy_perform(curl);
	curl_easy_cleanup(curl);
	bool written = fclose(f) == 0;
	if(res != CURLE_OK || !written)
	{
		CHIAKI_LOGE(&g.log, "Update download: %s", curl_easy_strerror(res));
		update_fail(L"Güncelleme indirilemedi. Yeni sürümü sayfasından indirebilirsin", "download");
		return 0;
	}

	set_status(L"Güncelleme hazırlanıyor...");
	char hex[65];
	if(!file_sha256(zip, hex) || _stricmp(hex, g.update_digest) != 0)
	{
		update_fail(L"Güncelleme dosyası doğrulanamadı. Yeni sürümü sayfasından indirebilirsin", "checksum mismatch");
		return 0;
	}

	GetSystemDirectoryW(tar, MAX_PATH);
	wcsncat(tar, L"\\tar.exe", MAX_PATH - wcslen(tar) - 1);
	swprintf(command, MAX_PATH * 3, L"\"%ls\" -xf \"%ls\" -C \"%ls\"", tar, zip, dir);
	STARTUPINFOW si = { 0 };
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi;
	DWORD code = 1;
	if(CreateProcessW(tar, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
	{
		WaitForSingleObject(pi.hProcess, 120000);
		GetExitCodeProcess(pi.hProcess, &code);
		CloseHandle(pi.hProcess);
		CloseHandle(pi.hThread);
	}
	swprintf(staged, MAX_PATH + 48, L"%ls\\PS Stream\\dist\\PS Stream.exe", dir);
	if(code != 0 || GetFileAttributesW(staged) == INVALID_FILE_ATTRIBUTES)
	{
		update_fail(L"Güncelleme dosyası doğrulanamadı. Yeni sürümü sayfasından indirebilirsin", "unpacking");
		return 0;
	}
	CHIAKI_LOGI(&g.log, "Update %s ready, restarting", g.update_tag);
	// The rest happens after a normal exit, so the PS5 is told we left and settings are saved
	g.update_restart = 1;
	PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
	return 0;
}

static void update_begin(void)
{
	if(InterlockedExchange(&g.update_busy, 1))
		return;
	g.update_percent = 0;
	config_write(L"settings", "update_tried", g.update_tag);
	set_status(L"Güncelleme indiriliyor...");
	CloseHandle(CreateThread(NULL, 0, update_download_main, NULL, 0, NULL));
}

#define UPDATE_MAX_FILES 512
#define UPDATE_OLD_SUFFIX L".ps-old"

typedef struct { wchar_t target[MAX_PATH]; bool had_old, placed; } UpdateMove;
static UpdateMove update_moves[UPDATE_MAX_FILES];
static int update_move_count;

// OneDrive and antivirus programs hold new files open for a moment
static bool move_retry(const wchar_t *from, const wchar_t *to, DWORD flags)
{
	for(int i = 0; i < 20; i++)
	{
		if(MoveFileExW(from, to, flags))
			return true;
		Sleep(250);
	}
	return false;
}

static bool files_same(const wchar_t *a, const wchar_t *b)
{
	HANDLE fa = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
	HANDLE fb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
	LARGE_INTEGER sa, sb;
	bool same = fa != INVALID_HANDLE_VALUE && fb != INVALID_HANDLE_VALUE
		&& GetFileSizeEx(fa, &sa) && GetFileSizeEx(fb, &sb) && sa.QuadPart == sb.QuadPart;
	static char ba[1 << 16], bb[1 << 16];
	while(same)
	{
		DWORD ra = 0, rb = 0;
		if(!ReadFile(fa, ba, sizeof(ba), &ra, NULL) || !ReadFile(fb, bb, sizeof(bb), &rb, NULL) || ra != rb || memcmp(ba, bb, ra))
			same = false;
		else if(!ra)
			break;
	}
	if(fa != INVALID_HANDLE_VALUE)
		CloseHandle(fa);
	if(fb != INVALID_HANDLE_VALUE)
		CloseHandle(fb);
	return same;
}

// Only files that changed are swapped. Renaming every file of the app and deleting the old ones looked like
// ransomware to Windows Defender, which removed PS Stream.exe during the 1.3.10 update on 2026-11-24.
static bool update_swap_folder(const wchar_t *from, const wchar_t *to)
{
	wchar_t pattern[MAX_PATH + 8], src[MAX_PATH + 300], old[MAX_PATH + 16];
	swprintf(pattern, MAX_PATH + 8, L"%ls\\*", from);
	WIN32_FIND_DATAW found;
	HANDLE find = FindFirstFileW(pattern, &found);
	if(find == INVALID_HANDLE_VALUE)
		return false;
	bool ok = true;
	do
	{
		if(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		if(update_move_count >= UPDATE_MAX_FILES)
		{
			ok = false;
			break;
		}
		UpdateMove *m = &update_moves[update_move_count];
		swprintf(src, MAX_PATH + 300, L"%ls\\%ls", from, found.cFileName);
		if(swprintf(m->target, MAX_PATH, L"%ls\\%ls", to, found.cFileName) < 0)
		{
			ok = false;
			break;
		}
		if(files_same(src, m->target))
			continue;
		swprintf(old, MAX_PATH + 16, L"%ls" UPDATE_OLD_SUFFIX, m->target);
		m->had_old = false;
		m->placed = false;
		update_move_count++;
		if(GetFileAttributesW(m->target) != INVALID_FILE_ATTRIBUTES)
		{
			// A running program's files can't be overwritten, but they can be renamed
			if(!move_retry(m->target, old, MOVEFILE_REPLACE_EXISTING))
			{
				ok = false;
				break;
			}
			m->had_old = true;
		}
		if(!move_retry(src, m->target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
		{
			ok = false;
			break;
		}
		m->placed = true;
	} while(FindNextFileW(find, &found));
	FindClose(find);
	return ok;
}

static void update_roll_back(void)
{
	wchar_t old[MAX_PATH + 16];
	for(int i = update_move_count - 1; i >= 0; i--)
	{
		UpdateMove *m = &update_moves[i];
		swprintf(old, MAX_PATH + 16, L"%ls" UPDATE_OLD_SUFFIX, m->target);
		// Replaced, never deleted first: with the old file gone, the new one is better than none
		if(m->had_old)
		{
			if(GetFileAttributesW(old) != INVALID_FILE_ATTRIBUTES)
				move_retry(old, m->target, MOVEFILE_REPLACE_EXISTING);
		}
		else if(m->placed)
			DeleteFileW(m->target);
	}
}

static bool update_launch(const wchar_t *exe, const wchar_t *arg, PROCESS_INFORMATION *pi)
{
	wchar_t command[MAX_PATH + 64];
	swprintf(command, MAX_PATH + 64, L"\"%ls\" %ls", exe, arg);
	STARTUPINFOW si = { 0 };
	si.cb = sizeof(si);
	return CreateProcessW(exe, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, pi);
}

// Last thing the old version does. The new one has to reach its window, or the old files go back.
static void update_finish(void)
{
	wchar_t root[MAX_PATH], exe[MAX_PATH + 48], dir[MAX_PATH], staged[MAX_PATH + 32], staged_dist[MAX_PATH + 32], dist[MAX_PATH + 16];
	if(!update_install_root(root))
		return;
	swprintf(exe, MAX_PATH + 48, L"%ls\\dist\\PS Stream.exe", root);
	swprintf(dist, MAX_PATH + 16, L"%ls\\dist", root);
	update_temp_dir(dir);
	swprintf(staged, MAX_PATH + 32, L"%ls\\PS Stream", dir);
	swprintf(staged_dist, MAX_PATH + 32, L"%ls\\PS Stream\\dist", dir);

	// Taken before the single instance is let go, so there's no moment another copy could start in
	HANDLE updating = CreateMutexW(NULL, TRUE, UPDATE_MUTEX);
	if(g.single_instance)
		CloseHandle(g.single_instance);
	HANDLE ready = CreateEventW(NULL, TRUE, FALSE, L"PSStreamUpdated");
	// The new version takes over the log file
	log_close();

	PROCESS_INFORMATION pi;
	bool ok = update_swap_folder(staged, root) && update_swap_folder(staged_dist, dist) && update_launch(exe, L"--updated", &pi);
	if(ok)
	{
		HANDLE waits[2] = { ready, pi.hProcess };
		ok = WaitForMultipleObjects(2, waits, FALSE, 60000) == WAIT_OBJECT_0;
		if(!ok)
		{
			TerminateProcess(pi.hProcess, 1);
			WaitForSingleObject(pi.hProcess, 5000);
		}
		CloseHandle(pi.hProcess);
		CloseHandle(pi.hThread);
	}
	if(!ok)
	{
		update_roll_back();
		if(update_launch(exe, L"--update-failed", &pi))
		{
			CloseHandle(pi.hProcess);
			CloseHandle(pi.hThread);
		}
	}
	if(updating)
	{
		ReleaseMutex(updating);
		CloseHandle(updating);
	}
}

// Clears what the previous version left behind. It may still be closing, so this tries for a while.
static DWORD WINAPI update_cleanup_main(void *arg)
{
	(void)arg;
	wchar_t root[MAX_PATH], dir[MAX_PATH];
	bool installed = update_install_root(root);
	// What's kept for going back is only waste once the update that put it there has finished
	if(update_running(UPDATE_SWAP_WAIT_MS))
		return 0;
	for(int attempt = 0; attempt < 6 && !g.quit; attempt++)
	{
		if(attempt)
			Sleep(2000);
		bool left = false;
		for(int folder = 0; folder < 2 && installed; folder++)
		{
			wchar_t base[MAX_PATH + 16], pattern[MAX_PATH + 32], path[MAX_PATH + 300];
			swprintf(base, MAX_PATH + 16, folder ? L"%ls\\dist" : L"%ls", root);
			swprintf(pattern, MAX_PATH + 32, L"%ls\\*" UPDATE_OLD_SUFFIX, base);
			WIN32_FIND_DATAW found;
			HANDLE find = FindFirstFileW(pattern, &found);
			if(find == INVALID_HANDLE_VALUE)
				continue;
			do
			{
				swprintf(path, MAX_PATH + 300, L"%ls\\%ls", base, found.cFileName);
				if(!DeleteFileW(path))
					left = true;
			} while(FindNextFileW(find, &found));
			FindClose(find);
		}
		if(!left)
			break;
	}
	// An update in progress uses this folder, but one can't have started this early
	if(!g.update_busy)
	{
		update_temp_dir(dir);
		dir_delete(dir);
	}
	return 0;
}

// Only asks GitHub for the latest version number. Nothing about the user is sent, nothing is downloaded.
static DWORD WINAPI update_check_main(void *arg)
{
	(void)arg;
	const char *current = APP_VERSION;
#ifdef PSSTREAM_TEST
	static char test_version[16];
	if(GetEnvironmentVariableA("PSSTREAM_TEST_VERSION", test_version, sizeof(test_version)))
		current = test_version;
#endif
	static HttpBody body;
	CURL *curl = curl_easy_init();
	if(!curl)
		return 0;
	const char *api_url = UPDATE_API_URL;
#ifdef PSSTREAM_TEST
	static char test_api[256];
	if(GetEnvironmentVariableA("PSSTREAM_TEST_UPDATE_API", test_api, sizeof(test_api)))
		api_url = test_api;
#endif
	curl_easy_setopt(curl, CURLOPT_URL, api_url);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "PS-Stream/" APP_VERSION);
	curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, http_write);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
	// Right after Windows starts, the network often isn't ready yet, and the next check is hours away
	CURLcode res;
	for(int attempt = 1;; attempt++)
	{
		body.size = 0;
		body.data[0] = 0;
		res = curl_easy_perform(curl);
		if(res == CURLE_OK || attempt == UPDATE_TRIES || g.quit)
			break;
		CHIAKI_LOGI(&g.log, "Update check failed (%s), trying again", curl_easy_strerror(res));
		Sleep(UPDATE_RETRY_MS * attempt);
	}
	curl_easy_cleanup(curl);
	char tag[32] = "";
	if(res == CURLE_OK && json_get(body.data, "tag_name", tag, sizeof(tag)) && version_number(tag) > version_number(current))
	{
		update_asset_find(body.data, tag);
		snprintf(g.update_tag, sizeof(g.update_tag), "%s", tag);
		g.update_ready = 1;
		if(!update_available_here())
			CHIAKI_LOGW(&g.log, "%s can't install itself here: %s", tag, g.update_url[0] ? "not a folder from the zip" : "the release has no file to install");
		PostMessageW(g.hwnd, WM_APP_STATUS, 0, 0);
	}
	CHIAKI_LOGI(&g.log, "Update check: current %s, latest %s (%s)", current, tag[0] ? tag : "unknown", curl_easy_strerror(res));
	return 0;
}

static char login_account_id[64];

// A brand-new browser profile leaves Sony's page blank, so sign-in happens in the user's own browser.
// The address Sony redirects to is read from the browser's address bar, or from the clipboard if
// the user copies it. Nothing else read here is kept, and this only runs while waiting for sign-in.
#define REDIRECT_MARK L"remoteplay/redirect?code="

static const CLSID clsid_uia = { 0xff48dba4, 0x60ef, 0x4201, { 0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e } };
static const IID iid_uia = { 0x30cbe57d, 0xd9d0, 0x452a, { 0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee } };
enum { UIA_EDIT_TYPE = 50004, UIA_CONTROL_TYPE_PROP = 30003, UIA_VALUE_PROP = 30045 };

typedef struct {
	IUIAutomation *uia;
	IUIAutomationCondition *edit;
	wchar_t found[1024];
} AddressScan;

static bool is_browser_window(HWND h)
{
	if(!IsWindowVisible(h))
		return false;
	wchar_t cls[64];
	GetClassNameW(h, cls, 64);
	if(wcscmp(cls, L"Chrome_WidgetWin_1") != 0 && wcscmp(cls, L"MozillaWindowClass") != 0)
		return false;
	// Discord and other Electron apps share Chrome's window class
	DWORD pid = 0;
	GetWindowThreadProcessId(h, &pid);
	HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if(!process)
		return false;
	wchar_t path[MAX_PATH];
	DWORD size = MAX_PATH;
	bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
	CloseHandle(process);
	if(!ok)
		return false;
	const wchar_t *name = wcsrchr(path, L'\\');
	name = name ? name + 1 : path;
	static const wchar_t *const browsers[] = { L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe", L"opera.exe", L"vivaldi.exe" };
	for(size_t i = 0; i < sizeof(browsers) / sizeof(browsers[0]); i++)
		if(_wcsicmp(name, browsers[i]) == 0)
			return true;
	return false;
}

static BOOL CALLBACK address_scan_window(HWND h, LPARAM param)
{
	AddressScan *scan = (AddressScan *)param;
	if(!is_browser_window(h))
		return TRUE;
	IUIAutomationElement *root = NULL, *edit = NULL;
	if(IUIAutomation_ElementFromHandle(scan->uia, h, &root) == S_OK && root)
	{
		if(IUIAutomationElement_FindFirst(root, TreeScope_Descendants, scan->edit, &edit) == S_OK && edit)
		{
			VARIANT value;
			VariantInit(&value);
			if(IUIAutomationElement_GetCurrentPropertyValue(edit, UIA_VALUE_PROP, &value) == S_OK && value.vt == VT_BSTR && value.bstrVal
				&& wcsstr(value.bstrVal, REDIRECT_MARK))
				wcsncpy(scan->found, wcsstr(value.bstrVal, REDIRECT_MARK), 1023);
			VariantClear(&value);
			IUIAutomationElement_Release(edit);
		}
		IUIAutomationElement_Release(root);
	}
	return scan->found[0] ? FALSE : TRUE;
}

static void clipboard_redirect(wchar_t *out, size_t size)
{
	out[0] = 0;
	if(!OpenClipboard(NULL))
		return;
	HANDLE data = GetClipboardData(CF_UNICODETEXT);
	const wchar_t *text = data ? GlobalLock(data) : NULL;
	if(text)
	{
		const wchar_t *mark = wcsstr(text, REDIRECT_MARK);
		if(mark)
		{
			wcsncpy(out, mark, size - 1);
			out[size - 1] = 0;
		}
		GlobalUnlock(data);
	}
	CloseClipboard();
}

static volatile LONG login_cancel;

static DWORD WINAPI login_main(void *arg)
{
	(void)arg;
	const wchar_t *login_url = PSN_LOGIN_URL;
	bool test_mode = false;
#ifdef PSSTREAM_TEST
	static wchar_t test_url[512];
	if(GetEnvironmentVariableW(L"PSSTREAM_TEST_LOGIN_URL", test_url, 512))
	{
		login_url = test_url;
		test_mode = true;
	}
#endif
	CoInitializeEx(NULL, COINIT_MULTITHREADED);
	AddressScan scan = { 0 };
	if(CoCreateInstance(&clsid_uia, NULL, CLSCTX_INPROC_SERVER, &iid_uia, (void **)&scan.uia) == S_OK)
	{
		VARIANT type;
		VariantInit(&type);
		type.vt = VT_I4;
		type.lVal = UIA_EDIT_TYPE;
		IUIAutomation_CreatePropertyCondition(scan.uia, UIA_CONTROL_TYPE_PROP, type, &scan.edit);
	}
	else
		CHIAKI_LOGW(&g.log, "Address bar reading unavailable, waiting for the clipboard");

	// Anything already showing a redirect is an old, used code
	wchar_t stale_address[1024] = L"", stale_clip[1024];
	if(scan.edit)
	{
		EnumWindows(address_scan_window, (LPARAM)&scan);
		wcscpy(stale_address, scan.found);
	}
	clipboard_redirect(stale_clip, 1024);

	ShellExecuteW(NULL, L"open", login_url, NULL, NULL, SW_SHOWNORMAL);

	wchar_t redirect[1024] = L"";
	const char *source = "";
	DWORD start = GetTickCount();
	login_cancel = 0;
	while(!g.quit && !login_cancel && !redirect[0] && GetTickCount() - start < LOGIN_TIMEOUT_MS)
	{
		Sleep(700);
		wchar_t clip[1024];
		clipboard_redirect(clip, 1024);
		if(clip[0] && wcscmp(clip, stale_clip) != 0)
		{
			wcscpy(redirect, clip);
			source = "clipboard";
			break;
		}
		if(scan.edit)
		{
			scan.found[0] = 0;
			EnumWindows(address_scan_window, (LPARAM)&scan);
			if(scan.found[0] && wcscmp(scan.found, stale_address) != 0)
			{
				wcscpy(redirect, scan.found);
				source = "address bar";
			}
		}
	}
	if(scan.edit)
		IUIAutomationCondition_Release(scan.edit);
	if(scan.uia)
		IUIAutomation_Release(scan.uia);
	CoUninitialize();

	if(!redirect[0])
	{
		PostMessageW(g.hwnd, WM_APP_LOGIN, 3, 0);
		return 0;
	}
	CHIAKI_LOGI(&g.log, "Sign-in detected from the %s", source);
	char redirect_utf8[2048];
	WideCharToMultiByte(CP_UTF8, 0, redirect, -1, redirect_utf8, sizeof(redirect_utf8), NULL, NULL);
	if(test_mode)
	{
		snprintf(login_account_id, sizeof(login_account_id), "TEST");
		PostMessageW(g.hwnd, WM_APP_LOGIN, 1, 0);
		return 0;
	}
	bool ok = account_id_from_url(redirect_utf8, login_account_id, sizeof(login_account_id));
	PostMessageW(g.hwnd, WM_APP_LOGIN, ok ? 1 : 0, 0);
	return 0;
}

static char pasted_redirect[1024];

// For a redirect address pasted from the user's own browser.
static DWORD WINAPI redirect_exchange_main(void *arg)
{
	(void)arg;
	bool ok = account_id_from_url(pasted_redirect, login_account_id, sizeof(login_account_id));
	PostMessageW(g.hwnd, WM_APP_LOGIN, ok ? 1 : 0, 0);
	return 0;
}

static void regist_cb(ChiakiRegistEvent *event, void *user)
{
	(void)user;
	g.regist_ok = event->type == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS;
	if(g.regist_ok)
		g.registered = *event->registered_host;
	PostMessageW(g.hwnd, WM_APP_PAIRED, 0, 0);
}

static void pair_start(void)
{
	char account[1024], pin[32], host[256];
	get_text(ID_HOST, host, sizeof(host));
	get_text(ID_ACCOUNT, account, sizeof(account));
	get_text(ID_PIN, pin, sizeof(pin));
	if(!host[0])
	{
		set_status(L"PS5 IP adresini gir veya Bul'a bas");
		return;
	}
	host_set(host);
	if(strstr(account, "code="))
	{
		set_status(L"Hesap bilgisi alınıyor...");
		return;
	}

	if(!account[0])
	{
		set_status(L"Önce PSN ile giriş yap");
		return;
	}

	ChiakiRegistInfo info;
	memset(&info, 0, sizeof(info));
	size_t id_size = sizeof(info.psn_account_id);
	if(chiaki_base64_decode(account, strlen(account), info.psn_account_id, &id_size) != CHIAKI_ERR_SUCCESS || id_size != sizeof(info.psn_account_id))
	{
		set_status(L"Hesap ID geçersiz");
		return;
	}
	if(strlen(pin) != 8)
	{
		set_status(L"PS5'teki 8 haneli kodu gir");
		return;
	}
	info.target = CHIAKI_TARGET_PS5_1;
	info.host = g.host;
	info.pin = (uint32_t)strtoul(pin, NULL, 10);
	g.regist_rejected = 0;
	if(chiaki_regist_start(&g.regist, &g.log, &info, regist_cb, NULL) != CHIAKI_ERR_SUCCESS)
	{
		set_status(L"Eşleştirme başlatılamadı");
		return;
	}
	g.pairing = true;
	set_status(L"Eşleştiriliyor...");
}

static void show_page(int page);

static void pair_finished(void)
{
	chiaki_regist_fini(&g.regist);
	g.pairing = false;
	if(!g.regist_ok)
	{
		if(g.regist_rejected)
		{
			g.regist_tries = 0;
			set_status(L"PS5 bu kodu kabul etmedi. PS5'teki Cihazı Bağla ekranından yeni kod alıp yaz");
			SetDlgItemTextW(g.hwnd, ID_PIN, L"");
			return;
		}
		// Pairing starts with one network message and no second try, so one lost packet ends it.
		// The code is still good, and typing it again wouldn't help.
		if(++g.regist_tries < REGIST_TRIES)
		{
			CHIAKI_LOGI(&g.log, "Pairing attempt %d got no answer, trying again", g.regist_tries);
			g.pairing = true;
			set_status(L"PS5'e ulaşılmaya çalışılıyor...");
			SetTimer(g.hwnd, TIMER_REGIST_RETRY, REGIST_RETRY_MS, NULL);
			return;
		}
		g.regist_tries = 0;
		set_status(L"PS5'e ulaşılamadı. PS5 açık mı, IP doğru mu? Kod duruyor, Eşleştir'e basabilirsin");
		return;
	}
	g.regist_tries = 0;
	memcpy(g.regist_key, g.registered.rp_regist_key, sizeof(g.regist_key));
	memcpy(g.morning, g.registered.rp_key, sizeof(g.morning));
	g.paired = true;
	char hex[64];
	config_set("host", g.host);
	const uint8_t *mac = g.registered.server_mac;
	snprintf(g.host_id, sizeof(g.host_id), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
	config_set("host_id", g.host_id);
	hex_encode((const uint8_t *)g.regist_key, sizeof(g.regist_key), hex);
	config_set("regist_key", hex);
	hex_encode(g.morning, sizeof(g.morning), hex);
	config_set("morning", hex);
	SetDlgItemTextW(g.hwnd, ID_PIN, L"");
	show_page(PAGE_PLAY);
	set_status(L"Eşleştirildi. Ses veya Görüntü'ye basabilirsin");
	if(g.settings.autostart_audio)
	{
		g.want_audio = 1;
		SetEvent(g.wake);
	}
}

#include "ui.c"
