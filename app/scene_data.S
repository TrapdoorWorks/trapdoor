/* SPDX-License-Identifier: GPL-2.0-only
 * The picture behind the menu, made by tools/mkscene.py. */
    .section .rodata
    .global scene_data
    .global scene_data_end
scene_data:
    .incbin "scene.bin"
scene_data_end:
