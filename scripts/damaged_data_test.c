// Packets and pictures cut short, as an address sanitizer run with made-up data found them: each of these
// read past the end of its memory or never came back. Built and run by unit_tests.sh.
#include <chiaki/bitstream.h>
#include <chiaki/frameprocessor.h>
#include <chiaki/gkcrypt.h>
#include <chiaki/takion.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static int bad;

static void check(const char *what, bool ok)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	bad += !ok;
}

static DWORD WINAPI too_long(void *arg)
{
	(void)arg;
	Sleep(20000);
	printf("FAIL a cut picture header is read forever\n");
	fflush(stdout);
	ExitProcess(1);
}

int main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	CloseHandle(CreateThread(NULL, 0, too_long, NULL, 0, NULL));
	ChiakiLog log;
	chiaki_log_init(&log, 0, NULL, NULL);

	// Every length of a packet: what comes out must lie inside what went in
	bool inside = true;
	for(int first = 0; first < 4; first++)
		for(size_t n = 1; n < 60; n++)
		{
			uint8_t *buf = calloc(1, n);
			buf[0] = (uint8_t)((first & 1 ? 2 : 3) | (first & 2 ? 0x10 : 0));
			ChiakiKeyState key;
			chiaki_key_state_init(&key);
			ChiakiTakionAVPacket p;
			for(int v = 0; v < 2; v++)
				if((v ? chiaki_takion_v12_av_packet_parse : chiaki_takion_v9_av_packet_parse)(&p, &key, buf, n) == CHIAKI_ERR_SUCCESS)
					inside = inside && p.data > buf && p.data_size && p.data_size < n && p.data + p.data_size == buf + n;
			free(buf);
		}
	check("packets cut short never reach past their end", inside);

	// A frame that is refused, then its units and the flush that follow it all the same
	ChiakiFrameProcessor fp;
	chiaki_frame_processor_init(&fp, &log);
	uint8_t data[64] = { 0 };
	ChiakiTakionAVPacket p = { .is_video = true, .units_in_frame_total = 3, .units_in_frame_fec = 1, .data = data, .data_size = sizeof(data) };
	bool fine = chiaki_frame_processor_alloc_frame(&fp, &p) == CHIAKI_ERR_SUCCESS;
	p.units_in_frame_total = 2000;
	bool refused = chiaki_frame_processor_alloc_frame(&fp, &p) != CHIAKI_ERR_SUCCESS;
	chiaki_frame_processor_put_unit(&fp, &p);
	uint8_t *frame = NULL;
	size_t size = 0;
	check("a refused frame isn't put together", fine && refused && fp.units_source_expected == 0
		&& chiaki_frame_processor_flush(&fp, &frame, &size) == CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FAILED);
	chiaki_frame_processor_fini(&fp);

	// Picture headers that end anywhere, with nothing but zeros where the numbers should be
	static const uint8_t starts[][6] = { { 0, 0, 0, 1, 0x02, 0x01 }, { 0, 0, 0, 1, 0x42, 0x01 }, { 0, 0, 0, 1, 0x61, 0 }, { 0, 0, 0, 1, 0x67, 0 } };
	for(int kind = 0; kind < 4; kind++)
		for(size_t n = 1; n < 40; n++)
		{
			uint8_t *buf = calloc(1, n);
			memcpy(buf, starts[kind], n < 6 ? n : 6);
			ChiakiBitstream bs;
			ChiakiBitstreamSlice slice;
			chiaki_bitstream_init(&bs, &log, kind < 2 ? CHIAKI_CODEC_H265 : CHIAKI_CODEC_H264);
			chiaki_bitstream_header(&bs, buf, (unsigned)n);
			chiaki_bitstream_slice(&bs, buf, (unsigned)n, &slice);
			chiaki_bitstream_slice_set_reference_frame(&bs, buf, (unsigned)n, 1);
			free(buf);
		}
	check("picture headers cut short come to an end", true);
	return bad != 0;
}
