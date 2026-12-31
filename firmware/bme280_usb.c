#include <stdio.h>
#include "pico/stdlib.h"
#include "weather.h"

int main(void) {
    stdio_init_all();
    bme280_init();
    while (true) {
        absolute_time_t next = make_timeout_time_ms(1000);
        BmeReading reading;
        if (bme280_read(&reading)) {
            printf("BME280 addr=0x%02x id=0x60 t_ms=%lu T=%.2f C RH=%.2f %% P=%.2f hPa\n",
                   reading.address, (unsigned long)to_ms_since_boot(get_absolute_time()),
                   reading.temperature, reading.humidity, reading.pressure);
        } else {
            puts("BME280 measurement failed at 0x76/0x77, retrying");
        }
        sleep_until(next);
    }
}
