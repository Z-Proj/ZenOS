/**
 * 
 * @file : harp_anim.h
 * @brief : Harp animation engine interface.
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
#include "harp_wm.h"

#define ANIM_NONE   0
#define ANIM_OPEN   1
#define ANIM_CLOSE  2
#define ANIM_MIN    3
#define ANIM_UNMIN  4

#define ANIM_WIN_MS     400
#define ANIM_MENU_MS    500
#define ANIM_STARTUP_MS 1000
#define MAX_GHOSTS      6

uint32_t anim_now(void);
float ease_out_cubic(float t);
float ease_in_cubic(float t);
float ease_in_out(float t);
float anim_clamp01(float t);

void anim_window_start(int idx, int kind);
void anim_ghost_spawn(const window_t *w);
void ghosts_draw(void);
void anim_hover_target(int slot, int on);
float anim_hover_value(int slot);
int  anim_step(uint32_t now);
int  anim_active(void);
void anim_window_rect(const window_t *w, int *x, int *y, int *wd, int *ht);
