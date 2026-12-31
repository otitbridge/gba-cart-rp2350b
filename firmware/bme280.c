#include "weather.h"
#include "pico/stdlib.h"
#include "hardware/i2c.h"

enum { SDA = 16, SCL = 17, TIMEOUT_US = 10000 };
static uint8_t address;

static bool read_regs(uint8_t reg, uint8_t *data, int count) {
    return i2c_write_timeout_us(i2c0, address, &reg, 1, true, TIMEOUT_US) == 1 &&
           i2c_read_timeout_us(i2c0, address, data, count, false, TIMEOUT_US) == count;
}

static bool write_reg(uint8_t reg, uint8_t value) {
    uint8_t data[] = {reg, value};
    return i2c_write_timeout_us(i2c0, address, data, 2, false, TIMEOUT_US) == 2;
}

static int le16(const uint8_t *data) {
    return data[0] | (data[1] << 8);
}

static int adc20(const uint8_t *data) {
    return (data[0] << 12) | (data[1] << 4) | (data[2] >> 4);
}

// Bosch BME280 datasheet, sections 4.2.2 and 8.1. Indices match dig_T1 etc.
static double t[4], p[10], h[7];

static bool calibrate(void) {
    uint8_t a[26], b[7];
    if (!read_regs(0x88, a, sizeof a) || !read_regs(0xe1, b, sizeof b))
        return false;
    t[1] = le16(a);
    t[2] = (int16_t)le16(a + 2);
    t[3] = (int16_t)le16(a + 4);
    p[1] = le16(a + 6);
    for (int i = 2; i <= 9; ++i)
        p[i] = (int16_t)le16(a + 4 + 2 * i);
    h[1] = a[25];
    h[2] = (int16_t)le16(b);
    h[3] = b[2];
    h[4] = (int8_t)b[3] * 16 + (b[4] & 15);
    h[5] = (int8_t)b[5] * 16 + (b[4] >> 4);
    h[6] = (int8_t)b[6];
    return p[1] != 0 && p[1] != 65535 && t[1] != 0 && h[2] != 0;
}

static bool sample(BmeReading *frame) {
    // Humidity must be configured before ctrl_meas. Forced mode, 1x each.
    if (!write_reg(0xf2, 1) || !write_reg(0xf4, 0x25))
        return false;
    sleep_ms(15);
    uint8_t raw[8], status;
    if (!read_regs(0xf3, &status, 1) || (status & 9) ||
        !read_regs(0xf7, raw, sizeof raw))
        return false;
    int temp = adc20(raw + 3);
    int press = adc20(raw);
    int hum = raw[6] * 256 + raw[7];
    if (temp == 0x80000 || press == 0x80000 || hum == 0x8000)
        return false;

    double delta = temp / 131072.0 - t[1] / 8192.0;
    double fine = 8 * delta * t[2] + delta * delta * t[3];
    double x = fine / 2 - 64000;
    double offset = x * x * p[6] / 131072 + x * p[5] / 2 + p[4] * 65536;
    double correction = (p[3] * x * x / 524288 + p[2] * x) / 524288;
    double scale = (1 + correction / 32768) * p[1];
    if (scale == 0)
        return false;
    double pa = (1048576 - press - offset / 4096) * 6250 / scale;
    pa += (p[9] * pa * pa / 2147483648.0 + p[8] * pa / 32768 + p[7]) / 16;

    double y = fine - 76800;
    double rh = (hum - h[4] * 64 - h[5] * y / 16384) * h[2] / 65536 *
                (1 + h[6] * y / 67108864 * (1 + h[3] * y / 67108864));
    rh *= 1 - h[1] * rh / 524288;
    if (rh < 0) rh = 0;
    if (rh > 100) rh = 100;
    double celsius = fine / 5120;
    if (celsius < -40 || celsius > 85 || pa < 30000 || pa > 110000)
        return false;
    frame->temperature = celsius;
    frame->humidity = rh;
    frame->pressure = pa / 100;
    frame->address = address;
    return true;
}

void bme280_init(void) {
    i2c_init(i2c0, 100000);
    gpio_set_function(SDA, GPIO_FUNC_I2C);
    gpio_set_function(SCL, GPIO_FUNC_I2C);
    gpio_pull_up(SDA);
    gpio_pull_up(SCL);
}

bool bme280_read(BmeReading *frame) {
    if (!address) {
        for (address = 0x76; address <= 0x77; ++address) {
            uint8_t id;
            if (read_regs(0xd0, &id, 1) && id == 0x60 && calibrate())
                break;
        }
    }
    if (address <= 0x77 && sample(frame))
        return true;
    address = 0;
    return false;
}
