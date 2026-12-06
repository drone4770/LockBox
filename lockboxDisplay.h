#pragma once
#include "debug.h"
#include "epd_driver.h"
#include <esp_adc_cal.h>
//fonts
#include "Fonts/opensans8.h"
#include "Fonts/opensans12.h"
//#include "Fonts/opensans12b.h"
#include "Fonts/opensans16.h"
#include "Fonts/opensans18.h"
#include "Fonts/opensans18b.h"
#include "Fonts/opensans20b.h"
#include "Fonts/opensans24.h"
#include "Fonts/opensans24b.h"
#include "Fonts/opensans32b.h"
#include "Fonts/opensans48b.h"
#include "Fonts/opensans96b.h"
#include "firasans.h"


GFXfont currentFont;

float batteryVolt = 0;
int batteryPct = 0;

uint8_t *framebuffer = NULL;
uint8_t *framebytes = NULL;
Rect_t area1 = {
    .x = 10,
    .y = 20,
    .width = EPD_WIDTH - 20,
    .height =  EPD_HEIGHT / 2 + 80
};
int vref = 1100;
int cursor_x = 20;
int cursor_y = 60;

#define White     0xFF
#define LightGrey 0xBB
#define Grey      0x88
#define DarkGrey  0x44
#define Black     0x00

enum alignment
{
    LEFT,
    RIGHT,
    CENTER
};

// Like drawString, but the baseline only depends on the font (y + ascender),
// not on the glyphs of the text: lines with and without descenders stay evenly spaced.
void drawStringFixed(int x, int y, String text, alignment align)
{
    char *data = const_cast<char *>(text.c_str());
    int x1, y1;
    int w, h;
    int xx = x, yy = y;
    get_text_bounds(&currentFont, data, &xx, &yy, &x1, &y1, &w, &h, NULL);
    if (align == RIGHT)
        x = x - w;
    if (align == CENTER)
        x = x - w / 2;
    int cursor_y = y + currentFont.ascender;
    write_string(&currentFont, data, &x, &cursor_y, framebuffer);
}

void drawString(int x, int y, String text, alignment align)
{
    char *data = const_cast<char *>(text.c_str());
    int x1, y1; //the bounds of x,y and w and h of the variable 'text' in pixels.
    int w, h;
    int xx = x, yy = y;
    get_text_bounds(&currentFont, data, &xx, &yy, &x1, &y1, &w, &h, NULL);
    if (align == RIGHT)
        x = x - w;
    if (align == CENTER)
        x = x - w / 2;
    int cursor_y = y + h;
    write_string(&currentFont, data, &x, &cursor_y, framebuffer);
}

void fillCircle(int x, int y, int r, uint8_t color)
{
    epd_fill_circle(x, y, r, color, framebuffer);
}

void drawFastHLine(int16_t x0, int16_t y0, int length, uint16_t color)
{
    epd_draw_hline(x0, y0, length, color, framebuffer);
}

void drawFastVLine(int16_t x0, int16_t y0, int length, uint16_t color)
{
    epd_draw_vline(x0, y0, length, color, framebuffer);
}

void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color)
{
    epd_write_line(x0, y0, x1, y1, color, framebuffer);
}

void drawCircle(int x0, int y0, int r, uint8_t color)
{
    epd_draw_circle(x0, y0, r, color, framebuffer);
}

void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    epd_draw_rect(x, y, w, h, color, framebuffer);
}

void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    epd_fill_rect(x, y, w, h, color, framebuffer);
}

void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                  int16_t x2, int16_t y2, uint16_t color)
{
    epd_fill_triangle(x0, y0, x1, y1, x2, y2, color, framebuffer);
}

void drawPixel(int x, int y, uint8_t color)
{
    epd_draw_pixel(x, y, color, framebuffer);
}

void setFont(GFXfont const &font)
{
    currentFont = font;
}

void epd_update()
{
  epd_draw_grayscale_image(epd_full_screen(), framebuffer); // Update the screen
}

void displayInit() {
  epd_init();
  framebuffer = (uint8_t *)ps_calloc(sizeof(uint8_t), EPD_WIDTH * EPD_HEIGHT / 2);
  framebytes = (uint8_t *)ps_calloc(sizeof(uint8_t), EPD_WIDTH * EPD_HEIGHT / 16);
  if (!framebuffer || !framebytes) {
    LOGLN("alloc memory failed !!!");
    while (1);
  }
  memset(framebuffer, 0xFF, EPD_WIDTH * EPD_HEIGHT / 2);
  memset(framebytes, 0xFF, EPD_WIDTH * EPD_HEIGHT / 16);
  epd_poweron();
  epd_clear(); // Full-screen clear/refresh cycle
  epd_draw_grayscale_image(epd_full_screen(), framebuffer);
  epd_poweroff(); // or epd_poweroff_all()
}

void clearFB(boolean fullClear = false){
  if (fullClear) {
    epd_clear();
  } else {
    epd_clear_area_cycles(epd_full_screen(), 1, 50);
  }
  memset(framebuffer, 0xFF, EPD_WIDTH * EPD_HEIGHT / 2);
}

int calculateBatteryPercentage(double v)
{
    // this formula was calculated using samples collected from a lipo battery
    double y = -  144.9390 * v * v * v
             + 1655.8629 * v * v
             - 6158.8520 * v
             + 7501.3202;

    // enforce bounds, 0-100
    y = max(y, 0.0);

    y = min(y, 100.0);

    y = round(y);

    return static_cast<int>(y);
}

void readBat() {
  esp_adc_cal_characteristics_t adc_chars;
  esp_adc_cal_value_t val_type = esp_adc_cal_characterize(ADC_UNIT_2, ADC_ATTEN_DB_12, ADC_WIDTH_BIT_12, 1100, &adc_chars);
  uint32_t v = esp_adc_cal_raw_to_voltage(analogRead(14), &adc_chars);
  batteryVolt = ((float)v / 1000) * 2;
  batteryPct = calculateBatteryPercentage(batteryVolt);
  LOG("ADC RAW: ");
  LOGLN(v);
  LOG("Battery voltage: ");
  LOGLN(batteryVolt);
  LOGLN(String(batteryPct) + "%");
}

void drawBat(int x, int y, int h) {
  fillRect(x, y, 24, h + 4, White);
  fillRect(x+8, y, 8, 4, Black);
  drawRect(x+2, y+4, 20, h, Black);
  int px = batteryPct * (h-6) / 100;
  fillRect(x+5, y + h + 1 - px, 14, px, Black);
}

uint8_t * getImageBits() {
  String out = "";
  int bit=0;
  int byte=0;
  uint8_t byteval = 0x00;
  for (int i = 0; i < EPD_WIDTH * EPD_HEIGHT / 2; i++) {
    if ((framebuffer[i] & 0x0F) > 0x07) {
      byteval |= 1 << bit; 
    }
    bit++;
    if (bit == 8) {
      framebytes[byte] = byteval;
      bit = 0;
      byteval = 0x00;
      byte++;
    }
  }
  return framebytes;
}
