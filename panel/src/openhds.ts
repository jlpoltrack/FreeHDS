// OpenHDS (Hardware-OpenHDS) specifics the shared code asks for.

// The panel's queries the HDS25S doesn't have (Hardware-OpenHDS tools/panel_cmd_probe.py): interleave and capture
// progress (no interleave switch, no slow gated records), thermocouple, OpenOSC's performance and memory reports.
export const OPENHDS_UNANSWERED = [
  'ACQ:INT?', 'ACQ:INT:STAT?', 'ACQ:PROG?', 'SYST:DMM:TEMP:UNIT?', 'SYST:DMM:TEMP:TYPE?', 'SYST:DMM:TEMP:CJUN?',
  'SYST:CLOC:MODE?', 'SYST:PERF?', 'SYST:MEM?', 'SYST:CAL:FACT?',
];
