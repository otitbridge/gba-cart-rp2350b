#ifndef WEACT_VOICE_SAVE_RECORD_H
#define WEACT_VOICE_SAVE_RECORD_H

#include <stdbool.h>
#include <stddef.h>
#include "voice.h"

#define VOICE_SAVE_TAG 0x31535657u // WVS1, little-endian
typedef struct {
    uint32_t tag, generation;
    uint8_t length;
    uint8_t text[VOICE_MAX_TEXT];
    uint8_t reserved[3];
    uint32_t crc;
} VoiceSaveRecord;

static inline bool voice_text_valid(const uint8_t *text, unsigned length) {
    if (length > VOICE_MAX_TEXT) return false;
    for (unsigned i = 0; i < length; ++i)
        if (text[i] == 0 || text[i] > 90) return false;
    return true;
}

static inline uint32_t voice_record_crc(const VoiceSaveRecord *record) {
    const uint8_t *bytes = (const uint8_t *)record;
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < offsetof(VoiceSaveRecord, crc); ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

static inline bool voice_record_valid(const VoiceSaveRecord *record) {
    return record->tag == VOICE_SAVE_TAG &&
           voice_text_valid(record->text, record->length) &&
           record->crc == voice_record_crc(record);
}

// Returns -1 if neither copy is valid. Adjacent generations can wrap.
static inline int voice_latest_record(const VoiceSaveRecord copies[2]) {
    bool first = voice_record_valid(&copies[0]), second = voice_record_valid(&copies[1]);
    if (!first) return second ? 1 : -1;
    if (!second) return 0;
    uint32_t difference = copies[1].generation - copies[0].generation;
    return difference && difference < 0x80000000u ? 1 : 0;
}

#endif
