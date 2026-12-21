// Runs the patched video receiver against stand-ins for the PS5, to check what it does in a frame loss
// loop: three whole frames missing every few frames, and what it reports of them. The PS5 models are
// guesses at behaviour nobody outside Sony knows. They show that the receiver keeps its own promises
// (real losses always reported, reports back on when keeping quiet doesn't help), not that a PS5 obeys.
// Built and run by scripts/unit_tests.sh.
#include <chiaki/time.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t fake_now_ms;
#define chiaki_time_now_monotonic_ms() fake_now_ms
#include "../lib/src/videoreceiver.c"
#undef chiaki_time_now_monotonic_ms

typedef struct { bool i; int ref; } Frame; // what the PS5 encoded: a whole picture, or built on frame ref

static Frame sent[65536];
static int cur_frame, last_report_end, last_report_start, reports, idrs;
static bool cur_whole;

// What the receiver talks to
void chiaki_frame_processor_init(ChiakiFrameProcessor *p, ChiakiLog *log) { (void)p; (void)log; }
void chiaki_frame_processor_fini(ChiakiFrameProcessor *p) { (void)p; }
void chiaki_frame_processor_report_packet_stats(ChiakiFrameProcessor *p, ChiakiPacketStats *s) { (void)p; (void)s; }
ChiakiErrorCode chiaki_frame_processor_alloc_frame(ChiakiFrameProcessor *p, ChiakiTakionAVPacket *packet) { p->flushed = false; cur_frame = packet->frame_index; return CHIAKI_ERR_SUCCESS; }
ChiakiErrorCode chiaki_frame_processor_put_unit(ChiakiFrameProcessor *p, ChiakiTakionAVPacket *packet) { (void)p; (void)packet; return CHIAKI_ERR_SUCCESS; }
ChiakiFrameProcessorFlushResult chiaki_frame_processor_flush(ChiakiFrameProcessor *p, uint8_t **frame, size_t *size)
{
	(void)p;
	static uint8_t buf[4];
	*frame = buf;
	*size = sizeof(buf);
	return cur_whole ? CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_SUCCESS : CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FEC_FAILED;
}
void chiaki_bitstream_init(ChiakiBitstream *b, ChiakiLog *log, ChiakiCodec codec) { (void)b; (void)log; (void)codec; }
bool chiaki_bitstream_header(ChiakiBitstream *b, uint8_t *data, unsigned size) { (void)b; (void)data; (void)size; return true; }
bool chiaki_bitstream_slice(ChiakiBitstream *b, uint8_t *data, unsigned size, ChiakiBitstreamSlice *slice)
{
	(void)b; (void)data; (void)size;
	Frame *f = &sent[cur_frame];
	slice->slice_type = f->i ? CHIAKI_BITSTREAM_SLICE_I : CHIAKI_BITSTREAM_SLICE_P;
	slice->reference_frame = f->i ? 0xff : (unsigned)(cur_frame - f->ref - 1);
	return true;
}
bool chiaki_bitstream_slice_set_reference_frame(ChiakiBitstream *b, uint8_t *data, unsigned size, unsigned ref) { (void)b; (void)data; (void)size; (void)ref; return true; }
ChiakiErrorCode stream_connection_send_corrupt_frame(ChiakiStreamConnection *c, ChiakiSeqNum16 start, ChiakiSeqNum16 end) { (void)c; reports++; last_report_start = start; last_report_end = end; return CHIAKI_ERR_SUCCESS; }
ChiakiErrorCode stream_connection_send_idr_request(ChiakiStreamConnection *c) { (void)c; idrs++; return CHIAKI_ERR_SUCCESS; }

ChiakiErrorCode chiaki_mutex_init(ChiakiMutex *m, bool rec) { (void)m; (void)rec; return CHIAKI_ERR_SUCCESS; }
ChiakiErrorCode chiaki_mutex_fini(ChiakiMutex *m) { (void)m; return CHIAKI_ERR_SUCCESS; }
ChiakiErrorCode chiaki_mutex_lock(ChiakiMutex *m) { (void)m; return CHIAKI_ERR_SUCCESS; }
ChiakiErrorCode chiaki_mutex_unlock(ChiakiMutex *m) { (void)m; return CHIAKI_ERR_SUCCESS; }
void chiaki_session_send_event(ChiakiSession *session, ChiakiEvent *event) { (void)session; (void)event; }

static int tries;
void chiaki_log(ChiakiLog *log, ChiakiLogLevel level, const char *fmt, ...)
{
	(void)log; (void)level;
	char msg[256];
	va_list args;
	va_start(args, fmt);
	vsnprintf(msg, sizeof(msg), fmt, args);
	va_end(args);
	tries += strstr(msg, "not reporting them") != NULL;
	if(getenv("VERBOSE") && strstr(msg, "loop"))
		printf("    %6.1f s %s\n", (fake_now_ms - 1000000) / 1000.0, msg);
}

typedef enum { REPORT_BRINGS_SKIP, SKIPS_ANYWAY, NO_SKIPS } Model;

typedef struct { int skips, skips_late, reports, real, real_reported, longest_damage, tries; } Result;
static int damage_run, longest_damage;
static bool sample_cb(uint8_t *buf, size_t size, int32_t lost, bool damaged, void *user)
{
	(void)buf; (void)size; (void)lost; (void)user;
	damage_run = damaged ? damage_run + 1 : 0;
	if(damage_run > longest_damage)
		longest_damage = damage_run;
	return true;
}

// 30 frames a second for `seconds`, starting at frame number `first`. A frame is lost for real every
// `real_every` frames, 0 for never: its first packets arrive but it can't be rebuilt.
static Result play(Model model, int seconds, int first, int real_every)
{
	static ChiakiSession session;
	static ChiakiVideoReceiver receiver;
	ChiakiLog log = { 0 };
	memset(&session, 0, sizeof(session));
	session.log = &log;
	session.video_sample_cb = sample_cb;
	fake_now_ms = 1000000;
	reports = idrs = tries = damage_run = longest_damage = 0;
	chiaki_video_receiver_init(&receiver, &session, NULL);
	receiver.profiles_count = 1;
	receiver.profile_cur = 0;
	Result r = { 0 };
	int total = seconds * 30, skip_at = model == NO_SKIPS ? -1 : 60, seen_reports = 0, seen_idrs = 0, prev = -1;
	for(int n = 0; n < total; n++, fake_now_ms += 33)
	{
		int f = (first + n) & 0xffff;
		bool i = n == 0 || idrs > seen_idrs;
		int ref = prev;
		// The PS5 hears of a loss before the next frame, and builds that on the last good one
		if(reports > seen_reports)
		{
			ref = (last_report_start - 1) & 0xffff;
			if(model == REPORT_BRINGS_SKIP && skip_at >= 0 && n > skip_at)
				skip_at = n + 7;
		}
		seen_reports = reports;
		seen_idrs = idrs;
		prev = f;
		sent[f] = (Frame){ i, ref };
		if(model == SKIPS_ANYWAY && skip_at >= 0 && n >= skip_at + 3)
			skip_at += 11;
		if(skip_at >= 0 && n >= skip_at && n < skip_at + 3)
		{
			if(n == skip_at)
			{
				r.skips++;
				r.skips_late += n > total / 2;
			}
			continue;
		}
		bool real = real_every && n > 0 && n % real_every == 0;
		cur_whole = !real;
		int before = reports;
		ChiakiTakionAVPacket packet = { 0 };
		packet.frame_index = (ChiakiSeqNum16)f;
		packet.is_video = true;
		packet.units_in_frame_total = 1;
		chiaki_video_receiver_av_packet(&receiver, &packet);
		if(real)
		{
			r.real++;
			r.real_reported += reports > before && last_report_end == f;
		}
	}
	r.reports = reports;
	r.longest_damage = longest_damage;
	r.tries = tries;
	return r;
}

static int failed;
static void check(const char *name, bool ok, Result r)
{
	printf("%s %s: %d skips (%d in the second half), %d reports, %d of %d real losses reported, %d tries, damaged at most %d frames in a row\n",
			ok ? "ok  " : "FAIL", name, r.skips, r.skips_late, r.reports, r.real_reported, r.real, r.tries, r.longest_damage);
	failed += !ok;
}

int main(void)
{
	Result r = play(REPORT_BRINGS_SKIP, 60, 1, 0);
	check("reports bring the skips, so the loop ends", r.skips <= 8 && r.skips_late == 0 && r.tries == 1 && r.longest_damage <= 15, r);
	r = play(REPORT_BRINGS_SKIP, 60, 65460, 0);
	check("the same while frame numbers wrap", r.skips <= 8 && r.skips_late == 0 && r.tries == 1, r);
	r = play(SKIPS_ANYWAY, 120, 1, 0);
	check("skips come anyway, so reports resume", r.reports > r.skips * 8 / 10 && r.tries >= 2 && r.tries <= 5, r);
	r = play(NO_SKIPS, 60, 1, 10);
	check("Wi-Fi losses are all reported", r.real > 100 && r.real_reported == r.real && r.tries == 0, r);
	r = play(SKIPS_ANYWAY, 60, 1, 47);
	check("Wi-Fi losses during a loop are reported", r.real_reported >= r.real * 9 / 10, r);
	return failed ? 1 : 0;
}
