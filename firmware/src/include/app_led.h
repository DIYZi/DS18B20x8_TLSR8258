#ifndef SRC_INCLUDE_APP_LED_H_
#define SRC_INCLUDE_APP_LED_H_

#define LED_ON                      1
#define LED_OFF                     0

void light_blink_start(uint8_t times, uint16_t ledOnTime, uint16_t ledOffTime);
void light_blink_stop(void);

void light_init(void);
void light_on(void);
void light_off(void);

void led_on(uint32_t pin);
void led_off(uint32_t pin);

/* one-shot LED signal: on now, off automatically after ms */
void led_signal(uint32_t pin, uint16_t ms);
uint8_t led_signal_busy(uint32_t pin);
void led_signal_tick(void);

#endif /* SRC_INCLUDE_APP_LED_H_ */
