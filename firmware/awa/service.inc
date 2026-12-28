// Included by main.c to use the cartridge SRAM and PIO address observer.
_Static_assert(VOICE_INPUT + VOICE_MAX_TEXT * 128 * 4 <= VOICE_GO, "voice input window overlaps controls");
_Static_assert(VOICE_PCM + VOICE_PCM_MAX == VOICE_INPUT, "voice PCM window overlaps controls");
static bool voice_demo;
#define VOICE_REPORT ((volatile VoiceReport *)(rom + VOICE_STATUS))

static void voice_play_request(const uint8_t *text, unsigned length, unsigned ticket) {
    volatile VoiceReport *report = VOICE_REPORT;
    report->state = VOICE_BUSY;
    report->ticket = ticket;
    uint32_t start = time_us_32();
    int8_t *audio = (int8_t *)(rom + VOICE_PCM);
    unsigned workspace = 0;
    unsigned samples = voice_generate(text, length, rom + VOICE_ARENA,
                                     VOICE_PCM - VOICE_ARENA, audio, &workspace);
    report->elapsed_us = time_us_32() - start;
    report->workspace = workspace;
    report->bytes = samples;
    report->checksum = voice_checksum(audio, samples);
    __dmb();
    report->state = samples ? VOICE_READY : VOICE_ERROR;
}

static void voice_poll(uint *cursor) {
    volatile VoiceReport *report = VOICE_REPORT;
    uint end = trace_head();
    while (*cursor != end) {
        unsigned offset = trace_ring[*cursor] * 2u;
        *cursor = (*cursor + 1) % RING;
        if (offset >= VOICE_INPUT && offset < VOICE_INPUT + VOICE_MAX_TEXT * 512 &&
            (offset & 3u) == 0) {
            unsigned code = (offset - VOICE_INPUT) / 4;
            report->text[code / 128] = code % 128;
        } else if (offset >= VOICE_GO && offset < VOICE_GO + 256 && (offset & 3u) == 0) {
            unsigned command = (offset - VOICE_GO) / 4;
            unsigned ticket = command / 32;
            unsigned length = command % 32;
            if (length && length <= VOICE_MAX_TEXT && ticket != report->ticket) {
                uint8_t text[VOICE_MAX_TEXT];
                for (unsigned i = 0; i < length; ++i) text[i] = report->text[i];
                voice_play_request(text, length, ticket);
                return; // the observer continued collecting reads while synthesizing
            }
        }
    }
}
