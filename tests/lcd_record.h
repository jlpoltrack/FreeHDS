// test_lcd: lcd.c reads the unit record from an array of the test's.
#include <stdint.h>
extern uint8_t rec_image[];
#define REC_BASE ((uintptr_t)rec_image)
