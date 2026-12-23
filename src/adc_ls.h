// The HDS2202S's converter and its sample clock's chip, over our gateware's serial ports (adc_ls.v; docs/hds2202s.md): set
// up as stock does, one step a main-loop pass, then the core moved onto the ADC's clock, which is watched. Its gain is
// the converter's own: a trim is 0 to 127, from the calibration record. Hardware-free over fpga_read and fpga_write.
#ifndef ADC_LS_H
#define ADC_LS_H

#include <stdbool.h>
#include <stdint.h>

// FAILED: no clock came in ADC_LS_TRIES starts. The core then stays on its own; no sample is the ADC's
enum adc_ls_state { ADC_LS_OFF, ADC_LS_STARTING, ADC_LS_ON, ADC_LS_FAILED };
#define ADC_LS_TRIES 3U

void adc_ls_start(void);                   // from the beginning, with the ADC's group open
void adc_ls_sleep(void);                   // off, as stock does it, from ON only; adc_ls_start() wakes it
void adc_ls_poll(void);                    // every main-loop pass
enum adc_ls_state adc_ls_state(void);
void adc_ls_gain(int ch, uint16_t trim);   // sent in the next passes, or at the start's end
bool adc_ls_busy(void);                    // starting, or a gain is still on its way: a record now has the old one
// The bench's, with the ADC ON only: its own pattern, 82 and 7D, instead of samples (off by itself after ADC_LS_BENCH_MS),
// and each channel's clock delays, register 29's bits 6:1, until the next adc_ls_start(). Each is busy until its words are
// out; new delays take a whole start, 0.7 s, after which a pattern goes on
#define ADC_LS_BENCH_MS 60000U
bool adc_ls_pattern(bool on);
bool adc_ls_pattern_on(void);
bool adc_ls_delays(unsigned ch1, unsigned ch2);
unsigned adc_ls_delay(int ch);
// Of n samples of the pattern (82 five times, 7D five times) from number FIRST of a record on: how often each bit of the
// code is wrong. The piece with number 0, which comes first, finds where in the pattern the record begins
void adc_ls_lanes(const int8_t *v, unsigned n, uint32_t first, uint32_t wrong[8]);
void adc_ls_bench_end(void);  // samples again, with our delays
unsigned adc_ls_slips(void);               // times the samples slipped since the start: should stay 0

#endif
