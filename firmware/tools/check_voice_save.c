// Host-side test of the RP save backend with two simulated NOR flash sectors.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../awa/voice.h"

enum { FLASH_SECTOR_SIZE = 4096, FLASH_PAGE_SIZE = 256 };
static uint8_t flash[FLASH_SECTOR_SIZE * 2];
static uint8_t rom[0x40000];
static unsigned programmed_bytes = FLASH_PAGE_SIZE;
static unsigned erases;
const uint8_t __flash_binary_end[1] = {0};

#define FLASH_PHYS(offset) (flash + ((offset) - 0xfe000u))
#define XIP_BASE ((uintptr_t)__flash_binary_end)
#define VOICE_SAVE_REPORT ((volatile VoiceSaveReport *)(rom + VOICE_SAVE_STATUS))
#define __no_inline_not_in_flash_func(name) name
static unsigned save_and_disable_interrupts(void) { return 0; }
static void restore_interrupts(unsigned state) { (void)state; }
static void set_flash_timing(void) {}
static void __dmb(void) {}
static void flash_range_erase(uint32_t offset, size_t bytes) {
    ++erases;
    memset(FLASH_PHYS(offset), 0xff, bytes);
}
static void program_log(uint32_t offset, const void *data, size_t bytes) {
    assert(bytes == FLASH_PAGE_SIZE);
    const uint8_t *page = data;
    for (unsigned i = 0; i < programmed_bytes; ++i) FLASH_PHYS(offset)[i] &= page[i];
}
#include "../awa/save_flash.inc"

static void reboot(void) {
    memset(&voice_saved, 0, sizeof voice_saved);
    voice_saved_sector = -1;
    voice_init_save();
    assert(VOICE_SAVE_REPORT->magic == VOICE_SAVE_MAGIC);
}
static void expect(const uint8_t *text, unsigned length) {
    assert(VOICE_SAVE_REPORT->has_save);
    assert(VOICE_SAVE_REPORT->length == length);
    for (unsigned i = 0; i < length; ++i) assert(VOICE_SAVE_REPORT->text[i] == text[i]);
}

int main(void) {
    const uint8_t first[] = {1, 2, 3}, second[] = {86, 87, 88, 89, 90};
    memset(flash, 0xff, sizeof flash);
    reboot();
    assert(!VOICE_SAVE_REPORT->has_save);
    assert(voice_commit_text(first, sizeof first));
    reboot();
    expect(first, sizeof first);
    unsigned old_erases = erases;
    assert(voice_commit_text(first, sizeof first));
    assert(erases == old_erases);

    // Reset after each possible partial write of the replacement record.
    for (unsigned n = 0; n < sizeof(VoiceSaveRecord); ++n) {
        programmed_bytes = n;
        assert(!voice_commit_text(second, sizeof second));
        reboot();
        expect(first, sizeof first);
    }
    programmed_bytes = FLASH_PAGE_SIZE;
    assert(voice_commit_text(second, sizeof second));
    reboot();
    expect(second, sizeof second);
    // A bad newest CRC falls back to the older sector.
    FLASH_PHYS(voice_sector_offset(voice_saved_sector))[offsetof(VoiceSaveRecord, crc)] ^= 1;
    reboot();
    expect(first, sizeof first);

    uint8_t full[VOICE_MAX_TEXT];
    memset(full, 90, sizeof full);
    assert(voice_commit_text(full, sizeof full));
    reboot();
    expect(full, sizeof full);
    assert(!voice_commit_text(full, VOICE_MAX_TEXT + 1));
    full[0] = 91;
    assert(!voice_commit_text(full, sizeof full));
    assert(voice_commit_text(full, 0));
    reboot();
    expect(full, 0);

    VoiceSaveRecord copies[2] = {{.tag = VOICE_SAVE_TAG, .generation = UINT32_MAX},
                                {.tag = VOICE_SAVE_TAG, .generation = 0}};
    copies[0].crc = voice_record_crc(&copies[0]);
    copies[1].crc = voice_record_crc(&copies[1]);
    assert(voice_latest_record(copies) == 1);
    puts("PASS: restore, overwrite, partial write, CRC, full/empty text and generation wrap");
}
