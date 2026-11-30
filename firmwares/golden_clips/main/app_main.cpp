// SPDX-FileCopyrightText: 2026 Boumedine Billal
// SPDX-FileCopyrightText: 2026 Jason Mejane
// SPDX-License-Identifier: Apache-2.0
/*
 * The 8 golden clips of pieasr/tests/data through the live path on an M5Stamp P4 (chip v1.x, no microphone, microSD on
 * SDMMC slot 1), each checked on the board against golden.json. The clips go in through the service's debug hooks, so
 * feed() runs on the service's main task exactly as stream_check does it over the PC link: feed_begin, 1 s blocks
 * (16000 samples), feed_end. Printed on the USB-Serial-JTAG console; the lines starting with "GOLDEN" are the results.
 */
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "asr_service.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "p4sdcard.hpp"
#include "transcript.hpp"

namespace {

constexpr const char *MODEL_FILE = "kroko-en-q24-v1.bin";
constexpr size_t MODEL_BYTES = 26651392;
constexpr uint32_t MODEL_CRC = 0xbd3ff13c;
constexpr int BLOCK = 16000; /* samples per feed: 1 s, as stream_check's default */

struct Golden {
    const char *id;
    uint32_t crc;
    const char *beam4;
};
const Golden CLIPS[] = {
#include "golden.inc"
};
constexpr int N = sizeof CLIPS / sizeof CLIPS[0];

#define CLIP(n)                                                                                                        \
    extern const uint8_t clip_##n##_start[] asm("_binary_1272_128104_" #n "_wav_start");                               \
    extern const uint8_t clip_##n##_end[] asm("_binary_1272_128104_" #n "_wav_end");
CLIP(0000) CLIP(0001) CLIP(0003) CLIP(0005) CLIP(0006) CLIP(0007) CLIP(0008) CLIP(0010)
#undef CLIP
#define CLIP(n) {clip_##n##_start, clip_##n##_end}
const struct {
    const uint8_t *start, *end;
} WAVS[N] = {CLIP(0000), CLIP(0001), CLIP(0003), CLIP(0005), CLIP(0006), CLIP(0007), CLIP(0008), CLIP(0010)};
#undef CLIP

uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }
uint16_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }

/* the samples of a 16 kHz mono int16 WAV; false if it is not one */
bool wav_samples(const uint8_t *w, const uint8_t *end, const int16_t **pcm, int *n)
{
    if (end - w < 12 || memcmp(w, "RIFF", 4) || memcmp(w + 8, "WAVE", 4))
        return false;
    bool fmt_ok = false;
    for (const uint8_t *p = w + 12; p + 8 <= end;) {
        const uint32_t sz = le32(p + 4);
        if (!memcmp(p, "fmt ", 4))
            fmt_ok = le16(p + 8) == 1 && le16(p + 10) == 1 && le32(p + 12) == 16000 && le16(p + 22) == 16;
        if (!memcmp(p, "data", 4)) {
            if (!fmt_ok || p + 8 + sz > end)
                return false;
            *pcm = reinterpret_cast<const int16_t *>(p + 8);
            *n = static_cast<int>(sz / 2);
            return true;
        }
        p += 8 + sz + (sz & 1);
    }
    return false;
}

int64_t t_boot_us;
int next_clip; /* the next clip to feed; N: done */
int same;
int all_ms[1024], n_all; /* every chunk's total_ms over the 8 clips */
asr::Stats before;

void print_memory(const char *when)
{
    const asr::Stats s = asr::stats();
    printf("GOLDEN mem %s: PSRAM free %u (min %u, largest %u), internal free %u (largest %u)\n", when,
           (unsigned)s.psram_free, (unsigned)s.psram_min,
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), (unsigned)s.internal_free,
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

/* the transcript's words joined as upstream's feed_end reply does */
void transcript_text(char *out, size_t cap)
{
    size_t o = 0;
    out[0] = 0;
    transcript::lock();
    for (int i = 0; i < transcript::words() && o + 2 < cap; i++) {
        const transcript::Word &w = transcript::word(i);
        o += snprintf(out + o, cap - o, "%s%s", w.space && i ? " " : "", transcript::text(w));
    }
    transcript::unlock();
}

void summary()
{
    std::sort(all_ms, all_ms + n_all);
    double sum = 0;
    for (int i = 0; i < n_all; i++)
        sum += all_ms[i];
    const double mean = n_all ? sum / n_all : 0;
    const int median = n_all ? all_ms[n_all / 2] : 0, max = n_all ? all_ms[n_all - 1] : 0;
    printf("GOLDEN chunks: %d, mean %.1f ms, median %d ms, max %d ms per 1280 ms chunk; %.3f x real time\n", n_all,
           mean, median, max, mean / 1280.0);
    print_memory("after the clips");
    const bool speed = mean < 1100 && max < 1280;
    printf("GOLDEN result %d/%d; speed %s (mean < 1100, max < 1280)\n", same, N, speed ? "pass" : "FAIL");
    printf("GOLDEN done\n");
}

void run_clip(int i)
{
    const Golden &g = CLIPS[i];
    const int16_t *pcm;
    int n;
    if (!wav_samples(WAVS[i].start, WAVS[i].end, &pcm, &n)) {
        printf("GOLDEN DIFF %s: not a 16 kHz mono int16 WAV\n", g.id);
        return;
    }
    if (!asr::feed_begin()) {
        printf("GOLDEN DIFF %s: feed_begin refused (%s)\n", g.id, asr::state_name(asr::state()));
        return;
    }
    bool ok = true;
    for (int done = 0; ok && done < n; done += BLOCK)
        ok = asr::feed(pcm + done, std::min(BLOCK, n - done));
    ok = asr::feed_end() && ok;

    const asr::Stats s = asr::stats();
    static asr::Chunk c[240];
    const int k = asr::recent_chunks(c, 240);
    double f = 0, e = 0, b = 0;
    for (int j = 0; j < k; j++) {
        f += c[j].fbank_ms, e += c[j].encode_ms, b += c[j].search_ms;
        if (n_all < static_cast<int>(sizeof all_ms / sizeof all_ms[0]))
            all_ms[n_all++] = c[j].total_ms;
        printf("GOLDEN   chunk %d: features %u, encoder %u, search %u, total %u ms, behind %ld ms\n", j,
               c[j].fbank_ms, c[j].encode_ms, c[j].search_ms, c[j].total_ms, (long)c[j].behind_ms);
    }
    const int kk = k ? k : 1;
    static char text[2048];
    transcript_text(text, sizeof text);
    const uint32_t crc = asr::session_crc();
    const bool match = ok && crc == g.crc && !strcmp(text, g.beam4);
    same += match;
    printf("GOLDEN %s %s: %d chunks, %.1f ms per chunk (features %.1f, encoder %.1f, search %.1f), crc %08lx "
           "(golden %08lx): %s\n",
           match ? "same" : "DIFF", g.id, s.chunks, s.chunks ? s.compute_us / 1000.0 / s.chunks : 0.0, f / kk, e / kk,
           b / kk, (unsigned long)crc, (unsigned long)g.crc, text);
    if (!ok)
        printf("GOLDEN   the ring overran\n");
    if (strcmp(text, g.beam4))
        printf("GOLDEN   golden beam4: %s\n", g.beam4);
}

/* the service's main task asks for its next command between its turns: one clip per command, from IDLE */
char *next_command(uint32_t timeout_ms)
{
    const asr::State st = asr::state();
    if (st == asr::FAILED || st == asr::WAITING_MODEL) {
        static bool said;
        if (!said) {
            said = true;
            printf("GOLDEN FAIL: %s: %s%s\n", asr::state_name(st), asr::failure(), asr::waiting_reason());
        }
    } else if (st == asr::IDLE && next_clip < N) {
        if (next_clip == 0) {
            printf("GOLDEN ready %lld ms after boot\n", (long long)((esp_timer_get_time() - t_boot_us) / 1000));
            print_memory("before the clips");
        }
        char *line = static_cast<char *>(malloc(4));
        snprintf(line, 4, "%d", next_clip++);
        return line;
    }
    vTaskDelay(pdMS_TO_TICKS(timeout_ms ? timeout_ms : 1));
    return nullptr;
}

void command(char *line)
{
    const int i = atoi(line);
    run_clip(i);
    if (i == N - 1)
        summary();
}

} // namespace

extern "C" void app_main(void)
{
    t_boot_us = esp_timer_get_time();
    printf("GOLDEN clips: model %s (%u bytes, CRC %08lx), %d clips, beam 4\n", MODEL_FILE, (unsigned)MODEL_BYTES,
           (unsigned long)MODEL_CRC, N);
    asr::Config c;
    c.model_file = MODEL_FILE;
    c.model_bytes = MODEL_BYTES;
    c.model_crc = MODEL_CRC;
    c.phrases_file = nullptr; /* no phrase file on the card, none written: no phrase bias, as golden.json */
    c.default_phrases = "";
    c.beam = 4;
    /* microSD on slot 1 by the GPIO matrix, powered by the board's 3.3 V: 4-bit 40, 20, 10 MHz, then 1-bit. CLK at its
     * weakest: with sharper edges the card saw extra clocks in 4-bit mode */
    static p4sdcard::Config sd[4];
    static const int WIDTH[] = {4, 4, 4, 1}, KHZ[] = {40000, 20000, 10000, 20000};
    for (int i = 0; i < 4; i++) {
        sd[i].slot = 1, sd[i].ldo_channel = -1, sd[i].width = WIDTH[i], sd[i].freq_khz = KHZ[i];
        sd[i].clk_pin = 23, sd[i].cmd_pin = 21;
        sd[i].d0_pin = 22, sd[i].d1_pin = 18, sd[i].d2_pin = 17, sd[i].d3_pin = 20;
        sd[i].clk_drive = 0, sd[i].internal_pullups = true, sd[i].unstick = true;
    }
    c.sd = sd;
    c.sd_n = 4;
    static const asr::Microphone none; /* feed() only */
    c.microphone = &none;
    asr::configure(c);
    asr::Hooks h;
    h.next_command = next_command;
    h.command = command;
    asr::set_hooks(h);
    transcript::init();
    asr::run(); /* the main task's 32 KB stack, as live_transcriber */
}
