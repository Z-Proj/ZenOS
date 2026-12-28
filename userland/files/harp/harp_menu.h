/**
 * 
 * @file : harp_menu.h
 * @brief : Harp app menu interface.
 * 
 * MIT License
 * 
 * Copyright (c) 2026 Rishies2010
 * 
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * 
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 * 
 * @author : Rishies2010
 * @copyright (c) 2026
 * 
 */
#pragma once
#include <stdint.h>

#define MENU_NONE      0
#define MENU_LAUNCH    1
#define MENU_SHUTDOWN  2
#define MENU_RESTART   3
#define MENU_OUTSIDE   4
#define MENU_INSIDE    5
#define MENU_LOCK      6
#define MENU_LOGOUT    7

int  menu_is_open(void);
int  menu_is_visible(void);
void menu_toggle(void);
void menu_open(void);
void menu_close(void);
void menu_scroll_by(int notches);
void menu_hover(int mx, int my);
int  menu_click(int mx, int my, int *app_idx);
int  menu_step(uint32_t now);
void menu_draw(void);
void menu_rect(int *x, int *y, int *w, int *h);
void menu_tick_second(void);
