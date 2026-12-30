#ifndef __LED_CONTROL_H__
#define __LED_CONTROL_H__
#include <globals.h>

#ifdef HAS_RGB_LED
#include <Arduino.h>
#include <FastLED.h>

// When the LEDs are lit (bruceConfig.ledMode)
#define LED_MODE_SIGNALS 0 // only when a signal is found, never while using the menus
#define LED_MODE_ALWAYS 1  // always, with the configured effect
#define LED_MODE_OFF 2     // never

#define LED_EFFECT_SOLID 0
#define LED_COLOR_BREATHE 1
#define LED_EFFECT_COLOR_CYCLE 2
#define LED_EFFECT_COLOR_WHEEL 3
#define LED_EFFECT_CHASE 4
#define LED_EFFECT_CHASE_TAIL 5
#define LED_EFFECT_RAINBOW_CHASE 6
#define LED_EFFECT_RAINBOW_BREATHE 7
#define LED_EFFECT_DISCO 8
#define LED_EFFECT_FIRE 9

CRGB hsvToRgb(uint16_t h, uint8_t s, uint8_t v);
uint32_t alterOneColorChannel(uint32_t color, uint16_t newR, uint16_t newG, uint16_t newB);

void beginLed();
void blinkLed(int blinkTime = 50);
// Steady light with the configured colour and brightness. Does nothing with LED_MODE_OFF.
void ledAlert(bool on);

void setLedColor(CRGB color);
void setLedEffect(int effect);
void setLedColorConfig();
void setCustomColorMenu();
void setCustomColorSettingMenuR();
void setCustomColorSettingMenuG();
void setCustomColorSettingMenuB();
void setLedEffectConfig();
void setLedEffectSpeedConfig();
void setLedEffectDirectionConfig();
void ledSetup();
void ledEffects(bool enable);
void ledPreviewMode(bool enable);
void setLedBrightness(int value);
void setLedBrightnessConfig();

#else
inline void blinkLed(int blinkTime = 50) {};
inline void ledAlert(bool on) {};
#endif

#endif
