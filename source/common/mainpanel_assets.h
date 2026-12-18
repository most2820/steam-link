#pragma once
#include <stddef.h>

typedef struct sl_mp_asset {
    const unsigned char *pixels;
    size_t bytes;
    int width, height;
} sl_mp_asset;

/* Order matches the icon table in tools/compile-mainpanel.py. */
enum {
    SL_MP_PLAY,
    SL_MP_SETTINGS,
    SL_MP_SETTINGS_HOVER,
    SL_MP_HELP,
    SL_MP_HELP_HOVER,
    SL_MP_COMPUTER,
    SL_MP_GAMEPAD,
    SL_MP_STEAM,
    SL_MP_NETWORK,
    SL_MP_READY,
    SL_MP_COUNT
};

extern const sl_mp_asset nsl_mainpanel_icons[SL_MP_COUNT];
