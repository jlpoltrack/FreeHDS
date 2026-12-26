# hds2102_top's clocks, as hds2202s.sdc's. The core runs on pll's first output or front/pll's third, never on both; what passes
# between it, the ADC's side (a memory read some words behind the writing), the 500 MHz for the ADC (its switch only) and the
# 10 MHz watchdog is made for clocks apart.
create_clock -name clk_10m -period 100.000 -waveform {0.000 50.000} [get_ports {clk_10m}]
create_clock -name adc_ck -period 4.000 -waveform {0.000 2.000} [get_ports {adc_ck}]
derive_clocks
# 0.3 ns for jitter, as the other tops' constraints
set_clock_uncertainty -setup 0.3 [get_clocks {pll/pll.clkc[0] pll/pll.clkc[1] front/pll.clkc[2] front/pll.clkc[1] clk_10m}]
set_clock_groups -exclusive -group [get_clocks {clk_10m}] -group [get_clocks {pll/pll.clkc[0]}] -group [get_clocks {pll/pll.clkc[1]}] -group [get_clocks {front/pll.clkc[2]}] -group [get_clocks {adc_ck front/pll.clkc[0] front/pll.clkc[1]}]
set_false_path -from [get_ports {bus_a[*] bus_d[*] bus_nwe}]
# The read's way out, as timing.sdc's
set_max_delay 15.0 -to [get_ports {bus_d[*]}]
set_false_path -to [get_ports {lcd_clk lcd_rgb[*] fe_att[*] fe_gain[*] fe_dc[*] fe_bwl[*] fe_pos[*]}]
set_false_path -to [get_ports {lcd_hsync lcd_vsync lcd_de lcd_reset lcd_cs lcd_scl lcd_sda backlight buzzer probe_comp}]
set_false_path -to [get_ports {dac_d[*] dac_clk gen_off gen_range gen_offset meter[*]}]
set_false_path -to [get_ports {adc_clk[*] adc_sclk adc_sdat adc_sel_n[*] chip_sclk chip_sdat chip_sel_n adc_ctl[*]}]
