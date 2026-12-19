# fh_bench_top's (stage 3 on): timing.sdc without the outputs of the groups still shut
create_clock -name clk_10m -period 100.000 -waveform {0.000 50.000} [get_ports {clk_10m}]
derive_clocks
set_clock_uncertainty -setup 0.3 [all_clocks]
set_false_path -from [get_ports {bus_a[*] bus_d[*] bus_nwe}]
set_max_delay 15.0 -to [get_ports {bus_d[*]}]
set_false_path -to [get_ports {lcd_clk lcd_rgb[*] lcd_hsync lcd_vsync lcd_de lcd_reset lcd_cs lcd_scl lcd_sda backlight buzzer probe_comp}]
