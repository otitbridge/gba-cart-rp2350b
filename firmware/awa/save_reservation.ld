/* Save sectors at flash offsets 0xFE000 and 0xFF000. */
ASSERT(__flash_binary_end <= 0x100FE000, "firmware overlaps WeAct Voice save sectors")
