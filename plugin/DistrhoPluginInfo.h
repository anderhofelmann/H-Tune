/*
 * H-Tune — correção de afinação vocal
 * Copyright (C) 2026 Anderson Höfelmann
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef DISTRHO_PLUGIN_INFO_H_INCLUDED
#define DISTRHO_PLUGIN_INFO_H_INCLUDED

#define DISTRHO_PLUGIN_BRAND   "Anderson Höfelmann"
#define DISTRHO_PLUGIN_NAME    "H-Tune"
#define DISTRHO_PLUGIN_URI     "https://github.com/anderhofelmann/h-tune"
#define DISTRHO_PLUGIN_CLAP_ID "io.github.anderhofelmann.h-tune"

#define DISTRHO_PLUGIN_BRAND_ID  Hofl
#define DISTRHO_PLUGIN_UNIQUE_ID HTun

#define DISTRHO_PLUGIN_HAS_UI       1
#define DISTRHO_PLUGIN_IS_RT_SAFE   1
#define DISTRHO_PLUGIN_NUM_INPUTS   1
#define DISTRHO_PLUGIN_NUM_OUTPUTS  1
#define DISTRHO_PLUGIN_WANT_LATENCY 1
#define DISTRHO_PLUGIN_WANT_STATE   1
#define DISTRHO_PLUGIN_WANT_PROGRAMS 1
#define DISTRHO_PLUGIN_WANT_FULL_STATE 1
#define DISTRHO_PLUGIN_WANT_TIMEPOS 1
// a tela lê a análise da voz (milhares de pontos) direto da memória do plugin
#define DISTRHO_PLUGIN_WANT_DIRECT_ACCESS 1
#define DISTRHO_PLUGIN_LV2_CATEGORY "lv2:PitchPlugin"
#define DISTRHO_PLUGIN_VST3_CATEGORIES "Fx|Pitch Shift|Mono"
#define DISTRHO_PLUGIN_CLAP_FEATURES "audio-effect", "pitch-correction", "mono"

#define DISTRHO_UI_USE_NANOVG      1
#define DISTRHO_UI_USER_RESIZABLE  1
#define DISTRHO_UI_DEFAULT_WIDTH   1040
#define DISTRHO_UI_DEFAULT_HEIGHT  720
#define DISTRHO_UI_FILE_BROWSER    0

#endif
