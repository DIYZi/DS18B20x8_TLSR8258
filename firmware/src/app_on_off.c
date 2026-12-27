#include "tl_common.h"
#include "zcl_include.h"

#include "app_main.h"

//static uint8_t toggle = false;

void cmdOnOff(uint8_t endpoint) {
    epInfo_t dstEpInfo;
    TL_SETSTRUCTCONTENT(dstEpInfo, 0);

    dstEpInfo.profileId = HA_PROFILE_ID;
#if FIND_AND_BIND_SUPPORT
        dstEpInfo.dstAddrMode = APS_DSTADDR_EP_NOTPRESETNT;
#else
    dstEpInfo.dstAddrMode = APS_SHORT_DSTADDR_WITHEP;
    dstEpInfo.dstEp = endpoint;
    dstEpInfo.dstAddr.shortAddr = 0xfffc;
#endif

    zcl_onOff_toggleCmd(endpoint, &dstEpInfo, FALSE);

//    if (!toggle) {
//        zcl_onOff_onCmd(endpoint, &dstEpInfo, FALSE);
//        toggle = true;
//    } else {
//        zcl_onOff_offCmd(endpoint, &dstEpInfo, FALSE);
//        toggle = false;
//    }
}

/* ------------------------------------------------------------------ */
/* Report the current On/Off state of one "link sensor" switch.
 * The report is sent from app_task (not from inside the ZCL incoming
 * command callback), the bit mask tells which slots need a report.   */
static uint8_t report_mask = 0;

static void onoff_state_report(uint8_t slot)
{
    epInfo_t dstEpInfo;
    TL_SETSTRUCTCONTENT(dstEpInfo, 0);

    dstEpInfo.profileId = HA_PROFILE_ID;
    dstEpInfo.dstAddrMode = APS_SHORT_DSTADDR_WITHEP;
    dstEpInfo.dstAddr.shortAddr = 0x0000;               /* coordinator */
    dstEpInfo.dstEp = APP_ENDPOINT1;

    zcl_sendReportCmd(DS_SW_EP(slot), &dstEpInfo, TRUE, ZCL_FRAME_SERVER_CLIENT_DIR,
            ZCL_CLUSTER_GEN_ON_OFF, ZCL_ATTRID_ONOFF, ZCL_DATA_TYPE_BOOLEAN,
            (uint8_t *)&g_zcl_onOffAttrs[slot].onOff);
    app_report_led_flash();
}

/* On/Off cluster on the switch endpoints (EP2,4,6,...,16) is the
 * "link sensor" switch of the corresponding slot:
 *   ON  -> scan the 1-Wire bus; the first DS18B20 not linked to any slot
 *          is stored as this slot's sensor (replacement works too, when
 *          the old sensor is not on the bus any more);
 *          after the scan the switch turns OFF by itself.
 *   OFF -> nothing to do.
 * Endpoint map: EP2 -> slot 0, EP4 -> slot 1, ... EP16 -> slot 7. */
status_t appOnOffCb(zclIncomingAddrInfo_t *pAddrInfo, uint8_t cmdId, void *cmdPayload)
{
    uint8_t ep = pAddrInfo->dstEp;
    uint8_t slot;

    if (ep < DS_SW_EP(0) || ep > DS_SW_EP(DS_SENSOR_MAX - 1) || (ep & 1)) {
        return ZCL_STA_SUCCESS;                 /* not a switch endpoint */
    }
    slot = (ep / 2) - 1;

    printf("SW%d (ep%d): cmd %d\r\n", slot, ep, cmdId);

    switch (cmdId) {
    case ZCL_CMD_ONOFF_ON:
    case ZCL_CMD_ONOFF_TOGGLE:
        g_zcl_onOffAttrs[slot].onOff = 1;

        ds_learn_slot(slot);                    /* scan bus + store ROM in NV */

        app_temp_resync(slot);                  /* no -273.15 flash: wait for first reading */
        g_zcl_onOffAttrs[slot].onOff = 0;       /* switch turns itself off */
        report_mask |= (1 << slot);
        break;

    case ZCL_CMD_ONOFF_OFF:
    default:
        g_zcl_onOffAttrs[slot].onOff = 0;
        report_mask |= (1 << slot);
        break;
    }

    return ZCL_STA_SUCCESS;
}

/* called from app_task: send the deferred On/Off state reports */
void app_onoff_report_task(void)
{
    for (uint8_t s = 0; s < DS_SENSOR_MAX; s++) {
        if (report_mask & (1 << s)) {
            report_mask &= ~(1 << s);
            onoff_state_report(s);
            printf("SW%d: report onOff=%d\r\n", s, g_zcl_onOffAttrs[s].onOff);
        }
    }
}
