/* port_decoder.h - the custom-music file reader for or2_decoder.h: FLAC, MP3 and WAV. */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_STDIO
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "third_party/minimp3.h"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#include "third_party/dr_flac.h"
#pragma clang diagnostic pop
static int decodeLocal(const wchar_t *path, int serial)
{
    FILE *f = _wfopen(path, L"rb");
    if (!f) return 0;
    uint8_t *data = NULL; SDL_AudioStream *stream = NULL;
    static const int16_t tail[8 * 8192];
    uint64_t frames = 0; int hz = 0, ch = 0, ok = 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    if (n > 44 && n < 512l << 20 && (data = malloc((size_t)n)) && fread(data, 1, (size_t)n, f) == (size_t)n) ok = 1;
    fclose(f);
    if (!ok) { free(data); return 0; }
    ok = 0;
    if (!memcmp(data, "RIFF", 4)) {
        SDL_AudioSpec spec; Uint8 *pcm; Uint32 len;
        if (!SDL_LoadWAV_RW(SDL_RWFromConstMem(data, (int)n), 1, &spec, &pcm, &len)) goto end;
        hz = spec.freq; ch = spec.channels;
        int frame = ch * SDL_AUDIO_BITSIZE(spec.format) / 8;
        stream = SDL_NewAudioStream(spec.format, spec.channels, hz, AUDIO_F32SYS, 2, OUT_RATE);
        ok = stream != NULL;
        for (Uint32 at = 0; ok && at < len; ) {
            Uint32 k = SDL_min(len - at, 4096u * (Uint32)frame);
            k -= k % (Uint32)frame;
            if (!k) break;
            if (SDL_AudioStreamPut(stream, pcm + at, (int)k) || !drainRadio(stream, serial, UINT64_MAX)) ok = 0;
            at += k; frames += k / (Uint32)frame;
        }
        SDL_FreeWAV(pcm);
        if (ok && hz != OUT_RATE) { Uint8 zero[4096] = {0}; for (int i = 0; i < 16; i++) SDL_AudioStreamPut(stream, zero, 4096 / frame * frame); }
    } else if (!memcmp(data, "fLaC", 4)) {
        drflac *fl = drflac_open_memory(data, (size_t)n, NULL);
        int16_t *pcm = NULL;
        if (fl && fl->channels >= 1 && fl->channels <= 8 && (pcm = malloc(4096 * 2 * fl->channels))) {
            hz = (int)fl->sampleRate; ch = fl->channels;
            stream = SDL_NewAudioStream(AUDIO_S16SYS, (Uint8)ch, hz, AUDIO_F32SYS, 2, OUT_RATE);
            ok = stream != NULL;
            for (uint64_t k; ok && (k = drflac_read_pcm_frames_s16(fl, 4096, pcm)); frames += k)
                if (SDL_AudioStreamPut(stream, pcm, (int)k * ch * 2) || !drainRadio(stream, serial, UINT64_MAX)) ok = 0;
            if (ok && !frames) ok = 0;
        }
        free(pcm);
        if (fl) drflac_close(fl);
        if (ok && hz != OUT_RATE) SDL_AudioStreamPut(stream, tail, 8192 * ch * 2);
    } else {
        mp3dec_t dec; mp3dec_frame_info_t info; mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
        size_t at = 0;
        if (!memcmp(data, "ID3", 3)) at = 10 + ((size_t)(data[6] & 127) << 21 | (size_t)(data[7] & 127) << 14 | (size_t)(data[8] & 127) << 7 | (data[9] & 127));
        mp3dec_init(&dec);
        while (at < (size_t)n) {
            if (SDL_AtomicGet(&deck.serial) != serial) { ok = 0; break; }
            int got = mp3dec_decode_frame(&dec, data + at, (int)((size_t)n - at), pcm, &info);
            if (!info.frame_bytes) break;
            at += (size_t)info.frame_bytes;
            if (!got) continue;
            if (!stream || info.hz != hz || info.channels != ch) {
                if (stream) { ok = 0; break; }            /* the format may not change half way */
                hz = info.hz; ch = info.channels;
                if (!(stream = SDL_NewAudioStream(AUDIO_S16SYS, (Uint8)ch, hz, AUDIO_F32SYS, 2, OUT_RATE))) break;
                ok = 1;
            }
            if (SDL_AudioStreamPut(stream, pcm, got * ch * 2) || !drainRadio(stream, serial, UINT64_MAX)) { ok = 0; break; }
            frames += (uint64_t)got;
        }
        if (ok && hz != OUT_RATE) SDL_AudioStreamPut(stream, tail, 8192 * ch * 2);
    }
    if (ok) ok = !SDL_AudioStreamFlush(stream) && drainRadio(stream, serial, (frames * OUT_RATE + (unsigned)hz / 2) / (unsigned)hz);
end:
    if (stream) SDL_FreeAudioStream(stream);
    free(data);
    return ok;
}
