#include "tl_common.h"
#include "zcl_include.h"

#include "app_main.h"
#include "app_ds18b20.h"

/**********************************************************************
 * 1-Wire bit-bang driver for DS18B20 on TLSR8258
 *
 * Bus is driven via the GPIO output-enable bit: output latch is kept at 0
 * for ever, so
 *      output_en = 1  -> line driven low
 *      output_en = 0  -> line released (external 4.7k pull-up pulls it high)
 * Interrupts are masked only inside a single slot (a few tens of us), so
 * the Zigbee stack keeps its timing.
 *
 * ROM codes are kept as byte arrays (not uint64_t): the project is built
 * with -fpack-struct, and a 64-bit field made the compiler emit unaligned
 * 32-bit loads, which read garbage for every odd element.
 **********************************************************************/

ds_sensor_t ds_sensors[DS_SENSOR_MAX];
int16_t ds_temp_offset[DS_SENSOR_MAX];   /* 0.01 C, see app_ds18b20.h */

#define OW_LOW_TIME_US          480
#define OW_PRESENCE_WAIT_US     70
#define OW_PRESENCE_TAIL_US     410
#define DS_CONVERT_TIME_MS      800
#define DS_CONVERT_PERIOD_MS    2000

static uint8_t search_rom[8];
static uint8_t search_last_disc = 0;
static uint8_t search_last_rom[8];
static uint8_t search_first = 1;

static uint8_t ds_state = 0;
static uint32_t ds_timer = 0;
static uint8_t ds_ready = 0;                /* first read cycle finished */
static uint8_t fail_reported[DS_SENSOR_MAX];

uint8_t ds_is_ready(void)
{
    return ds_ready;
}

enum {
    DS_ST_IDLE = 0,
    DS_ST_CONVERT,
    DS_ST_READ,
};

/* ------------------------------------------------------------------ */
static inline void ow_low(void)     { gpio_set_output_en(OW_PIN, 1); }
static inline void ow_release(void) { gpio_set_output_en(OW_PIN, 0); }
static inline uint8_t ow_level(void){ return gpio_read(OW_PIN) ? 1 : 0; }

void ow_gpio_init(void)
{
    gpio_write(OW_PIN, 0);
    gpio_set_input_en(OW_PIN, 1);
    gpio_set_output_en(OW_PIN, 0);
    gpio_setup_up_down_resistor(OW_PIN, PM_PIN_PULLUP_10K); /* backup pull-up */
}

static uint8_t ow_reset(void)
{
    uint8_t presence;

    drv_disable_irq();
    ow_low();
    sleep_us(OW_LOW_TIME_US);
    ow_release();
    sleep_us(OW_PRESENCE_WAIT_US);
    presence = ow_level();          /* 0 -> at least one device answers */
    drv_enable_irq();
    sleep_us(OW_PRESENCE_TAIL_US);

    return (presence == 0) ? 1 : 0;
}

static void ow_write_bit(uint8_t bit)
{
    if (bit) {
        drv_disable_irq();
        ow_low();
        sleep_us(6);
        ow_release();
        drv_enable_irq();
        sleep_us(64);
    } else {
        drv_disable_irq();
        ow_low();
        sleep_us(60);
        ow_release();
        drv_enable_irq();
        sleep_us(10);
    }
}

static uint8_t ow_read_bit(void)
{
    uint8_t bit;

    drv_disable_irq();
    ow_low();
    sleep_us(2);
    ow_release();
    sleep_us(8);
    bit = ow_level();
    drv_enable_irq();
    sleep_us(55);

    return bit;
}

static void ow_write_byte(uint8_t data)
{
    for (uint8_t i = 0; i < 8; i++) {
        ow_write_bit((data >> i) & 1);
    }
}

static uint8_t ow_read_byte(void)
{
    uint8_t data = 0;

    for (uint8_t i = 0; i < 8; i++) {
        data |= (ow_read_bit() << i);
    }

    return data;
}

static uint8_t ow_crc8(const uint8_t *data, uint8_t len)
{
    uint8_t crc = 0;

    while (len--) {
        uint8_t inbyte = *data++;
        for (uint8_t i = 0; i < 8; i++) {
            if ((crc ^ inbyte) & 0x01) {
                crc = (crc >> 1) ^ 0x8C;
            } else {
                crc >>= 1;
            }
            inbyte >>= 1;
        }
    }

    return crc;
}

/* ------------------------------------------------------------------ */
/* One pass of the standard 1-Wire ROM search (Maxim AN187).
 * Returns 1 and fills out[8] when another device is found. */
static uint8_t ow_search_next(uint8_t out[8])
{
    uint8_t id_bit_number = 1;
    uint8_t last_zero = 0;
    uint8_t rom_byte_number = 0;
    uint8_t rom_byte_mask = 1;
    uint8_t search_result = 0;
    uint8_t id_bit, cmp_id_bit, search_direction;

    if (search_first) {
        memset(search_last_rom, 0, sizeof(search_last_rom));
        search_last_disc = 0;
        search_first = 0;
    }

    if (!ow_reset()) {
        return 0;
    }
    ow_write_byte(0xF0);                /* Search ROM */
    memset(search_rom, 0, sizeof(search_rom));

    do {
        id_bit = ow_read_bit();
        cmp_id_bit = ow_read_bit();

        if (id_bit && cmp_id_bit) {
            break;                          /* no devices on the bus */
        }

        if (id_bit != cmp_id_bit) {
            search_direction = id_bit;
        } else {
            if (id_bit_number < search_last_disc) {
                search_direction = (search_last_rom[rom_byte_number] & rom_byte_mask) ? 1 : 0;
            } else {
                search_direction = (id_bit_number == search_last_disc) ? 1 : 0;
            }
            if (search_direction == 0) {
                last_zero = id_bit_number;
            }
        }

        if (search_direction) {
            search_rom[rom_byte_number] |= rom_byte_mask;
        } else {
            search_rom[rom_byte_number] &= ~rom_byte_mask;
        }

        ow_write_bit(search_direction);

        id_bit_number++;
        rom_byte_mask <<= 1;
        if (rom_byte_mask == 0) {
            rom_byte_number++;
            rom_byte_mask = 1;
        }
    } while (rom_byte_number < 8);

    if (id_bit_number >= 65) {
        memcpy(out, search_rom, 8);
        memcpy(search_last_rom, search_rom, 8);
        search_result = 1;
    }

    search_last_disc = last_zero;
    if (search_last_disc == 0) {
        search_first = 1;                   /* tree walked to the end */
    }

    return search_result;
}

/* ------------------------------------------------------------------ */
/* Slot table: ds_sensors[slot].rom == 0 means the slot is empty.
 * The table is saved in NV (8 x 8 bytes of ROM codes). */
#ifndef NV_ITEM_APP_USER_CFG
#define NV_ITEM_APP_USER_CFG 0x40
#endif

static uint8_t rom_is_empty(const uint8_t *r)
{
    for (uint8_t i = 0; i < 8; i++) {
        if (r[i]) {
            return 0;
        }
    }
    return 1;
}

/* returns slot index + 1 when the ROM is already assigned, 0 otherwise */
static uint8_t rom_slot_find(const uint8_t *r)
{
    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        if (!rom_is_empty(ds_sensors[i].rom) && memcmp(ds_sensors[i].rom, r, 8) == 0) {
            return i + 1;
        }
    }
    return 0;
}

/* Scan the bus, fill roms[] with up to DS_SENSOR_MAX valid DS18B20 codes */
static uint8_t ds_scan_bus(uint8_t roms[][8])
{
    uint8_t rom[8];
    uint8_t count = 0;

    search_first = 1;                       /* restart the tree walk */

    while (count < DS_SENSOR_MAX && ow_search_next(rom)) {
        if (ow_crc8(rom, 7) != rom[7] || rom[0] != 0x28) {
            if (search_first) break;        /* bad read / end of the tree */
            continue;                       /* skip a bad code */
        }
        memcpy(roms[count], rom, 8);
        count++;
        if (search_first) break;            /* whole tree walked */
    }

    return count;
}

static void ds_table_save(void)
{
    uint8_t buf[DS_SENSOR_MAX][8];

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        memcpy(buf[i], ds_sensors[i].rom, 8);
    }
    if (nv_flashWriteNew(1, NV_MODULE_ZCL, NV_ITEM_APP_USER_CFG, sizeof(buf), (uint8_t *)buf) != NV_SUCC) {
        printf("OW: NV save failed\r\n");
    }
}

static void ds_table_load(void)
{
    uint8_t buf[DS_SENSOR_MAX][8];

    memset(ds_sensors, 0, sizeof(ds_sensors));
    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        ds_sensors[i].temp = DS_TEMP_INVALID;
    }
    if (nv_flashReadNew(1, NV_MODULE_ZCL, NV_ITEM_APP_USER_CFG, sizeof(buf), (uint8_t *)buf) == NV_SUCC) {
        for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
            memcpy(ds_sensors[i].rom, buf[i], 8);
        }
    }
}

static void ds_offsets_save(void)
{
    if (nv_flashWriteNew(1, NV_MODULE_ZCL, NV_ITEM_APP_DS_OFFSET,
            sizeof(ds_temp_offset), (uint8_t *)ds_temp_offset) != NV_SUCC) {
        printf("OW: NV offset save failed\r\n");
    }
}

static void ds_offsets_load(void)
{
    if (nv_flashReadNew(1, NV_MODULE_ZCL, NV_ITEM_APP_DS_OFFSET,
            sizeof(ds_temp_offset), (uint8_t *)ds_temp_offset) != NV_SUCC) {
        memset(ds_temp_offset, 0, sizeof(ds_temp_offset));
    }
}

/* Called from app_task(): a ZCL write already changed ds_temp_offset[],
 * here we notice it, store to NV and ask for a fresh temperature report. */
void ds_offsets_task(void)
{
    static int16_t last[DS_SENSOR_MAX];
    static uint8_t started = 0;
    uint8_t changed = 0;

    if (!started) {
        memcpy(last, ds_temp_offset, sizeof(last));
        started = 1;
        return;
    }

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        if (last[i] != ds_temp_offset[i]) {
            last[i] = ds_temp_offset[i];
            app_temp_resync(i);
            changed = 1;
            printf("OW: slot %d offset %d (0.01 C)\r\n", i, ds_temp_offset[i]);
        }
    }
    if (changed) {
        ds_offsets_save();
    }
}

uint8_t ds_learn_slot(uint8_t slot)
{
    uint8_t roms[DS_SENSOR_MAX][8];
    uint8_t found;

    if (slot >= DS_SENSOR_MAX) {
        return 0;
    }

    found = ds_scan_bus(roms);
    printf("OW: learn slot %d, %d device(s) on bus\r\n", slot, found);

    /* 1) the slot's own sensor is still on the bus -> nothing to change */
    if (!rom_is_empty(ds_sensors[slot].rom)) {
        for (uint8_t i = 0; i < found; i++) {
            if (memcmp(roms[i], ds_sensors[slot].rom, 8) == 0) {
                printf("OW: slot %d: same sensor, already linked\r\n", slot);
                return 0;
            }
        }
    }

    /* 2) take the first device that is not linked to any slot */
    for (uint8_t i = 0; i < found; i++) {
        if (!rom_slot_find(roms[i])) {
            memcpy(ds_sensors[slot].rom, roms[i], 8);
            ds_sensors[slot].temp = DS_TEMP_INVALID;
            ds_sensors[slot].valid = 0;
            ds_table_save();
            printf("OW: slot %d <- rom %d.%d.%d.%d.%d.%d.%d.%d\r\n", slot,
                    roms[i][0], roms[i][1], roms[i][2], roms[i][3],
                    roms[i][4], roms[i][5], roms[i][6], roms[i][7]);
            return 1;
        }
    }

    printf("OW: slot %d: no new sensor found\r\n", slot);
    return 0;
}

/* Clear every slot's ROM ID (unlink all sensors). Bound to the 10 s
 * button hold. The empty table is written to NV. */
uint8_t ds_clear_slots(void)
{
    uint8_t n = 0;

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        if (!rom_is_empty(ds_sensors[i].rom)) {
            n++;
        }
        memset(ds_sensors[i].rom, 0, 8);
        ds_sensors[i].temp = DS_TEMP_INVALID;
        ds_sensors[i].valid = 0;
    }
    ds_table_save();
    printf("OW: all slot IDs cleared (%d slot(s) freed)\r\n", n);
    return n;
}

static uint8_t ds_select(const ds_sensor_t *s)
{
    uint8_t pres = ow_reset();

    ow_write_byte(0x55);                    /* Match ROM */
    for (uint8_t i = 0; i < 8; i++) {
        ow_write_byte(s->rom[i]);
    }

    return pres;
}

static void ds_start_convert_all(void)
{
    if (!ow_reset()) {
        return;
    }
    ow_write_byte(0xCC);                    /* Skip ROM */
    ow_write_byte(0x44);                    /* Convert T, all devices in parallel */
}

/* returns 1 on success and writes temperature in 0.01 C to *temp */
static uint8_t ds_read_one(const ds_sensor_t *s, int16_t *temp)
{
    uint8_t sp[9];

    if (!ds_select(s)) {
        return 0;
    }
    ow_write_byte(0xBE);                    /* Read Scratchpad */

    for (uint8_t i = 0; i < 9; i++) {
        sp[i] = ow_read_byte();
    }

    if (ow_crc8(sp, 8) != sp[8]) {
        return 0;                           /* CRC error */
    }

    int16_t raw = (int16_t)((uint16_t)sp[0] | ((uint16_t)sp[1] << 8));
    if (raw == (int16_t)0x0550) {
        /* 85.0 C is the power-on value: conversion did not finish */
        return 0;
    }

    int32_t t = (int32_t)raw * 100 / 16;    /* raw * 0.0625 -> 0.01 C */
    *temp = (int16_t)t;

    return 1;
}

/* ------------------------------------------------------------------ */
void ds_init(void)
{
    uint8_t linked = 0;

    ow_gpio_init();
    ds_table_load();
    ds_offsets_load();
    ds_state = DS_ST_IDLE;
    ds_timer = clock_time();

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        if (!rom_is_empty(ds_sensors[i].rom)) {
            const uint8_t *r = ds_sensors[i].rom;
            linked++;
            printf("OW: slot%d rom %d.%d.%d.%d.%d.%d.%d.%d\r\n", i,
                    r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
        }
    }
    printf("OW: %d slot(s) linked\r\n", linked);
    ds_ready = (linked == 0);               /* nothing to wait for */
}

void ds_task(void)
{
    uint8_t linked = 0;

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        if (!rom_is_empty(ds_sensors[i].rom)) {
            linked++;
        }
    }

    if (linked == 0 && ds_state == DS_ST_IDLE) {
        return;
    }

    switch (ds_state) {
    case DS_ST_IDLE:
        if (clock_time_exceed(ds_timer, DS_CONVERT_PERIOD_MS * 1000)) {
            ds_start_convert_all();
            ds_timer = clock_time();
            ds_state = DS_ST_CONVERT;
        }
        break;

    case DS_ST_CONVERT:
        if (clock_time_exceed(ds_timer, DS_CONVERT_TIME_MS * 1000)) {
            ds_state = DS_ST_READ;
        }
        break;

    case DS_ST_READ:
        for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
            int16_t temp = 0;
            uint8_t ok;

            if (rom_is_empty(ds_sensors[i].rom)) {
                if (ds_sensors[i].valid) {
                    printf("DS%d: sensor unlinked\r\n", i);
                }
                ds_sensors[i].valid = 0;
                ds_sensors[i].temp = DS_TEMP_INVALID;
                continue;
            }

            ok = ds_read_one(&ds_sensors[i], &temp);
            if (!ok) {
                ok = ds_read_one(&ds_sensors[i], &temp);    /* retry once */
            }
            if (ok) {
                fail_reported[i] = 0;
                ds_sensors[i].temp = temp;
                if (!ds_sensors[i].valid) {
                    const uint8_t *r = ds_sensors[i].rom;
                    printf("DS%d id %d.%d.%d.%d.%d.%d.%d.%d: OK %d.%d C\r\n", i,
                            r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7],
                            temp / 100, (temp < 0 ? -temp : temp) % 100);
                }
                ds_sensors[i].valid = 1;
            } else {
                if (ds_sensors[i].valid) {
                    printf("DS%d: read FAIL\r\n", i);
                } else if (!fail_reported[i]) {
                    printf("DS%d: no answer\r\n", i);
                    fail_reported[i] = 1;
                }
                ds_sensors[i].valid = 0;
                ds_sensors[i].temp = DS_TEMP_INVALID;
            }
        }
        ds_timer = clock_time();
        ds_state = DS_ST_IDLE;
        ds_ready = 1;
        break;

    default:
        ds_state = DS_ST_IDLE;
        break;
    }
}
