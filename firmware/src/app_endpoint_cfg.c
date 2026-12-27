#include "tl_common.h"
#include "zcl_include.h"

#include "app_main.h"
#include "app_ds18b20.h"

/**********************************************************************
 * DS18B20 ROM code as a text attribute (custom cluster 0xFC00)
 *
 * One read-only CHAR_STR attribute per temperature endpoint:
 * byte 0 = length, then the text, e.g. "28-49-78-49-F6-FE-3C-D9".
 * A slot with no sensor linked sends an empty string (length 0).
 **********************************************************************/
#define ZCL_CLUSTER_DS18B20_ROM     0xFC00
#define ZCL_ATTRID_DS18B20_ROM      0x0000

/* Temperature offset attribute on msTemperatureMeasurement (same ID as
 * Slacky-DIY TS0201 firmware): INT16, 0.01 C steps, read/write. */
#define ZCL_ATTRID_DS18B20_OFFSET   0xF001

uint8_t g_tempRomStr[DS_SENSOR_MAX][24];

static const char _rom_hex[] = "0123456789ABCDEF";

static void rom_to_text(const uint8_t *rom, uint8_t *dst)
{
    uint8_t i, p = 1, empty = 1;

    for (i = 0; i < 8; i++) {
        if (rom[i]) { empty = 0; break; }
    }
    if (empty) {
        /* slot has no sensor: show a placeholder ID instead of an empty string */
        static const char empty_rom[] = "28-00-00-00-00-00-00-00";
        dst[0] = 23;
        memcpy(&dst[1], empty_rom, 23);
        return;
    }
    for (i = 0; i < 8; i++) {
        dst[p++] = _rom_hex[rom[i] >> 4];
        dst[p++] = _rom_hex[rom[i] & 0x0F];
        if (i < 7) dst[p++] = '-';
    }
    dst[0] = p - 1;                     /* 23 chars */
}

static void rom_send_report(uint8_t slot)
{
    epInfo_t dstEpInfo;
    TL_SETSTRUCTCONTENT(dstEpInfo, 0);

    dstEpInfo.profileId = HA_PROFILE_ID;
    dstEpInfo.dstAddrMode = APS_SHORT_DSTADDR_WITHEP;
    dstEpInfo.dstAddr.shortAddr = 0x0000;               /* coordinator */
    dstEpInfo.dstEp = APP_ENDPOINT1;

    zcl_sendReportCmd(DS_TEMP_EP(slot), &dstEpInfo, TRUE, ZCL_FRAME_SERVER_CLIENT_DIR,
            ZCL_CLUSTER_DS18B20_ROM, ZCL_ATTRID_DS18B20_ROM, ZCL_DATA_TYPE_CHAR_STR,
            (uint8_t *)g_tempRomStr[slot]);
    app_report_led_flash();
}

void app_rom_strings_update(void)
{
    static uint8_t last[DS_SENSOR_MAX][8];
    static uint8_t first = 1;

    if (first) {
        memset(last, 0xFF, sizeof(last));   /* force build + report on the first pass */
        first = 0;
    }

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        if (memcmp(last[i], ds_sensors[i].rom, 8) == 0) continue;
        rom_to_text(ds_sensors[i].rom, g_tempRomStr[i]);
        if (zb_isDeviceJoinedNwk()) {
            memcpy(last[i], ds_sensors[i].rom, 8);
            rom_send_report(i);     /* push the new ROM text to Z2M at once */
        }
    }
}

static status_t zcl_ds18b20_rom_register(u8 endpoint, u16 manuCode, u8 attrNum,
        const zclAttrInfo_t attrTbl[], cluster_forAppCb_t cb)
{
    return zcl_registerCluster(endpoint, ZCL_CLUSTER_DS18B20_ROM, manuCode, attrNum, attrTbl, NULL, cb);
}

#ifndef ZCL_BASIC_MFG_NAME
#define ZCL_BASIC_MFG_NAME          {6,'T','E','L','I','N','K'}
#endif
#ifndef ZCL_BASIC_MODEL_ID
#define ZCL_BASIC_MODEL_ID          {8,'T','L','S','R','8','2','x','x'}
#endif
#ifndef ZCL_BASIC_SW_BUILD_ID
#define ZCL_BASIC_SW_BUILD_ID       {10,'0','1','2','2','0','5','2','0','1','7'}
#endif

/**********************************************************************
 * Endpoint layout:
 *
 *   EP 1 : Basic (device info) + Temperature of sensor slot 0
 *   EP 2 : On/Off "link sensor" switch for slot 0
 *   EP 3 : Temperature of slot 1
 *   EP 4 : On/Off switch for slot 1
 *   ...
 *   EP 15: Temperature of slot 7
 *   EP 16: On/Off switch for slot 7
 **********************************************************************/

/**
 *  @brief Definition for Incoming cluster / Sever Cluster of EP1
 */
const uint16_t app_ep1_inClusterList[] =
{
    ZCL_CLUSTER_GEN_BASIC,
    ZCL_CLUSTER_MS_TEMPERATURE_MEASUREMENT,     /* sensor slot 0 */
    ZCL_CLUSTER_DS18B20_ROM,                    /* slot 0 ROM text */
#ifdef ZCL_POLL_CTRL
    ZCL_CLUSTER_GEN_POLL_CONTROL,
#endif
};

/**
 *  @brief Definition for Outgoing cluster / Client Cluster of EP1
 */
const uint16_t app_ep1_outClusterList[] =
{
#ifdef ZCL_OTA
    ZCL_CLUSTER_OTA,
#endif
#ifdef ZCL_ZLL_COMMISSIONING
    ZCL_CLUSTER_TOUCHLINK_COMMISSIONING,
#endif
};

/**
 *  @brief Definition for Server cluster number and Client cluster number
 */
#define APP_EP1_IN_CLUSTER_NUM   (sizeof(app_ep1_inClusterList)/sizeof(app_ep1_inClusterList[0]))
#define APP_EP1_OUT_CLUSTER_NUM  (sizeof(app_ep1_outClusterList)/sizeof(app_ep1_outClusterList[0]))


/**
 *  @brief Definition for simple description for HA profile
 */
const af_simple_descriptor_t app_ep1Desc = {
    HA_PROFILE_ID,                          /* Application profile identifier */
    HA_DEV_TEMPERATURE_SENSOR,              /* Application device identifier */
    APP_ENDPOINT1,                          /* Endpoint */
    2,                                      /* Application device version */
    0,                                      /* Reserved */
    APP_EP1_IN_CLUSTER_NUM,                 /* Application input cluster count */
    APP_EP1_OUT_CLUSTER_NUM,                /* Application output cluster count */
    (uint16_t *)app_ep1_inClusterList,      /* Application input cluster list */
    (uint16_t *)app_ep1_outClusterList,     /* Application output cluster list */
};


/* Basic */
zcl_basicAttr_t g_zcl_basicAttrs =
{
    .zclVersion     = 0x03,
    .appVersion     = APP_RELEASE,
    .stackVersion   = (STACK_RELEASE|STACK_BUILD),
    .hwVersion      = HW_VERSION,
    .manuName       = ZCL_BASIC_MFG_NAME,
    .modelId        = ZCL_BASIC_MODEL_ID,
    .dateCode       = ZCL_BASIC_DATE_CODE,
    .powerSource    = POWER_SOURCE_MAINS_1_PHASE,
    .swBuildId      = ZCL_BASIC_SW_BUILD_ID,
    .deviceEnable   = TRUE,
};

const zclAttrInfo_t basic_attrTbl[] =
{
    { ZCL_ATTRID_BASIC_ZCL_VER,             ZCL_DATA_TYPE_UINT8,    ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_basicAttrs.zclVersion},
    { ZCL_ATTRID_BASIC_APP_VER,             ZCL_DATA_TYPE_UINT8,    ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_basicAttrs.appVersion},
    { ZCL_ATTRID_BASIC_STACK_VER,           ZCL_DATA_TYPE_UINT8,    ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_basicAttrs.stackVersion},
    { ZCL_ATTRID_BASIC_HW_VER,              ZCL_DATA_TYPE_UINT8,    ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_basicAttrs.hwVersion},
    { ZCL_ATTRID_BASIC_MFR_NAME,            ZCL_DATA_TYPE_CHAR_STR, ACCESS_CONTROL_READ,                        (uint8_t*)g_zcl_basicAttrs.manuName},
    { ZCL_ATTRID_BASIC_MODEL_ID,            ZCL_DATA_TYPE_CHAR_STR, ACCESS_CONTROL_READ,                        (uint8_t*)g_zcl_basicAttrs.modelId},
    { ZCL_ATTRID_BASIC_DATE_CODE,           ZCL_DATA_TYPE_CHAR_STR, ACCESS_CONTROL_READ,                        (uint8_t*)g_zcl_basicAttrs.dateCode},
    { ZCL_ATTRID_BASIC_POWER_SOURCE,        ZCL_DATA_TYPE_ENUM8,    ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_basicAttrs.powerSource},
    { ZCL_ATTRID_BASIC_DEV_ENABLED,         ZCL_DATA_TYPE_BOOLEAN,  ACCESS_CONTROL_READ | ACCESS_CONTROL_WRITE, (uint8_t*)&g_zcl_basicAttrs.deviceEnable},
    { ZCL_ATTRID_BASIC_SW_BUILD_ID,         ZCL_DATA_TYPE_CHAR_STR, ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_basicAttrs.swBuildId},

    { ZCL_ATTRID_GLOBAL_CLUSTER_REVISION,   ZCL_DATA_TYPE_UINT16,   ACCESS_CONTROL_READ,                        (uint8_t*)&zcl_attr_global_clusterRevision},

};

#define ZCL_BASIC_ATTR_NUM       sizeof(basic_attrTbl) / sizeof(zclAttrInfo_t)


/* Identify (attributes only; the cluster itself is not registered) */
zcl_identifyAttr_t g_zcl_identifyAttrs =
{
    .identifyTime   = 0x0000,
};

const zclAttrInfo_t identify_attrTbl[] =
{
    { ZCL_ATTRID_IDENTIFY_TIME,             ZCL_DATA_TYPE_UINT16,   ACCESS_CONTROL_READ | ACCESS_CONTROL_WRITE, (uint8_t*)&g_zcl_identifyAttrs.identifyTime },

    { ZCL_ATTRID_GLOBAL_CLUSTER_REVISION,   ZCL_DATA_TYPE_UINT16,   ACCESS_CONTROL_READ,                        (uint8_t*)&zcl_attr_global_clusterRevision},
};

#define ZCL_IDENTIFY_ATTR_NUM           sizeof(identify_attrTbl) / sizeof(zclAttrInfo_t)

/* power */
zcl_powerAttr_t g_zcl_powerAttrs =
{
    .batteryVoltage    = 30,   //in 100 mV units, 0xff - unknown
    .batteryPercentage = 0x64, //in 0,5% units, 0xff - unknown
};

const zclAttrInfo_t powerCfg_attrTbl[] =
{
    { ZCL_ATTRID_BATTERY_VOLTAGE,              ZCL_DATA_TYPE_UINT8,    ACCESS_CONTROL_READ | ACCESS_CONTROL_REPORTABLE, (uint8_t*)&g_zcl_powerAttrs.batteryVoltage},
    { ZCL_ATTRID_BATTERY_PERCENTAGE_REMAINING, ZCL_DATA_TYPE_UINT8,    ACCESS_CONTROL_READ | ACCESS_CONTROL_REPORTABLE, (uint8_t*)&g_zcl_powerAttrs.batteryPercentage},

    { ZCL_ATTRID_GLOBAL_CLUSTER_REVISION,   ZCL_DATA_TYPE_UINT16,   ACCESS_CONTROL_READ,                        (uint8_t*)&zcl_attr_global_clusterRevision},
};

#define ZCL_POWER_CFG_ATTR_NUM       sizeof(powerCfg_attrTbl) / sizeof(zclAttrInfo_t)



#ifdef ZCL_POLL_CTRL
/* Poll Control */
zcl_pollCtrlAttr_t g_zcl_pollCtrlAttrs =
{
    .chkInInterval          = 0x3840,
    .longPollInterval       = 0x14,
    .shortPollInterval      = 0x02,
    .fastPollTimeout        = 0x28,
    .chkInIntervalMin       = 0x00,
    .longPollIntervalMin    = 0x00,
    .fastPollTimeoutMax     = 0x00,
};

const zclAttrInfo_t pollCtrl_attrTbl[] =
{
    { ZCL_ATTRID_CHK_IN_INTERVAL,       ZCL_DATA_TYPE_UINT32, ACCESS_CONTROL_READ | ACCESS_CONTROL_WRITE, (uint8_t*)&g_zcl_pollCtrlAttrs.chkInInterval },
    { ZCL_ATTRID_LONG_POLL_INTERVAL,    ZCL_DATA_TYPE_UINT32, ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_pollCtrlAttrs.longPollInterval },
    { ZCL_ATTRID_SHORT_POLL_INTERVAL,   ZCL_DATA_TYPE_UINT16, ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_pollCtrlAttrs.shortPollInterval },
    { ZCL_ATTRID_FAST_POLL_TIMEOUT,     ZCL_DATA_TYPE_UINT16, ACCESS_CONTROL_READ | ACCESS_CONTROL_WRITE, (uint8_t*)&g_zcl_pollCtrlAttrs.fastPollTimeout },
    { ZCL_ATTRID_CHK_IN_INTERVAL_MIN,   ZCL_DATA_TYPE_UINT32, ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_pollCtrlAttrs.chkInIntervalMin},
    { ZCL_ATTRID_LONG_POLL_INTERVAL_MIN,ZCL_DATA_TYPE_UINT32, ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_pollCtrlAttrs.longPollIntervalMin },
    { ZCL_ATTRID_FAST_POLL_TIMEOUT_MAX, ZCL_DATA_TYPE_UINT16, ACCESS_CONTROL_READ,                        (uint8_t*)&g_zcl_pollCtrlAttrs.fastPollTimeoutMax},

    { ZCL_ATTRID_GLOBAL_CLUSTER_REVISION, ZCL_DATA_TYPE_UINT16,  ACCESS_CONTROL_READ,                     (uint8_t*)&zcl_attr_global_clusterRevision},
};

#define ZCL_POLLCTRL_ATTR_NUM           sizeof(pollCtrl_attrTbl) / sizeof(zclAttrInfo_t)
#endif


/**********************************************************************
 * Temperature Measurement attributes, one set per sensor slot
 **********************************************************************/

zcl_tempAttr_t g_zcl_tempAttrs[DS_SENSOR_MAX] = {
    [0 ... DS_SENSOR_MAX - 1] = {
        .measuredValue    = 0x8000,     /* unknown */
        .minMeasuredValue = -5500,      /* DS18B20 range: -55 C */
        .maxMeasuredValue = 12500,      /* +125 C */
    },
};

#define TEMP_ATTR_TBL(n) { \
    { ZCL_TEMPERATURE_MEASUREMENT_ATTRID_MEASUREDVALUE,    ZCL_DATA_TYPE_INT16, ACCESS_CONTROL_READ | ACCESS_CONTROL_REPORTABLE, (uint8_t*)&g_zcl_tempAttrs[n].measuredValue }, \
    { ZCL_TEMPERATURE_MEASUREMENT_ATTRID_MINMEASUREDVALUE, ZCL_DATA_TYPE_INT16, ACCESS_CONTROL_READ, (uint8_t*)&g_zcl_tempAttrs[n].minMeasuredValue }, \
    { ZCL_TEMPERATURE_MEASUREMENT_ATTRID_MAXMEASUREDVALUE, ZCL_DATA_TYPE_INT16, ACCESS_CONTROL_READ, (uint8_t*)&g_zcl_tempAttrs[n].maxMeasuredValue }, \
    { ZCL_ATTRID_DS18B20_ROM, ZCL_DATA_TYPE_CHAR_STR, ACCESS_CONTROL_READ, (uint8_t*)g_tempRomStr[n] }, \
    { ZCL_ATTRID_DS18B20_OFFSET, ZCL_DATA_TYPE_INT16, ACCESS_CONTROL_READ | ACCESS_CONTROL_WRITE, (uint8_t*)&ds_temp_offset[n] }, \
    { ZCL_ATTRID_GLOBAL_CLUSTER_REVISION, ZCL_DATA_TYPE_UINT16, ACCESS_CONTROL_READ, (uint8_t*)&zcl_attr_global_clusterRevision }, \
}

#define TEMP_ATTR_NUM   (6)

const zclAttrInfo_t temp_attrTbl_0[] = TEMP_ATTR_TBL(0);
const zclAttrInfo_t temp_attrTbl_1[] = TEMP_ATTR_TBL(1);
const zclAttrInfo_t temp_attrTbl_2[] = TEMP_ATTR_TBL(2);
const zclAttrInfo_t temp_attrTbl_3[] = TEMP_ATTR_TBL(3);
const zclAttrInfo_t temp_attrTbl_4[] = TEMP_ATTR_TBL(4);
const zclAttrInfo_t temp_attrTbl_5[] = TEMP_ATTR_TBL(5);
const zclAttrInfo_t temp_attrTbl_6[] = TEMP_ATTR_TBL(6);
const zclAttrInfo_t temp_attrTbl_7[] = TEMP_ATTR_TBL(7);

/* ROM text attribute of the custom cluster 0xFC00, one table per slot */
#define ROM_ATTR_TBL(n) { \
    { ZCL_ATTRID_DS18B20_ROM, ZCL_DATA_TYPE_CHAR_STR, ACCESS_CONTROL_READ, (uint8_t*)g_tempRomStr[n] }, \
}

const zclAttrInfo_t rom_attrTbl_0[] = ROM_ATTR_TBL(0);
const zclAttrInfo_t rom_attrTbl_1[] = ROM_ATTR_TBL(1);
const zclAttrInfo_t rom_attrTbl_2[] = ROM_ATTR_TBL(2);
const zclAttrInfo_t rom_attrTbl_3[] = ROM_ATTR_TBL(3);
const zclAttrInfo_t rom_attrTbl_4[] = ROM_ATTR_TBL(4);
const zclAttrInfo_t rom_attrTbl_5[] = ROM_ATTR_TBL(5);
const zclAttrInfo_t rom_attrTbl_6[] = ROM_ATTR_TBL(6);
const zclAttrInfo_t rom_attrTbl_7[] = ROM_ATTR_TBL(7);


/**********************************************************************
 * On/Off "link sensor" switch attributes, one set per sensor slot
 * (switch ON -> scan the 1-Wire bus and link a new sensor to the slot;
 *  the firmware turns the switch OFF by itself afterwards)
 **********************************************************************/

zcl_onOffSlot_t g_zcl_onOffAttrs[DS_SENSOR_MAX];

#define ONOFF_ATTR_TBL(n) { \
    { ZCL_ATTRID_ONOFF, ZCL_DATA_TYPE_BOOLEAN, ACCESS_CONTROL_READ | ACCESS_CONTROL_WRITE | ACCESS_CONTROL_REPORTABLE, (uint8_t*)&g_zcl_onOffAttrs[n].onOff }, \
    { ZCL_ATTRID_GLOBAL_CLUSTER_REVISION, ZCL_DATA_TYPE_UINT16, ACCESS_CONTROL_READ, (uint8_t*)&zcl_attr_global_clusterRevision }, \
}

#define ONOFF_ATTR_NUM   (2)

const zclAttrInfo_t onoff_attrTbl_0[] = ONOFF_ATTR_TBL(0);
const zclAttrInfo_t onoff_attrTbl_1[] = ONOFF_ATTR_TBL(1);
const zclAttrInfo_t onoff_attrTbl_2[] = ONOFF_ATTR_TBL(2);
const zclAttrInfo_t onoff_attrTbl_3[] = ONOFF_ATTR_TBL(3);
const zclAttrInfo_t onoff_attrTbl_4[] = ONOFF_ATTR_TBL(4);
const zclAttrInfo_t onoff_attrTbl_5[] = ONOFF_ATTR_TBL(5);
const zclAttrInfo_t onoff_attrTbl_6[] = ONOFF_ATTR_TBL(6);
const zclAttrInfo_t onoff_attrTbl_7[] = ONOFF_ATTR_TBL(7);


/**********************************************************************
 * EP1 ZCL cluster list: Basic + Temperature of slot 0
 **********************************************************************/
const zcl_specClusterInfo_t g_appEp1ClusterList[] =
{
    {ZCL_CLUSTER_GEN_BASIC,         MANUFACTURER_CODE_NONE, ZCL_BASIC_ATTR_NUM,     basic_attrTbl,      zcl_basic_register,     app_basicCb},
    {ZCL_CLUSTER_MS_TEMPERATURE_MEASUREMENT, MANUFACTURER_CODE_NONE, TEMP_ATTR_NUM, temp_attrTbl_0, zcl_temperature_measurement_register, NULL},
    {ZCL_CLUSTER_DS18B20_ROM,        MANUFACTURER_CODE_NONE, 1,            rom_attrTbl_0,  zcl_ds18b20_rom_register, NULL},
#ifdef ZCL_POLL_CTRL
    {ZCL_CLUSTER_GEN_POLL_CONTROL,  MANUFACTURER_CODE_NONE, ZCL_POLLCTRL_ATTR_NUM,  pollCtrl_attrTbl,   zcl_pollCtrl_register,  app_pollCtrlCb},
#endif
};

uint8_t APP_EP1_CB_CLUSTER_NUM = (sizeof(g_appEp1ClusterList)/sizeof(g_appEp1ClusterList[0]));


/**********************************************************************
 * Endpoint descriptors and cluster lists
 **********************************************************************/

const uint16_t temp_ep_inClusterList[] = {
    ZCL_CLUSTER_MS_TEMPERATURE_MEASUREMENT,
    ZCL_CLUSTER_DS18B20_ROM,
};

const uint16_t sw_ep_inClusterList[] = {
    ZCL_CLUSTER_GEN_ON_OFF,
};

#define TEMP_EP_DESC(slot) { \
    HA_PROFILE_ID, \
    HA_DEV_TEMPERATURE_SENSOR, \
    DS_TEMP_EP(slot), \
    2, \
    0, \
    1, \
    0, \
    (uint16_t *)temp_ep_inClusterList, \
    NULL, \
}

#define SW_EP_DESC(slot) { \
    HA_PROFILE_ID, \
    HA_DEV_ONOFF_SWITCH, \
    DS_SW_EP(slot), \
    2, \
    0, \
    1, \
    0, \
    (uint16_t *)sw_ep_inClusterList, \
    NULL, \
}

/* slot 0 temperature lives on EP1, so temp_ep_desc[0] is unused */
const af_simple_descriptor_t temp_ep_desc[DS_SENSOR_MAX] = {
    TEMP_EP_DESC(0), TEMP_EP_DESC(1), TEMP_EP_DESC(2), TEMP_EP_DESC(3),
    TEMP_EP_DESC(4), TEMP_EP_DESC(5), TEMP_EP_DESC(6), TEMP_EP_DESC(7),
};

const af_simple_descriptor_t sw_ep_desc[DS_SENSOR_MAX] = {
    SW_EP_DESC(0), SW_EP_DESC(1), SW_EP_DESC(2), SW_EP_DESC(3),
    SW_EP_DESC(4), SW_EP_DESC(5), SW_EP_DESC(6), SW_EP_DESC(7),
};

#define TEMP_CLUSTER_INFO(slot) { ZCL_CLUSTER_MS_TEMPERATURE_MEASUREMENT, MANUFACTURER_CODE_NONE, TEMP_ATTR_NUM, temp_attrTbl_##slot, zcl_temperature_measurement_register, NULL }
#define SW_CLUSTER_INFO(slot)   { ZCL_CLUSTER_GEN_ON_OFF, MANUFACTURER_CODE_NONE, ONOFF_ATTR_NUM, onoff_attrTbl_##slot, zcl_onOff_register, appOnOffCb }
#define ROM_CLUSTER_INFO(slot)  { ZCL_CLUSTER_DS18B20_ROM, MANUFACTURER_CODE_NONE, 1, rom_attrTbl_##slot, zcl_ds18b20_rom_register, NULL }

/* slot 0 temperature is registered on EP1 (see g_appEp1ClusterList).
 * Every temperature endpoint carries two clusters: Temperature and the
 * custom ROM-text cluster 0xFC00. */
const zcl_specClusterInfo_t temp_cluster_info[DS_SENSOR_MAX][2] = {
    { TEMP_CLUSTER_INFO(0), ROM_CLUSTER_INFO(0) },
    { TEMP_CLUSTER_INFO(1), ROM_CLUSTER_INFO(1) },
    { TEMP_CLUSTER_INFO(2), ROM_CLUSTER_INFO(2) },
    { TEMP_CLUSTER_INFO(3), ROM_CLUSTER_INFO(3) },
    { TEMP_CLUSTER_INFO(4), ROM_CLUSTER_INFO(4) },
    { TEMP_CLUSTER_INFO(5), ROM_CLUSTER_INFO(5) },
    { TEMP_CLUSTER_INFO(6), ROM_CLUSTER_INFO(6) },
    { TEMP_CLUSTER_INFO(7), ROM_CLUSTER_INFO(7) },
};

const zcl_specClusterInfo_t switch_cluster_info[DS_SENSOR_MAX] = {
    SW_CLUSTER_INFO(0), SW_CLUSTER_INFO(1), SW_CLUSTER_INFO(2), SW_CLUSTER_INFO(3),
    SW_CLUSTER_INFO(4), SW_CLUSTER_INFO(5), SW_CLUSTER_INFO(6), SW_CLUSTER_INFO(7),
};
