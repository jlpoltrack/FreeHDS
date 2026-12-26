// The HDS2202S's converter and its sample clock's chip, over our gateware's serial ports (adc_ls.v; docs/hds2202s.md): set
// up as stock does, one step a main-loop pass, then the core moved onto the ADC's clock, which is watched. Its gain is
// the converter's own: a trim is 0 to 127, from the calibration record. Hardware-free over fpga_read and fpga_write.
#ifndef ADC_LS_H
#define ADC_LS_H

#include <stdbool.h>
#include <stdint.h>

// FAILED: no clock came in ADC_LS_TRIES starts, or its test pattern came wrong. The core then stays on its own clock
enum adc_ls_state { ADC_LS_OFF, ADC_LS_STARTING, ADC_LS_ON, ADC_LS_FAILED };
enum adc_ls_fault { ADC_LS_FINE, ADC_LS_NO_CLOCK, ADC_LS_BAD_DATA };  // what the last start ended with
#define ADC_LS_TRIES 3U

// Which board, before the first start: FPGA_CLOCK is the HDS2102's (docs/hds2102.md), whose ADC gets its clock from our gateware
// with LS_CLOCK's bit 0 and starts with stock's register 29 from the record REC: none was measured there
void adc_ls_board(bool fpga_clock, const uint8_t *rec);
void adc_ls_start(void);                   // from the beginning, with the ADC's group open
void adc_ls_sleep(void);                   // off, as stock does it, from ON only; adc_ls_start() wakes it
void adc_ls_forget(void);                  // the gateware is gone: OFF with nothing written, the bench's commands refused
void adc_ls_poll(void);                    // every main-loop pass
enum adc_ls_state adc_ls_state(void);
enum adc_ls_fault adc_ls_fault(void);
// Each start with our delays ends with a look at the converter's own pattern, as stock's does: the wires it came wrong on,
// CH2's in bits 15:8, CH1's in 7:0; 0 after a good one, and after one with the bench's delays, which isn't looked at
uint16_t adc_ls_wires(void);
unsigned adc_ls_stops(void);               // times its clock stopped under the running core, since power-on
void adc_ls_gain(int ch, uint16_t trim);   // sent in the next passes, or at the start's end
bool adc_ls_busy(void);                    // starting, or a gain is still on its way: a record now has the old one
// The bench's: with the ADC ON its own pattern, 82 and 7D, instead of samples (off by itself after ADC_LS_BENCH_MS). And
// register 29 of each channel, its clock's delays, until the next adc_ls_start(), also after a start that failed: a whole
// start, 0.8 s, after which a pattern goes on. adc_ls_delays() sets bits 6:1 alone, as measured; adc_ls_words() all of it
#define ADC_LS_BENCH_MS 60000U
bool adc_ls_pattern(bool on);
bool adc_ls_pattern_on(void);
bool adc_ls_delays_on(void);               // the bench's in force, also while it starts with them
bool adc_ls_delays(unsigned ch1, unsigned ch2);
bool adc_ls_words(uint16_t ch1, uint16_t ch2);
uint16_t adc_ls_word(int ch);
void adc_ls_stock_words(const uint8_t *rec, uint16_t *ch1, uint16_t *ch2);  // what stock makes of this unit's record
unsigned adc_ls_delay(int ch);
// Of n samples of the pattern (82 five times, 7D five times) from number FIRST of a record on: how often each bit of the
// code is wrong. The piece with number 0, which comes first, finds where in the pattern the record begins
void adc_ls_lanes(const int8_t *v, unsigned n, uint32_t first, uint32_t wrong[8]);
void adc_ls_bench_end(void);  // samples again, with our delays
unsigned adc_ls_slips(void);               // times the samples slipped since the start: should stay 0

#endif
