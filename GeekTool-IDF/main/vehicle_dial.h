#pragma once

#include "lvgl.h"

typedef enum {
    VEHICLE_MOTO,
    VEHICLE_AUTO,
    VEHICLE_HORIZON,
    VEHICLE_DIAL_COUNT,
} vehicle_dial_t;

typedef struct {
    bool available;
    unsigned speed;
    unsigned rpm;
    const char *gear;
    unsigned trip_tenths_km;
    unsigned coolant_c;
    int roll_deg;
    int pitch_deg;
} vehicle_readings_t;

void vehicle_dial_draw(lv_layer_t *layer, vehicle_dial_t dial, const vehicle_readings_t *values);
