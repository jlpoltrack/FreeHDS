# The bus is asynchronous: bus_slave synchronises the strobes itself, so its inputs have no clock to be timed against.
# What must be short is the way from our output register, and from NE/NOE, to the data pads: docs/gateware-registers.md
# counts 15 ns for it.
create_clock -name clk_10m -period 100.000 -waveform {0.000 50.000} [get_ports {clk_10m}]
derive_clocks
set_false_path -from [get_ports {bus_a[*] bus_d[*] bus_ne bus_noe bus_nwe}]
set_max_delay 15.0 -to [get_ports {bus_d[*]}]
set_false_path -to [get_ports {px_strobe px_rgb[*]}]
