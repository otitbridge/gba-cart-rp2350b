// Included below program_log(). The two sectors are below the ROM start at 1 MiB.
#include "save_record.h"
enum { VOICE_SAVE_FLASH = 0xfe000 };
_Static_assert(VOICE_SAVE_FLASH + 2 * FLASH_SECTOR_SIZE == 0x100000, "voice save layout");
_Static_assert(sizeof(VoiceSaveRecord) <= FLASH_PAGE_SIZE, "voice record exceeds one page");
extern const uint8_t __flash_binary_end[];

static VoiceSaveRecord voice_saved;
static int voice_saved_sector = -1;

static uint32_t voice_sector_offset(unsigned sector) {
    return VOICE_SAVE_FLASH + sector * FLASH_SECTOR_SIZE;
}

static void voice_publish_saved(void) {
    VOICE_SAVE_REPORT->length = voice_saved.length;
    for (unsigned i = 0; i < VOICE_MAX_TEXT; ++i)
        VOICE_SAVE_REPORT->text[i] = voice_saved.text[i];
    VOICE_SAVE_REPORT->has_save = voice_saved_sector >= 0;
}

static void voice_init_save(void) {
    memset(rom + VOICE_SAVE_STATUS, 0, sizeof(VoiceSaveReport));
    // Refuse to use these sectors if a different firmware layout occupies them.
    if ((uintptr_t)__flash_binary_end > XIP_BASE + VOICE_SAVE_FLASH) return;
    VoiceSaveRecord copies[2];
    for (unsigned i = 0; i < 2; ++i)
        memcpy(&copies[i], FLASH_PHYS(voice_sector_offset(i)), sizeof copies[i]);
    voice_saved_sector = voice_latest_record(copies);
    if (voice_saved_sector >= 0) voice_saved = copies[voice_saved_sector];
    voice_publish_saved();
    __dmb();
    VOICE_SAVE_REPORT->magic = VOICE_SAVE_MAGIC;
}

static void __no_inline_not_in_flash_func(voice_erase_sector)(uint32_t offset) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(offset, FLASH_SECTOR_SIZE);
    set_flash_timing();
    restore_interrupts(irq);
}

static bool voice_commit_text(const uint8_t *text, unsigned length) {
    if (!voice_text_valid(text, length)) return false;
    if (voice_saved_sector >= 0 && voice_saved.length == length &&
        memcmp(voice_saved.text, text, length) == 0) return true;

    VoiceSaveRecord next;
    memset(&next, 0, sizeof next);
    next.tag = VOICE_SAVE_TAG;
    next.generation = voice_saved.generation + 1;
    next.length = length;
    memcpy(next.text, text, length);
    next.crc = voice_record_crc(&next);
    unsigned sector = voice_saved_sector == 0 ? 1 : 0;
    uint32_t offset = voice_sector_offset(sector);

    // Keep the previous sector intact until the new page has been verified.
    uint32_t page[FLASH_PAGE_SIZE / sizeof(uint32_t)];
    memset(page, 0xff, sizeof page);
    memcpy(page, &next, sizeof next);
    voice_erase_sector(offset);
    program_log(offset, page, sizeof page);
    if (memcmp(FLASH_PHYS(offset), page, sizeof page) != 0) return false;
    voice_saved = next;
    voice_saved_sector = (int)sector;
    voice_publish_saved();
    return true;
}
