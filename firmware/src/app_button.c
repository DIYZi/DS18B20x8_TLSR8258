#include "tl_common.h"
#include "zb_api.h"
#include "zcl_include.h"
#include "app_main.h"
#include "app_ds18b20.h"
#include "app_led.h"

/* ---- Buttons / LEDs ----------------------------------------------------
 *
 *  PC1 (VK_SW1):
 *    short click            - blue LED on/off, forced one-shot report of all temperatures
 *    hold 5 s, release      - blue LED on/off, connect / reconnect to the network
 *
 *  PC4 (VK_SW2):
 *    hold 5 s, release      - green LED on/off, factory reset
 *    hold 10 s, release     - red LED on/off, clear all sensor slot IDs
 */
#define BTN_HOLD_5S_TICK        (5 * 1000 * 1000UL)
#define BTN_HOLD_10S_TICK       (10 * 1000 * 1000UL)
#define BTN_LED_SIGNAL_MS       800

static uint8_t hold5_shown[MAX_BUTTON_NUM];
static uint8_t hold10_shown[MAX_BUTTON_NUM];

static void buttonSinglePressed(u8 btNum) {

    printf("Command single click\r\n");

    switch (btNum) {
        case VK_SW1:
            printf("PC1 short: forced report\r\n");
            led_signal(LED_BLUE, BTN_LED_SIGNAL_MS);
            app_force_report();
            break;
        case VK_SW2:
            printf("PC4 short: ignored\r\n");
            break;
        default:
            break;
    }
}

static void buttonDoublePressed(u8 btNum) {
    printf("Command double click\r\n");
}

static void buttonTriplePressed(u8 btNum) {
    printf("Command triple click\r\n");
}

static void buttonQuadruplePressed(u8 btNum) {
    printf("Command quadruple click\r\n");
}

static void buttonHoldAction(uint8_t btNum, uint8_t h10)
{
    if (btNum == VK_SW1) {
        /* PC1 held 5 s: connect / reconnect to the network */
        if (zb_isDeviceJoinedNwk()) {
            printf("PC1 hold 5 s: rejoin request\r\n");
            zb_rejoinReq(zb_apsChannelMaskGet(), g_bdbAttrs.scanDuration);
        } else {
            printf("PC1 hold 5 s: start network steering\r\n");
            bdb_networkSteerStart();
        }
    } else {
        /* PC4 held 5 s / 10 s */
        if (h10) {
            printf("PC4 hold 10 s: clear all slot IDs\r\n");
            ds_clear_slots();
        } else {
            printf("PC4 hold 5 s: factory reset\r\n");
            delayedFactoryResetCb(NULL);
        }
    }
}

static void buttonCheckCommand(uint8_t btNum) {
    uint8_t i = btNum - 1;
    uint8_t clicks = g_appCtx.button[i].ctn;
    uint8_t h5 = hold5_shown[i];
    uint8_t h10 = hold10_shown[i];

    g_appCtx.button[i].state = APP_STATE_NORMAL;
    g_appCtx.button[i].ctn = 0;
    hold5_shown[i] = 0;
    hold10_shown[i] = 0;

    if (h5) {
        /* the button was held and released after the LED feedback */
        buttonHoldAction(btNum, h10);
        return;
    }

    if (clicks == 1) {
        buttonSinglePressed(btNum);
    } else if (clicks == 2) {
        buttonDoublePressed(btNum);
    } else if (clicks == 3) {
        buttonTriplePressed(btNum);
    } else if (clicks == 4) {
        buttonQuadruplePressed(btNum);
    }
}

void keyScan_keyPressedCB(kb_data_t *kbEvt) {
    u8 keyCode = kbEvt->keycode[0];

    if(keyCode != 0xff) {
        uint8_t i = keyCode - 1;
        g_appCtx.button[i].pressed_time = clock_time();
        g_appCtx.button[i].state = APP_FACTORY_NEW_SET_CHECK;
        g_appCtx.button[i].ctn++;
        hold5_shown[i] = 0;
        hold10_shown[i] = 0;
    }
}

void keyScan_keyReleasedCB(u8 keyCode){
    if (keyCode != 0xff) {
        g_appCtx.button[keyCode-1].released_time = clock_time();
        g_appCtx.button[keyCode-1].state = APP_STATE_RELEASE;
    }
}

void button_handler(void) {
    static u8 valid_keyCode = 0xff;

    for (uint8_t i = 0; i < MAX_BUTTON_NUM; i++) {
        uint8_t btNum = i + 1;

        if (g_appCtx.button[i].state == APP_FACTORY_NEW_SET_CHECK) {
            if (!hold5_shown[i] &&
                    clock_time_exceed(g_appCtx.button[i].pressed_time, BTN_HOLD_5S_TICK)) {
                hold5_shown[i] = 1;
                printf("BTN%d hold 5 s\r\n", btNum);
                led_signal(btNum == VK_SW1 ? LED_BLUE : LED_GREEN, BTN_LED_SIGNAL_MS);
            }
            if (btNum == VK_SW2 && !hold10_shown[i] &&
                    clock_time_exceed(g_appCtx.button[i].pressed_time, BTN_HOLD_10S_TICK)) {
                hold10_shown[i] = 1;
                printf("BTN%d hold 10 s\r\n", btNum);
                led_signal(LED_RED, BTN_LED_SIGNAL_MS);
            }
        }

        if (g_appCtx.button[i].state == APP_STATE_RELEASE) {
            if(clock_time_exceed(g_appCtx.button[i].released_time, TIMEOUT_TICK_250MS)) {
                buttonCheckCommand(btNum);
            }
        }
    }

    if(kb_scan_key(0, 1)){
        if(kb_event.cnt){
            g_appCtx.keyPressed = 1;
            keyScan_keyPressedCB(&kb_event);
            if(kb_event.cnt == 1){
                valid_keyCode = kb_event.keycode[0];
            }
        }else{
            keyScan_keyReleasedCB(valid_keyCode);
            valid_keyCode = 0xff;
            g_appCtx.keyPressed = 0;
        }
    }
}

u8 button_idle() {

    if (g_appCtx.keyPressed) {
        return true;
    }

    for (uint8_t i = 0; i < MAX_BUTTON_NUM; i++) {
        if (g_appCtx.button[i].ctn) return true;
    }

    return false;
}
