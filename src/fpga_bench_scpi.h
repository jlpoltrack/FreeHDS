// The bench commands on our gateware (docs/scpi.md "Debug commands"): rows of debug_scpi.c's table, kept here so the
// host test can register the same ones.
#ifndef FPGA_BENCH_SCPI_H
#define FPGA_BENCH_SCPI_H

#include "scpi.h"

int fpga_bench_q_bus(const scpi_req_t *req, scpi_out_t *out);
int fpga_bench_s_phase(const scpi_req_t *req);
int fpga_bench_q_phase(const scpi_req_t *req, scpi_out_t *out);
int fpga_bench_s_edge(const scpi_req_t *req);
int fpga_bench_q_edge(const scpi_req_t *req, scpi_out_t *out);
int fpga_bench_s_pos(const scpi_req_t *req);
int fpga_bench_q_pos(const scpi_req_t *req, scpi_out_t *out);
int fpga_bench_s_pattern(const scpi_req_t *req);
int fpga_bench_q_pattern(const scpi_req_t *req, scpi_out_t *out);
int fpga_bench_s_delays(const scpi_req_t *req);
int fpga_bench_q_delays(const scpi_req_t *req, scpi_out_t *out);
int fpga_bench_q_lanes(const scpi_req_t *req, scpi_out_t *out);
int fpga_bench_q_adc(const scpi_req_t *req, scpi_out_t *out);
int fpga_bench_s_end(const scpi_req_t *req);

#define FPGA_BENCH_SCPI_CMDS                                          \
    {":DEBug:FPGA:BUS", NULL, fpga_bench_q_bus, NULL},                \
    {":DEBug:ADC:PHASe", fpga_bench_s_phase, fpga_bench_q_phase, NULL}, \
    {":DEBug:ADC:EDGE", fpga_bench_s_edge, fpga_bench_q_edge, NULL},  \
    {":DEBug:ADC:POSition", fpga_bench_s_pos, fpga_bench_q_pos, NULL}, \
    {":DEBug:ADC:PATTern", fpga_bench_s_pattern, fpga_bench_q_pattern, NULL}, \
    {":DEBug:ADC:DELays", fpga_bench_s_delays, fpga_bench_q_delays, NULL}, \
    {":DEBug:ADC:LANes", NULL, fpga_bench_q_lanes, NULL},            \
    {":DEBug:ADC:STATe", NULL, fpga_bench_q_adc, NULL},               \
    {":DEBug:ADC:END", fpga_bench_s_end, NULL, NULL}

#endif
