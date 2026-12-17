# Anlogic TD batch flow, run by tools/gw_build.py in a folder holding rtl/, constraints/ and sources.tcl (the list of
# Verilog files). A bitstream is written only when constraints/pins.adc exists (constraints/README.md); without it the
# traced balls (pins-traced.adc, made by gw_build.py) serve placement and timing.
import_device eagle_20.db -package EG4X20BG256
source sources.tcl
read_hdl -file $sources -top fh_top
set pins [file exists constraints/pins.adc]
read_adc [expr {$pins ? "constraints/pins.adc" : "pins-traced.adc"}]
optimize_rtl
report_area -file rtl.area
read_sdc constraints/timing.sdc
optimize_gate
legalize_phy_inst
report_area -file gate.area
place
route
report_area -io_info -file route.area
update_timing -mode final
report_timing_summary -file route.timing
check_timing -verbose -file check.timing
report_timing_exception -file exception.timing
# TD folds the multi-boot cell into its own config_inst
puts "FREEHDS: rebootn reaches: [get_cells -of [get_nets {reload/rebootn}]]"
if {$pins} {
    bitgen -bit fh_top.bit -bin fh_top.bin -no_date_info
} else {
    puts "FREEHDS: no pins.adc, so no bitstream"
}
puts "FREEHDS: build finished"
