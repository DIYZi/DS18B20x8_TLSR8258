#ifndef SRC_INCLUDE_APP_DS18B20_H_
#define SRC_INCLUDE_APP_DS18B20_H_

#include "tl_common.h"

/* 1-Wire bus pin (E180-Z5812SP dev board: PC0 is free, not used by
 * buttons (PC1/PC4), UART (PD7/PA0), LEDs (PB4..PB7), SWS or RST). */
#define OW_PIN                  GPIO_PC0

#define DS_SENSOR_MAX           8

/* Zigbee endpoint layout (one DS18B20 slot = one temperature endpoint
 * + one On/Off "link sensor" switch endpoint):
 *   slot 0: EP1 = Temperature (together with Basic), EP2 = switch
 *   slot 1: EP3 = Temperature, EP4 = switch
 *   ...
 *   slot 7: EP15 = Temperature, EP16 = switch
 */
#define DS_TEMP_EP(slot)        (1 + 2 * (slot))    /* 1,3,5,...,15 */
#define DS_SW_EP(slot)          (2 + 2 * (slot))    /* 2,4,6,...,16 */
#define DS_EP_LAST              DS_SW_EP(DS_SENSOR_MAX - 1)

/* Value reported for an endpoint whose sensor is not linked (empty slot)
 * or does not answer: -273.15 C -> clearly visible alarm value. */
#define DS_TEMP_INVALID         ((int16_t)-27315)

/* NOTE: the project is built with -fpack-struct, so the struct is kept
 * 4-byte aligned (12 bytes) and the ROM is stored as bytes: a 64-bit
 * field inside a packed struct led to unaligned 32-bit loads that read
 * garbage on TLSR8258 (only the aligned entries 0 and 4 worked).
 *
 * ds_sensors[i] is SLOT i (temperature endpoint DS_TEMP_EP(i),
 * switch endpoint DS_SW_EP(i)).
 * rom[8] all zero -> slot is empty (no sensor linked yet).
 * The ROM table is stored in NV (NV_ITEM_APP_USER_CFG) and edited only
 * by ds_learn_slot() (triggered by the On/Off "link" switch). */
typedef struct {
    uint8_t     rom[8];     /* 64-bit ROM code (family + serial + CRC)   */
    int16_t     temp;       /* temperature in 0.01 C, DS_TEMP_INVALID    */
    uint8_t     valid;
    uint8_t     pad;
} ds_sensor_t;

extern ds_sensor_t ds_sensors[DS_SENSOR_MAX];

void ds_init(void);
void ds_task(void);

/* 1 when the first read cycle after boot is finished (or nothing linked) */
uint8_t ds_is_ready(void);

/* Link the first bus device that is not assigned to any slot to 'slot'.
 * Returns 1 when the slot ROM was changed, 0 when nothing changed. */
uint8_t ds_learn_slot(uint8_t slot);
/* Forget every linked slot (ROM table zeroed + saved to NV) */
uint8_t ds_clear_slots(void);

/* Per-slot temperature offset in 0.01 C (added to the reported value).
 * Written by ZCL (attribute 0xF001 on msTemperatureMeasurement) and kept in NV. */
extern int16_t ds_temp_offset[DS_SENSOR_MAX];

/* Watch ds_temp_offset[] for ZCL writes: save NV + resync the temperature report */
void ds_offsets_task(void);

/* Refresh the ZCL ROM-text strings (cluster 0xFC00) from ds_sensors[].rom */
void app_rom_strings_update(void);

#endif /* SRC_INCLUDE_APP_DS18B20_H_ */
