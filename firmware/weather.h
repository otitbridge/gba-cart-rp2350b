#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { WEATHER_OFFSET = 0x3f000, WEATHER_OK = 0xb280, WEATHER_ERROR = 0xb281 };

typedef struct {
    uint16_t sequence, status;
    int16_t temperature; // hundredths of a degree Celsius
    uint16_t humidity;   // hundredths of a percent
    uint16_t pressure;   // tenths of a hPa
    uint16_t checksum;
} WeatherFrame;

static inline uint16_t weather_checksum(const WeatherFrame *f) {
    return f->sequence ^ f->status ^ f->temperature ^ f->humidity ^ f->pressure;
}

typedef struct {
    double temperature, humidity, pressure;
    uint8_t address;
} BmeReading;

void bme280_init(void);
bool bme280_read(BmeReading *frame);
