#ifndef WEACT_VOICE_H
#define WEACT_VOICE_H
#include <stdint.h>

#define VOICE_ID "WEACTVOICE\0\0VOCJ"
enum {
    VOICE_MAX_TEXT = 24,
    VOICE_ARENA = 0x4000, VOICE_PCM = 0x30000,
    VOICE_PCM_MAX = 0xc000, VOICE_INPUT = 0x3c000,
    VOICE_GO = 0x3f000, VOICE_STATUS = 0x3ff00,
    VOICE_SAVE = 0x3f100, VOICE_SAVE_STATUS = 0x3ff40,
    VOICE_SAVE_MAGIC = 0x5356,
    VOICE_RATE = 8192, VOICE_MAGIC = 0x5643
};
enum { VOICE_IDLE, VOICE_BUSY, VOICE_READY, VOICE_ERROR };
typedef struct {
    uint32_t checksum, elapsed_us, workspace;
    uint16_t magic, state, bytes, ticket;
    uint8_t text[VOICE_MAX_TEXT];
} VoiceReport;

enum { VOICE_SAVE_IDLE, VOICE_SAVE_BUSY, VOICE_SAVE_DONE, VOICE_SAVE_ERROR };
typedef struct {
    uint16_t magic, state, ticket, has_save, length;
    uint8_t text[VOICE_MAX_TEXT];
} VoiceSaveReport;

static inline uint32_t voice_checksum(const int8_t *audio, unsigned count) {
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < count; ++i)
        hash = (hash ^ (uint8_t)audio[i]) * 16777619u;
    return hash;
}

#ifdef __cplusplus
extern "C" {
#endif
unsigned voice_generate(const uint8_t *text, unsigned length, void *arena,
                        unsigned capacity, int8_t *audio, unsigned *workspace);
#ifdef __cplusplus
}
#endif
#endif
