"""tests/ls_stock.h, tests/ls_stock_gen.h and tests/ls100_stock.h: what stock's firmware V2.5.1 writes on an HDS2202S (converter, sample clock, front end,
generator), taken from an emulator, for a MADE-UP calibration record (made_up() below). No scope is needed and no unit's data goes in.

    ls_stock_tables.py OPENHDS MCU_APP OUT ls       writes OUT/ls_stock.h       (about a minute)
    ls_stock_tables.py OPENHDS MCU_APP OUT gen      writes OUT/ls_stock_gen.h   (about a minute)
    ls_stock_tables.py OPENHDS MCU_APP OUT ls100    writes OUT/ls100_stock.h, the same on an HDS2102S, board _LS, whose V4.7.1 is this program

OPENHDS   a clone of https://github.com/FromAtotheZ/OpenHDS: its emulator, tools/emu, runs the program (needs the package unicorn)
MCU_APP   the program out of Owon's update file for the HDS2202S V2.5.1: python OPENHDS/tools/upp_tool.py unpack Scope.upp FOLDER
          writes it as FOLDER/mcu_app.bin. Neither file comes with this script.
          Scope.upp    SHA-256 b9e43a92cac33164d4affb9817406eafe28b4de599d1bfce6d4484150a42d0d7
          mcu_app.bin  SHA-256 23f322cc4e8a143450fb2d9317530d2cc31cbee430ed073ee417b1fd859151c8"""
import hashlib, os, struct, sys
if len(sys.argv) != 5 or sys.argv[4] not in ("ls", "gen", "ls100"): sys.exit(__doc__)
OPENHDS, IMAGE, OUT, WHAT = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3]), sys.argv[4]
MODEL = "HDS2102S" if WHAT == "ls100" else "HDS2202S"
if hashlib.sha256(open(IMAGE, "rb").read()).hexdigest() != "23f322cc4e8a143450fb2d9317530d2cc31cbee430ed073ee417b1fd859151c8": sys.exit(IMAGE + " isn't V2.5.1's program")
sys.path.insert(0, OPENHDS); os.chdir(OPENHDS)
from tools.emu import hardware as H, Machine
FACTORY, LEN = 0x0807D800, 0x674

def made_up():
    r = bytearray(LEN)
    def text(o, s): r[o:o + len(s)] = s.encode()
    def u16(o, *v):
        for k, x in enumerate(v): struct.pack_into("<H", r, o + 2 * k, x & 0xFFFF)
    text(0, "HDS200 "); text(0x14, "V2.5.1"); text(0x28, "00000000"); text(0x3C, MODEL + "_LS"); text(0x50, MODEL); text(0x64, "OWON"); text(0x119, "V2")
    for o in (0x7B, 0x7C, 0x7E, 0x8C, 0x118): r[o] = 1
    r[0xC8:0xD0] = b"\x01" * 8
    r[0x1EA] = 21                                                  # the converter's clock delays
    u16(0x1EC, 300, -40, -80, -20, 60, 140, 220)                   # the generator's flatness, 0.01 %: at 30, 1, 5, 10, 15, 20, 25 MHz
    u16(0x202, *(0x4400 + 0x11 * k for k in range(10)))            # the position DAC at -75 and at +75 counts, CH1, CH2
    u16(0x222, *(0x4500 - 0x13 * k for k in range(10)))
    u16(0x242, *(0x3600 - 0x17 * k for k in range(10)))
    u16(0x262, *(0x3500 + 0x1D * k for k in range(10)))
    u16(0x282, *(5 + 12 * k for k in range(10)))                   # the converter's gain, 0 to 127
    u16(0x2A2, *(122 - 13 * k for k in range(10)))
    u16(0x46A, 2, 0x2000, 0x1800)                                  # the generator: two ranges, their codes; then mV (nominal: stock has
    u16(0x476, 20, 1000, 500, 25000, 501, 2500, 5000, 24000)       # them in the program too) and code at each end
    struct.pack_into("<iiii", r, 0x4A0, -1000, 0x2800, 1000, 0x1800)  # its offset's code at -1 V and at +1 V (nominal too)
    return bytes(r)

LOG = []; real = H.Fpga.write
H.Fpga.write = lambda self, reg, value: (LOG.append((M.ms, reg, value)), real(self, reg, value))[1]
M = Machine(IMAGE, boot=False, cache=False)
REC = made_up()
M.uc.mem_write(FACTORY, REC)
M.boot(12000, cache=False)
assert bytes(M.uc.mem_read(FACTORY, LEN)) == REC, "the program wrote the record"
if WHAT != "gen":
    boot = []
    def pairs(rows):
        out = []
        for t, reg, v in rows:
            if reg in (0xFA, 0xFE): low = v
            elif reg == 0xFB: out.append((t, "CHIP", v << 16 | low))
            elif reg == 0xFF: out.append((t, "ADC", v << 16 | low))
            elif reg == 0xF9 and not (out and out[-1][1:] == ("CTL", v)): out.append((t, "CTL", v))   # written twice each time
        return out
    boot = pairs(LOG)
    def ask(cmd, wait=700):
        LOG.clear(); r = M.scpi(cmd); M.wait_ms(wait); return r
    for ch in (1, 2):
        ask(f":CH{ch}:PROBe 1X"); ask(f":CH{ch}:OFFSet 0"); ask(f":CH{ch}:DISPlay ON")
    print("probe", ask(":CH1:PROBe?"), "offset", ask(":CH1:OFFSet?"), ask(":CH2:OFFSet?"), "bw", ask(":CH1:BANDwidth?"))
    S = "10mV 20mV 50mV 100mV 200mV 500mV 1V 2V 5V 10V".split(); rows = []
    for ch in (1, 2):
        ask(f":CH{ch}:SCALe 1V")
        for i, s in enumerate(S):
            ask(f":CH{ch}:SCALe {s}")
            words = [v for _, r, v in LOG if r == 0xFE][:6]; tops = [v for _, r, v in LOG if r == 0xFF][:6]
            g = [v for _, r, v in LOG if r == 0x58]; a = [v for _, r, v in LOG if r == 0x2A]; p = [v for _, r, v in LOG if r == 0x4F + ch]
            assert len(words) == 6 and g and a and p, (ch, s, words, g, a, p, M.scpi(f":CH{ch}:SCALe?"))
            rows.append((ch, i, a[-1], g[-1], p[-1], [t << 16 | w for t, w in zip(tops, words)]))
    extra = []
    for cmd in (":CH1:COUPling AC", ":CH1:COUPling GND", ":CH1:COUPling DC", ":CH2:COUPling AC", ":CH2:COUPling GND", ":CH2:COUPling DC",
                ":CH1:BANDwidth ON", ":CH1:BANDwidth OFF", ":CH2:BANDwidth ON", ":CH2:BANDwidth OFF"):
        ask(cmd); extra.append((cmd, [f"{r:02X}={v:04X}" for _, r, v in LOG if r in (0x29, 0x2E)]))
    TIMER = 0x200003A4                              # ms until the converter goes off, of 300,000; then the words again and again: once taken
    M.key(5); M.wait_ms(1500)                       # the multimeter
    print("mode", M.scpi(":MODe?"), "timer", struct.unpack("<I", bytes(M.uc.mem_read(TIMER, 4)))[0])
    M.uc.mem_write(TIMER, struct.pack("<I", 200)); LOG.clear(); M.wait_ms(700)
    asleep = pairs(r for r in LOG if r[1] not in (0xFE, 0xFF))[:12]; asleep = [(t - asleep[0][0], k, v) for t, k, v in asleep]
    with open(os.path.join(OUT, "ls_stock.h" if WHAT == "ls" else "ls100_stock.h"), "w", newline="\n") as f:
        f.write(f"// What stock's firmware ({'V2.5.1' if WHAT == 'ls' else 'V4.7.1'}) writes to an {MODEL}'s converter, sample clock and front end, from an emulator, with a\n"
                "// made-up calibration record (stock_record, no unit's values): registers and times only. Generated: don't edit.\n#include <stdint.h>\n"
                "enum { STOCK_CHIP, STOCK_CTL, STOCK_ADC };\n// The start: ms, the port (the clock's chip, F9, the converter), the word\n"
                "static const struct { uint32_t at; int to; uint32_t word; } stock_boot[] = {\n")
        for t, k, v in boot: f.write(f"    {{{t}, STOCK_{k}, 0x{v:08X}U}},\n")
        f.write("};\n// The converter off, five minutes after the scope's screen was left\nstatic const struct { uint32_t at; int to; uint32_t word; } stock_down[] = {\n")
        for t, k, v in asleep: f.write(f"    {{{t}, STOCK_{k}, 0x{v:08X}U}},\n")
        f.write("};\n// A channel's range (0 = 10 mV ... 9 = 10 V, 1X, at the middle): 2A, 58 (both channels' as they stand), its position DAC, the ADC's words\n"
                "static const struct { int ch; unsigned range; uint16_t att, gain, pos; uint32_t adc[6]; } stock_range[] = {\n")
        for ch, i, a, g, p, w in rows: f.write(f"    {{{ch}, {i}, 0x{a:X}, 0x{g:02X}, 0x{p:04X}, {{{', '.join(f'0x{x:07X}U' for x in w)}}}}},\n")
        f.write("};\n// And of the other settings:\n")
        for c, l in extra: f.write(f"// {c}: {' '.join(l)}\n")
        f.write("static const uint8_t stock_record[0x674] = {\n")
        for k in range(0, LEN, 24): f.write("    " + ", ".join(f"0x{b:02X}" for b in REC[k:k + 24]) + ",\n")
        f.write("};\n")
    print(len(boot), "boot words,", len(rows), "ranges"); [print(*e) for e in extra]
else:
    TABLES = {}; last = {}
    def table(name):                                # the wave table written last: every 64th of its 8192 values (the ramp's, rising for 25 %, are 8191)
        t = [v for _, r, v in LOG if r == 0x84][-8192:]
        if len(t) >= 8191: TABLES[name] = t[::64]
        print(name, "table", len(t), "values")
    def ask(cmd, wait=250):
        r = M.scpi(cmd); M.wait_ms(wait); return r
    def do(cmd):
        LOG.clear(); r = ask(cmd)
        for _, reg, v in LOG: last[reg] = v
        return r
    rows = []; LOG.clear(); ask(":FUNCtion RAMP", 1500); LOG.clear(); ask(":FUNCtion:SYMMetry 25", 1500); table("ramp"); LOG.clear(); ask(":FUNCtion SINE", 1500); table("sine"); do(":CHANnel ON")
    def take(mv, off, f, load, on):
        got_a = float(M.scpi(":FUNCtion:AMPLitude?")) * 1000; got_o = float(M.scpi(":FUNCtion:OFFSet?")) * 1000; got_f = float(M.scpi(":FUNCtion:FREQuency?"))
        if abs(got_f - f) > 20 or abs(got_a - mv) > 10 or abs(got_o - off) > 11: print("refused", mv, off, f, load, "has", got_a, got_o, got_f); return
        row = (round(got_a), round(got_o), round(got_f), load, on, last[0x54], last[0x5B], last[0x56])     # what it made of it (10 mV steps)
        if row not in rows: rows.append(row)
    for load in (0, 50):
        do(":FUNCtion:LOAD " + ("50" if load else "OFF"))
        do(":FUNCtion:FREQuency 1000"); do(":FUNCtion:OFFSet 0V")
        for mv in ((20, 30, 50, 99, 100, 101, 150, 200, 250, 400, 500, 501, 510, 700, 1000, 1500, 2000, 2500, 3000, 4000, 5000) if not load else (10, 20, 49, 50, 100, 125, 250, 251, 500, 1000, 2500)):
            do(f":FUNCtion:AMPLitude {mv / 1000}V"); take(mv, 0, 1000, load, 1)
        for mv, off in (((1000, 500), (1000, -500), (1000, 2000), (1000, -2000), (100, 1), (100, -1), (100, 2450)) if not load else ((500, 250), (500, -250), (500, 1000))):
            do(":FUNCtion:OFFSet 0V"); do(f":FUNCtion:AMPLitude {mv / 1000}V"); do(f":FUNCtion:OFFSet {off / 1000}V"); take(mv, off, 1000, load, 1)
        do(":FUNCtion:OFFSet 0V")
        for mv in (1000, 2000) if not load else (1000,):
            do(f":FUNCtion:AMPLitude {mv / 1000}V")
            for f in (999999, 1000000, 2000000, 4999999, 5000000, 7500000, 10000000, 12345678, 15000000, 17500000, 20000000, 22500000, 24999999, 25000000):
                do(f":FUNCtion:FREQuency {f}"); take(mv, 0, f, load, 1)
        do(":FUNCtion:FREQuency 1000")
    print(len(rows), "rows")
    for r in rows[:12]: print("%5d mV %6d mV %9d Hz load %2d on %d  54=%04X 5B=%04X 56=%04X" % r)
    with open(os.path.join(OUT, "ls_stock_gen.h"), "w", newline="\n") as f:
        f.write("// What stock's firmware (V2.5.1) writes to an HDS2202S's generator, from an emulator, with ls_stock.h's made-up calibration\n"
                "// record (no unit's values). Generated: don't edit.\n#include <stdint.h>\n"
                "// The levels: amplitude and offset as set (at the load), the sine's frequency, the load (0 open), then 54, 5B, 56\n"
                "static const struct { int amp, off; long hz; unsigned load; uint16_t r54, r5b, r56; } stock_gen[] = {\n")
        for a, o, hz, l, on, x, y, z in rows: f.write(f"    {{{a}, {o}, {hz}, {l}, 0x{x:04X}, 0x{y:04X}, 0x{z:04X}}},\n")
        f.write("};\n// Every 64th value of the wave tables\n")
        for k, t in TABLES.items():
            f.write(f"static const uint16_t stock_{k}[128] = {{\n")
            for i in range(0, 128, 16): f.write("    " + ", ".join(f"0x{v:04X}" for v in t[i:i + 16]) + ",\n")
            f.write("};\n")
