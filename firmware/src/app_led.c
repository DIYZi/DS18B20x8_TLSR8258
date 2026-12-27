#include "tl_common.h"
#include "zcl_include.h"

#include "app_main.h"

void led_on(uint32_t pin)
{
    drv_gpio_write(pin, LED_ON);
}

void led_off(uint32_t pin)
{
    drv_gpio_write(pin, LED_OFF);
}

void light_on(void)
{
    led_on(LED1);
}

void light_off(void)
{
    led_off(LED1);
}

static void led_init_pin(uint32_t pin)
{
    gpio_set_input_en(pin, 0);
    gpio_set_output_en(pin, 1);
    led_off(pin);
}

void light_init(void)
{
    led_init_pin(LED_BLUE);
    led_init_pin(LED_GREEN);
    led_init_pin(LED_RED);
}

/* one-shot LED signal: the LED turns on immediately and led_signal_tick()
 * switches it off after ms milliseconds */
static uint32_t sig_pin = 0;
static uint32_t sig_start = 0;
static uint16_t sig_ms = 0;

void led_signal(uint32_t pin, uint16_t ms)
{
    if (sig_ms && sig_pin) {
        led_off(sig_pin);
    }
    sig_pin = pin;
    sig_ms = ms;
    sig_start = clock_time();
    led_on(pin);
}

uint8_t led_signal_busy(uint32_t pin)
{
    return (sig_ms && sig_pin == pin) ? 1 : 0;
}

void led_signal_tick(void)
{
    if (sig_ms && clock_time_exceed(sig_start, (uint32_t)sig_ms * 1000)) {
        led_off(sig_pin);
        sig_ms = 0;
    }
}

int32_t zclLightTimerCb(void *arg)
{
    uint32_t interval = 0;

    if(g_appCtx.sta == g_appCtx.oriSta){
        g_appCtx.times--;
        if(g_appCtx.times <= 0){
            g_appCtx.timerLedEvt = NULL;
            return -1;
        }
    }

    g_appCtx.sta = !g_appCtx.sta;
    if(g_appCtx.sta){
        light_on();
        interval = g_appCtx.ledOnTime;
    }else{
        light_off();
        interval = g_appCtx.ledOffTime;
    }

    return interval;
}

void light_blink_start(uint8_t times, uint16_t ledOnTime, uint16_t ledOffTime)
{
    uint32_t interval = 0;
    g_appCtx.times = times;

    if(!g_appCtx.timerLedEvt){
        if(g_appCtx.oriSta){
            light_off();
            g_appCtx.sta = 0;
            interval = ledOffTime;
        }else{
            light_on();
            g_appCtx.sta = 1;
            interval = ledOnTime;
        }
        g_appCtx.ledOnTime = ledOnTime;
        g_appCtx.ledOffTime = ledOffTime;

        g_appCtx.timerLedEvt = TL_ZB_TIMER_SCHEDULE(zclLightTimerCb, NULL, interval);
    }
}

void light_blink_stop(void)
{
    if(g_appCtx.timerLedEvt){
        TL_ZB_TIMER_CANCEL(&g_appCtx.timerLedEvt);

        g_appCtx.times = 0;
        if(g_appCtx.oriSta){
            light_on();
        }else{
            light_off();
        }
    }
}
