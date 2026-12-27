#include "tl_common.h"
#include "zcl_include.h"
#include "ota.h"

#include "app_main.h"

static uint32_t last_light = 0;

/* ---- DS18B20 temperature reporting to the coordinator ---------------- */
static int16_t  temp_last_sent[DS_SENSOR_MAX];
static uint32_t temp_last_ms[DS_SENSOR_MAX];

#define TEST_CLEAR_SLOTS_AUTO       0       /* TEST ONLY: auto clear slot IDs 20 s after boot */
#define TEMP_REPORT_MIN_CHANGE      50      /* 0.5 C */
#define TEMP_REPORT_MAX_INTERVAL    60000   /* 60 s     */

/* ---- LED indication (blue LED, PB7) ----------------------------------
 *  not joined  : rhythmic blink 200 ms on / 200 ms off (looking for net)
 *  joined      : off, brief 40 ms flash every time a report is sent
 */
static uint32_t led_timer = 0;
static uint8_t  led_blink_on = 0;
static uint8_t  led_flash_active = 0;

static void led_flash(void)
{
    if (!zb_isDeviceJoinedNwk() || led_signal_busy(LED_BLUE)) {
        return;
    }
    light_on();
    led_flash_active = 1;
    led_timer = clock_time();
}

static void led_indicator_task(void)
{
    led_signal_tick();                      /* one-shot signals from buttons */

    if (!zb_isDeviceJoinedNwk()) {
        led_flash_active = 0;
        if (led_signal_busy(LED_BLUE)) {    /* button signal owns the blue LED */
            led_timer = clock_time();
            return;
        }
        if (clock_time_exceed(led_timer, 200 * 1000)) {
            led_blink_on = !led_blink_on;
            if (led_blink_on) {
                light_on();
            } else {
                light_off();
            }
            led_timer = clock_time();
        }
        return;
    }

    if (led_blink_on) {                     /* just joined: stop blinking */
        led_blink_on = 0;
        if (!led_signal_busy(LED_BLUE)) {
            light_off();
        }
        led_timer = clock_time();
    }

    if (led_flash_active && clock_time_exceed(led_timer, 40 * 1000)) {
        led_flash_active = 0;
        if (!led_signal_busy(LED_BLUE)) {
            light_off();
        }
    }
}

static void temp_send_report(uint8_t idx)
{
    epInfo_t dstEpInfo;
    TL_SETSTRUCTCONTENT(dstEpInfo, 0);

    dstEpInfo.profileId = HA_PROFILE_ID;
    dstEpInfo.dstAddrMode = APS_SHORT_DSTADDR_WITHEP;
    dstEpInfo.dstAddr.shortAddr = 0x0000;               /* coordinator */
    dstEpInfo.dstEp = APP_ENDPOINT1;

    zclAttrInfo_t *pAttrEntry = zcl_findAttribute(DS_TEMP_EP(idx),
            ZCL_CLUSTER_MS_TEMPERATURE_MEASUREMENT,
            ZCL_TEMPERATURE_MEASUREMENT_ATTRID_MEASUREDVALUE);
    if (!pAttrEntry) {
        return;
    }

    zcl_sendReportCmd(DS_TEMP_EP(idx), &dstEpInfo, TRUE, ZCL_FRAME_SERVER_CLIENT_DIR,
            ZCL_CLUSTER_MS_TEMPERATURE_MEASUREMENT, pAttrEntry->id, pAttrEntry->type, pAttrEntry->data);
}

void app_temp_resync(uint8_t slot)
{
    if (slot < DS_SENSOR_MAX) {
        temp_last_sent[slot] = DS_TEMP_INVALID;
        temp_last_ms[slot] = clock_time();
    }
}

/* Force an immediate report of all 8 temperatures (blue LED flash feedback) */
void app_force_report(void)
{
    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        app_temp_resync(i);
    }
}

/* Blue LED flash on any report sent to the network */
void app_report_led_flash(void)
{
    led_flash();
}

static void temp_report_handler(void)
{
    if (!zb_isDeviceJoinedNwk() || !ds_is_ready()) {
        return;
    }

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        /* invalid/empty slots also report DS_TEMP_INVALID (-273.15 C) */
        int16_t val = ds_sensors[i].valid ? (int16_t)(ds_sensors[i].temp + ds_temp_offset[i]) : DS_TEMP_INVALID;
        int32_t diff = (int32_t)val - (int32_t)temp_last_sent[i];
        if (diff < 0) diff = -diff;

        if (diff >= TEMP_REPORT_MIN_CHANGE ||
                clock_time_exceed(temp_last_ms[i], TEMP_REPORT_MAX_INTERVAL * 1000)) {
            temp_last_sent[i] = val;
            temp_last_ms[i] = clock_time();
            temp_send_report(i);
            led_flash();
        }
    }
}

app_ctx_t g_appCtx = {
        .bdbFBTimerEvt = NULL,
        .timerPollRateEvt = NULL,
        .timerForcedReportEvt = NULL,
        .timerStopReportEvt = NULL,
        .timerNoJoinedEvt = NULL,
        .short_poll = POLL_RATE * 3,
        .long_poll = POLL_RATE * LONG_POLL,
        .oriSta = false,
        .time_without_joined = 0,
};

//uint32_t count_restart = 0;

#ifdef ZCL_OTA
extern ota_callBack_t app_otaCb;

//running code firmware information
ota_preamble_t app_otaInfo = {
    .fileVer            = FILE_VERSION,
    .imageType          = IMAGE_TYPE,
    .manufacturerCode   = MANUFACTURER_CODE_TELINK,
};
#endif


//Must declare the application call back function which used by ZDO layer
const zdo_appIndCb_t appCbLst = {
    bdb_zdoStartDevCnf,//start device cnf cb
    NULL,//reset cnf cb
    NULL,//device announce indication cb
    app_leaveIndHandler,//leave ind cb
    app_leaveCnfHandler,//leave cnf cb
    NULL,//nwk update ind cb
    NULL,//permit join ind cb
    NULL,//nlme sync cnf cb
    NULL,//tc join ind cb
    NULL,//tc detects that the frame counter is near limit
};


/**
 *  @brief Definition for BDB finding and binding cluster
 */
uint16_t bdb_findBindClusterList[] =
{
    ZCL_CLUSTER_GEN_ON_OFF,
};

/**
 *  @brief Definition for BDB finding and binding cluster number
 */
#define FIND_AND_BIND_CLUSTER_NUM       (sizeof(bdb_findBindClusterList)/sizeof(bdb_findBindClusterList[0]))

/**
 *  @brief Definition for bdb commissioning setting
 */
bdb_commissionSetting_t g_bdbCommissionSetting = {
    .linkKey.tcLinkKey.keyType = SS_GLOBAL_LINK_KEY,
    .linkKey.tcLinkKey.key = (uint8_t *)tcLinkKeyCentralDefault,             //can use unique link key stored in NV

    .linkKey.distributeLinkKey.keyType = MASTER_KEY,
    .linkKey.distributeLinkKey.key = (uint8_t *)linkKeyDistributedMaster,    //use linkKeyDistributedCertification before testing

    .linkKey.touchLinkKey.keyType = MASTER_KEY,
    .linkKey.touchLinkKey.key = (uint8_t *)touchLinkKeyMaster,               //use touchLinkKeyCertification before testing

#if TOUCHLINK_SUPPORT
    .touchlinkEnable = 1,                                               /* enable touch-link */
#else
    .touchlinkEnable = 0,                                               /* disable touch-link */
#endif
    .touchlinkChannel = DEFAULT_CHANNEL,                                /* touch-link default operation channel for target */
    .touchlinkLqiThreshold = 0xA0,                                      /* threshold for touch-link scan req/resp command */
};

/**********************************************************************
 * LOCAL VARIABLES
 */


/**********************************************************************
 * FUNCTIONS
 */

/*********************************************************************
 * @fn      stack_init
 *
 * @brief   This function initialize the ZigBee stack and related profile. If HA/ZLL profile is
 *          enabled in this application, related cluster should be registered here.
 *
 * @param   None
 *
 * @return  None
 */
void stack_init(void)
{
    /* Initialize ZB stack */
    zb_init();

    /* Register stack CB */
    zb_zdoCbRegister((zdo_appIndCb_t *)&appCbLst);
}

/*********************************************************************
 * @fn      user_app_init
 *
 * @brief   This function initialize the application(Endpoint) information for this node.
 *
 * @param   None
 *
 * @return  None
 */
void user_app_init(void)
{

    af_powerDescPowerModeUpdate(POWER_MODE_RECEIVER_SYNCHRONIZED_WHEN_ON_IDLE);

    /* Initialize ZCL layer */
    /* Register Incoming ZCL Foundation command/response messages */
    zcl_init(app_zclProcessIncomingMsg);

    /* register endPoint */
    af_endpointRegister(APP_ENDPOINT1, (af_simple_descriptor_t *)&app_ep1Desc, zcl_rx_handler, NULL);

    zcl_reportingTabInit();

    /* Register ZCL specific cluster information */
    zcl_register(APP_ENDPOINT1, APP_EP1_CB_CLUSTER_NUM, (zcl_specClusterInfo_t *)g_appEp1ClusterList);

    /* Temperature endpoints: slot 0 on EP1 (registered above), slots 1..7 -> EP3..EP15 */
    for (uint8_t i = 1; i < DS_SENSOR_MAX; i++) {
        af_endpointRegister(DS_TEMP_EP(i), (af_simple_descriptor_t *)&temp_ep_desc[i], zcl_rx_handler, NULL);
        zcl_register(DS_TEMP_EP(i), 2, (zcl_specClusterInfo_t *)temp_cluster_info[i]);
    }

    /* On/Off "link sensor" switches: EP2, EP4, ..., EP16 */
    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        af_endpointRegister(DS_SW_EP(i), (af_simple_descriptor_t *)&sw_ep_desc[i], zcl_rx_handler, NULL);
        zcl_register(DS_SW_EP(i), 1, (zcl_specClusterInfo_t *)&switch_cluster_info[i]);
    }

#if ZCL_OTA_SUPPORT
    ota_init(OTA_TYPE_CLIENT, (af_simple_descriptor_t *)&app_ep1Desc, &app_otaInfo, &app_otaCb);
#endif

//    init_button();
    start_message();

    ds_init();

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        temp_last_sent[i] = 0x7FFF;         /* force the first report */
        temp_last_ms[i] = clock_time();
    }


//#if UART_PRINTF_MODE
//    printf("IMAGE_TYPE: 0x%x\r\n", IMAGE_TYPE);
//    printf("FILE_VERSION: 0x%x\r\n", FILE_VERSION);
//#endif

}

void app_task(void) {

#if FORCE_FACTORY_RESET_ONCE
    static uint8_t fr_armed = 0;
    if (!fr_armed) {
        fr_armed = 1;
        printf("FACTORYRESET\r\n");
        zb_resetDevice2FN();
    }
#endif

    button_handler();

    ds_task();
    ds_offsets_task();

#if TEST_CLEAR_SLOTS_AUTO
    {
        static uint8_t done = 0;
        static uint32_t t0 = 0;
        if (!t0) t0 = clock_time();
        if (!done && clock_time_exceed(t0, (uint32_t)20 * 1000 * 1000)) {
            done = 1;
            printf("TEST: auto clear slots\r\n");
            ds_clear_slots();
        }
    }
#endif

    app_rom_strings_update();

    for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
        g_zcl_tempAttrs[i].measuredValue = ds_sensors[i].valid ? (int16_t)(ds_sensors[i].temp + ds_temp_offset[i]) : DS_TEMP_INVALID;
    }

    temp_report_handler();

    app_onoff_report_task();

    led_indicator_task();

    if(bdb_isIdle()) {
#if PM_ENABLE
        if(!button_idle() /*g_appCtx.keyPressed*/) {
            app_lowPowerEnter();
        }
#endif
        report_handler();
    }
}

static void appSysException(void)
{
#if 1
    printf("SYSRESET\r\n");
    SYSTEM_RESET();
#else
    light_on();
    while(1);
#endif
}

/*********************************************************************
 * @fn      user_init
 *
 * @brief   User level initialization code.
 *
 * @param   isRetention - if it is waking up with ram retention.
 *
 * @return  None
 */
void user_init(bool isRetention)
{
#if UART_PRINTF_MODE
//    printf("[%d] isRetention: %s\r\n", count_restart++, isRetention?"true":"false");
#endif /* UART_PRINTF_MODE */

    /* Initialize LEDs*/
    light_init();

#if PA_ENABLE
    rf_paInit(PA_TX, PA_RX);
#endif

#if ZBHCI_EN
    zbhciInit();
#endif

#if PM_ENABLE
    app_wakeupPinConfig();
#endif

    if(!isRetention){
        /* Initialize Stack */
        stack_init();

        /* Initialize user application */
        user_app_init();

        /* Register except handler for test */
        sys_exceptHandlerRegister(appSysException);

        /* User's Task */
#if ZBHCI_EN
        ev_on_poll(EV_POLL_HCI, zbhciTask);
#endif
        ev_on_poll(EV_POLL_IDLE, app_task);

        /* Load the pre-install code from flash */
        if(bdb_preInstallCodeLoad(&g_appCtx.tcLinkKey.keyType, g_appCtx.tcLinkKey.key) == RET_OK){
            g_bdbCommissionSetting.linkKey.tcLinkKey.keyType = g_appCtx.tcLinkKey.keyType;
            g_bdbCommissionSetting.linkKey.tcLinkKey.key = g_appCtx.tcLinkKey.key;
        }

        bdb_findBindMatchClusterSet(FIND_AND_BIND_CLUSTER_NUM, bdb_findBindClusterList);

        /* Set default reporting configuration: 0.5 C change, 5..3600 s */
        int16_t reportableChange = 50;
        for (uint8_t i = 0; i < DS_SENSOR_MAX; i++) {
            bdb_defaultReportingCfg(DS_TEMP_EP(i), HA_PROFILE_ID,
                    ZCL_CLUSTER_MS_TEMPERATURE_MEASUREMENT, ZCL_TEMPERATURE_MEASUREMENT_ATTRID_MEASUREDVALUE,
                    REPORTING_MIN, REPORTING_MAX, (uint8_t *)&reportableChange);
        }

        /* custom reporting application (non SDK) */
        app_reporting_init();

        /* Initialize BDB */
        uint8_t repower = drv_pm_deepSleep_flag_get() ? 0 : 1;
        bdb_init((af_simple_descriptor_t *)&app_ep1Desc, &g_bdbCommissionSetting, &g_zbBdbCb, repower);

    }else{
        /* Re-config phy when system recovery from deep sleep with retention */
        mac_phyReconfig();

    }
}

