// The loader's device descriptor and what Windows (8.1 on) reads to give it WinUSB by itself: as usb_desc.c, but for one interface,
// so the features stand in the set directly, without the configuration and function subsets of a composite device.
#include "usb.h"
#include "usb_desc.h"

#define U16(x) ((x) & 0xFF), ((x) >> 8)

const uint8_t usbl_device_desc[18] = {
    18, 1, U16(0x0201), 0, 0, 0, USBD_MPS0, U16(USB_VID), U16(USB_PID), U16(0x0101), 1, 2, 3, 1,
};

const uint8_t usbl_bos_desc[33] = {
    5, 0x0F, U16(33), 1,
    28, 0x10, 0x05, 0,
    0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C, 0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F,
    0x00, 0x00, 0x03, 0x06,  // Windows 8.1
    U16(USBL_MSOS_LEN), USBD_MS_VENDOR_CODE, 0,
};

#define W(c) (c), 0
const uint8_t usbl_msos_desc[USBL_MSOS_LEN] = {
    U16(10), U16(0x0000), 0x00, 0x00, 0x03, 0x06, U16(USBL_MSOS_LEN),
    U16(20), U16(0x0003), 'W', 'I', 'N', 'U', 'S', 'B', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    U16(132), U16(0x0004), U16(7), U16(42),
    W('D'), W('e'), W('v'), W('i'), W('c'), W('e'), W('I'), W('n'), W('t'), W('e'), W('r'), W('f'), W('a'), W('c'), W('e'),
    W('G'), W('U'), W('I'), W('D'), W('s'), W(0),
    U16(80),
    W('{'), W('b'), W('e'), W('3'), W('2'), W('d'), W('a'), W('b'), W('6'), W('-'), W('f'), W('0'), W('5'), W('a'), W('-'),
    W('4'), W('4'), W('b'), W('6'), W('-'), W('9'), W('8'), W('8'), W('4'), W('-'), W('c'), W('c'), W('6'), W('5'), W('8'),
    W('3'), W('d'), W('d'), W('b'), W('5'), W('1'), W('4'), W('}'), W(0), W(0),
};
