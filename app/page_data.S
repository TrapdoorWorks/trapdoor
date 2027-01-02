/* SPDX-License-Identifier: GPL-2.0-or-later
 * The web page (page.html), carried in the program */
    .section .rodata.page, "a"
    .global web_page, web_page_end
web_page:
    .incbin "page.html"
web_page_end:
