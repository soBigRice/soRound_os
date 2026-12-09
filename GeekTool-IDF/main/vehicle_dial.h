#pragma once

#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    VEHICLE_MOTO,
    VEHICLE_AUTO,
    VEHICLE_HORIZON,
    VEHICLE_GFORCE,
    VEHICLE_LEAN,
    VEHICLE_DIAL_COUNT,
} vehicle_dial_t;

typedef enum {
    VEHICLE_SKIN_GT,
    VEHICLE_SKIN_MONO,
    VEHICLE_SKIN_HUD,
    VEHICLE_SKIN_COUNT,
} vehicle_skin_t;

typedef struct {
    uint32_t bg, ring, card_bg, card_border;
    uint32_t txt, muted, dock_bg, dock_border;
    uint32_t moto_low, moto_mid, moto_red, moto_off, moto_red_off;
    uint32_t moto_gear_bg, moto_gear_border, moto_gear_txt;
    uint32_t auto_track, auto_tick, auto_major, auto_red, auto_sweep;
    uint32_t auto_needle, auto_needle_core, auto_accent;
    uint32_t hor_sky, hor_ground, hor_line, hor_ladder, hor_wing, hor_accent, hor_roll_arc;
    uint32_t live, warn, gold;
    uint32_t menu_accents[VEHICLE_DIAL_COUNT];
} vehicle_theme_t;

#define VEHICLE_GFORCE_TRAIL_MAX 14

typedef struct {
    float x, y;
} vehicle_g_point_t;

typedef struct {
    bool available;
    unsigned speed;
    unsigned rpm;
    const char *gear;
    unsigned trip_tenths_km;
    unsigned coolant_c;
    int roll_deg;
    int pitch_deg;
    // Live IMU G-Force & Lean Angle fields
    float lat_g;
    float long_g;
    float peak_g;
    vehicle_g_point_t trail[VEHICLE_GFORCE_TRAIL_MAX];
    unsigned trail_count;
    int lean_deg;
    int max_left_deg;
    int max_right_deg;
} vehicle_readings_t;

const vehicle_theme_t *vehicle_theme_get(vehicle_skin_t skin);
void vehicle_dial_draw(lv_layer_t *layer, vehicle_dial_t dial, vehicle_skin_t skin,
                       const vehicle_readings_t *values);
void vehicle_menu_badge_draw(lv_layer_t *layer, int cx, int cy, vehicle_dial_t dial,
                             vehicle_skin_t skin);
