#pragma once
/* Shared by the renderer, both ends of the link and the Mac reference. */
#ifdef SNES_WIDE
#define FRAME_WIDTH 120
#define FRAME_HEIGHT 80
#define CART_BITS 15
#else
#define FRAME_WIDTH 96
#define FRAME_HEIGHT 64
#define CART_BITS 14
#endif
#define CART_BASE (0x20080000u - (1u << CART_BITS))
#define CART_RING (CART_BASE - (CART_BITS == 15 ? 4096u : 8192u))
