.section .rodata
.balign 4
.global water_palette, water_tiles, water_map
water_palette:
.incbin "palette.bin"
water_tiles:
.incbin "tiles.bin"
water_map:
.incbin "map.bin"
