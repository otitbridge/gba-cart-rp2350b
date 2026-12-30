#pragma once
#include <stdint.h>
/* Function attributes on the declarations keep the upstream tree unmodified. */
#define HOT(name) __attribute__((section(".time_critical." #name))) name
void HOT(APUExecute)(void);
void HOT(S9xMainLoop)(void);
void HOT(S9xDoHBlankProcessing)(void);
uint8_t HOT(S9xGetByte)(uint32_t);
uint16_t HOT(S9xGetWord)(uint32_t);
void HOT(S9xSetByte)(uint8_t, uint32_t);
void HOT(S9xSetWord)(uint16_t, uint32_t);
void HOT(S9xUpdateScreen)(void);
void HOT(DrawTile16)(uint32_t, int32_t, uint32_t, uint32_t);
void HOT(DrawClippedTile16)(uint32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t);
#ifdef SNES_WIDE_PROFILE
void HOT(profile_redraw)(void);
#endif
#undef HOT
