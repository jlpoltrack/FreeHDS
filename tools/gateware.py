#!/usr/bin/env python3
"""The FPGA's gateware over USB (or BLE): its flash, loading it again, and the pin mapping. No probe.

    python tools/gateware.py status
    python tools/gateware.py keep              # once: stock's image also into the golden slot
    python tools/gateware.py test-golden       # once: empties the primary slot: does the FPGA fall back on golden?
    python tools/gateware.py restore           # stock's image back into the primary slot, from the golden one
    python tools/gateware.py prove             # once: stock's image written back over USB and checked
    python tools/gateware.py write IMAGE.bin   # an image of ours into the primary slot
    python tools/gateware.py reload [golden]   # the FPGA loads the primary (or golden) image now
    python tools/gateware.py map               # the pin mapping, with its gateware running (docs/gateware-pinmap.md)
    python tools/gateware.py read OUT.bin      # the whole flash, 2 MB
    python tools/gateware.py pack IMAGE.bin fpga.bin --build 8D942482   # no scope: for tools/oscupdate.py and the scope's
                                               # own installer (docs/gateware.md "Install from the scope")
    python tools/gateware.py pack hds2202s_top-unproven.bin fpga.bin --build 8D942482 --backup DUMP.bin   # an HDS2202S's:
                                               # proven against stock's image in that scope's own dump (docs/hds2202s.md)
    python tools/gateware.py check-crc         # no scope: is the backup's stock image the one the firmware knows?

Run with this repo's .venv. --backup names the FPGA flash dump that tools/re/backup.py made over SWD (it refuses an
HDS2202S: read makes that one's): the stock image is known by it, and nothing is written without it. The steps marked
once go in this order; write refuses anything but stock's image until prove has succeeded for this dump, any image that drives a ball it must not, and one for another board than
the scope's (its *IDN?; a model unknown here gets none). Stock's gateware can't load another image by itself: after a first write, switch the scope off and on.
How it works and what is untested: docs/gateware.md "Gateware store".
"""
import argparse
import base64
import hashlib
import json
import re
import sys
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path[:0] = [str(HERE / "host"), str(HERE / "re"), str(HERE / "re/fabric"), str(ROOT / "gateware/pinmap")]
import balls  # noqa: E402
import drivers  # noqa: E402
import fpgaio  # noqa: E402
import hds25s  # noqa: E402

PINMAP_SHA = "9ad32426e9606a266cc1cdcb74670e95ff27d1bd6af1b90b822a4379b9a81f0d"   # the mapping bitstream (docs/development.md)
SLOT, GOLDEN, SECTOR, HEAD, SIZE = 0xC0000, 0xD0000, 0x1000, 0x80, 0x200000  # src/fpgaflash.h, checked against INFO?
LINE, BLOCK = 160, 2048      # bytes in a PUT? line (256 characters) and a READ? block
START = bytes.fromhex("cc55aa33f000000600014c35")  # sync word and the EG4X20's IDCODE, after FF padding
JOB_S = 300.0                # the longest job: 192 sectors at 300 ms, and reading
TRIES = 8                    # lines in a row that got no further
BACK_S = 25.0                # after a reload: how long the scope may take to answer again
PEEK = 0x10000               # of a slot: enough to tell its image from another
LS_BOARD = 0x100             # in an HDS2202S image's map version (src/gwinstall.h GWI_BOARD_LS)
BOARDS = ("the HDS25, HDS242 and HDS272", "the HDS2202S")     # by whether it is the HDS2202S's
PINMAP = ROOT / "out/pinmap/pinmap.bin"
ERR = hds25s.HDS25SError


class Refused(ERR):
    pass


def image_ok(img: bytes) -> str | None:
    if not img or len(img) > SLOT:
        return f"{len(img)} bytes: an image has 1 to {SLOT}"
    body = img.lstrip(b"\xff")
    if not body.startswith(START) or len(img) - len(body) > 0x100:
        return "not a flash image for the EG4X20 (TD's .bin starts with FF, then CC 55 AA 33 and the IDCODE)"
    return None


def all_balls(img: bytes, what: str = "its") -> dict:
    """{ball: fpgaio's reading} of every ball, those the image doesn't use too."""
    try:
        bits, _ = fpgaio.parse(img, None)
    except (ValueError, IndexError) as e:
        raise ERR(f"{what} balls can't be read: {e}") from None
    read = fpgaio.decode(bits, fpgaio.load_db())
    if all(r["direction"] == "unused" for r in read.values()):
        raise ERR(f"no ball is used in {'it' if what == 'its' else what[:-2]}: not a design for this board, or it can't be read")
    return read


def used_balls(img: bytes) -> dict:
    """{ball: fpgaio's reading} of every ball the image uses."""
    return {b: r for b, r in all_balls(img).items() if r["direction"] != "unused"}


def map_needed(say=print):
    if not drivers.MAP.exists():
        raise ERR(f"{drivers.MAP} is missing, so what the image can drive can't be proven (docs/development.md)")
    if drivers.map_warning():
        say(drivers.map_warning())


def ls_balls(used: dict) -> bool:
    """An HDS2202S's image by its balls: K3 takes its converter's clock, a pair; the other boards' drive a relay there."""
    k3 = used.get("K3")
    return bool(k3 and k3["direction"] == "in" and k3["diff"])


def is_ls(img: bytes) -> bool:
    """An image for the HDS2202S. One that can't be read is none: balls_refused says so."""
    try:
        return ls_balls(used_balls(img))
    except ERR:
        return False


def stock_crc(ls: bool) -> int | None:
    """The CRC by which the firmware knows a board's stock image, None if src/ has none."""
    m = re.search(r"#define GWI_STOCK_CRC%s 0x(\w{8})U" % ("_LS" if ls else ""), (ROOT / "src/gwinstall.h").read_text())
    return int(m[1], 16) if m else None


def image_board(img: bytes, b) -> bool:
    """Whether an image to be written is the HDS2202S's: the backup B's own by its slot's CRC, else by its balls."""
    for ls in (False, True):
        if img == b.slot[:len(img)] and b.crc == stock_crc(ls):
            return ls
    return ls_balls(used_balls(img))    # one that can't be read raises: it is for no board


def scope_board(idn: str) -> bool:
    """Whether the scope that answers IDN is an HDS2202S; a model not known here (src/model.c) is refused."""
    f = (idn.split(",") + ["", ""])[:2]
    if f[0] == "FreeHDS" and re.fullmatch(r"HDS(25|242|252|272)S?", f[1]):
        return False
    if f[0] == "FreeHDS" and re.fullmatch(r"HDS2202S?", f[1]):
        return True
    raise ERR(f"the scope says it is {idn!r}, a model whose balls aren't known here: nothing written")


def ls_stock(dump) -> dict:
    """The balls of stock's image for the HDS2202S, from the dump of such a scope's FPGA flash: the primary slot's or the
    golden one's, whichever has the CRC the firmware knows. So no other image can stand in for it."""
    if not dump:
        raise ERR("this image is for the HDS2202S. What it can drive has to be proven against stock's image for that board, "
                  "which isn't in this repo: name the dump of that scope's FPGA flash with --backup (docs/hds2202s.md)")
    data = Path(dump).read_bytes()
    if len(data) != SIZE:
        raise ERR(f"{dump}: {len(data)} bytes, the FPGA's flash has {SIZE}")
    known = stock_crc(True)
    if known is None:
        raise ERR("src/gwinstall.h doesn't know the HDS2202S's stock image (GWI_STOCK_CRC_LS), so none can be told from another")
    for at in (0, GOLDEN):
        if zlib.crc32(data[at:at + SLOT]) == known:
            return all_balls(data[at:at + SLOT], "stock's")
    raise ERR(f"{dump}: neither slot holds the stock image the firmware knows for the HDS2202S (CRC {known:08X})")


def ls_differences(ours: dict, stock: dict) -> tuple[list[str], list[str]]:
    """Where an HDS2202S's image has a ball otherwise than stock's, and the balls stock drives and it doesn't. A ball goes out
    only where stock's does, both ways only the bus's data, each with stock's standard, strength, slew and pull. An input
    of stock's has stock's standard and pull, or if ours doesn't use it that pull, as a ball neither uses. What only ours
    reads is no matter."""
    bad, left = [], []
    for b, r in sorted(ours.items()):
        have, way = stock[b], r["direction"]
        its = have["direction"]
        if way not in ("in", "unused"):
            if way != its or way != ("in/out" if b in drivers.trace.DATA else "out"):
                bad.append(f"{b} ({way}, stock's {its})")
                continue
            keys = ("standard", "drive", "slew", "pull")
        elif its == "in" or way == its:
            keys = ("diff", "standard", "pull") if way == "in" else ("pull",)
        else:
            if its != "unused":
                left.append(b)
            continue
        bad += [f"{b} ({way}, {k} {told(r[k])}, stock's {its}, {told(have[k])})" for k in keys if r[k] != have[k]]
    return bad, left


def told(v) -> str:
    return "/".join(v) or "?" if isinstance(v, list) else v or "single"


def ls_refused(img: bytes, stock: dict, path: Path, not_driven: str, say=print):
    """Raises unless an HDS2202S's image can be held for stock's (ls_differences), its data balls drive in reads alone, and
    NOT_DRIVEN names exactly the balls that stock drives and it doesn't. Everything found is told at once."""
    ours = all_balls(img)
    bad, left = ls_differences(ours, stock)
    named = set(not_driven.replace(",", " ").split())
    out = {b for b, r in stock.items() if r["direction"] == "out"}
    if not bad:
        map_needed(say)
        bad = drivers.faults(str(path), out=out)
    why = [f"not as stock's image for the HDS2202S has them: {', '.join(bad)}"] if bad else []
    if set(left) - named:
        why.append("stock's image drives balls that this one leaves alone, and nothing but a pull holds what hangs on them then: " + ", ".join(
            f"{b} (stock's {stock[b]['direction']}, {told(stock[b]['standard'])}, drive {told(stock[b]['drive'])}, here "
            f"{ours[b]['direction']}, {ours[b]['pull']})" for b in left if b not in named)
            + f". Once each is known to do no harm: --not-driven {','.join(left)}")
    if named - set(left):
        why.append(f"--not-driven names {', '.join(sorted(named - set(left)))}, which stock doesn't drive or this image does")
    if why:
        raise ERR(f"{path}: " + "\n  ".join(why) + "\nNothing packed. Please send us this whole message (PR #7): it says nothing "
                  "of your scope but how Owon's image uses these balls")
    only = sorted(b for b, r in ours.items() if r["direction"] == "in" and stock[b]["direction"] == "unused")
    if only:
        say(f"note: this image reads {', '.join(only)}, which stock's doesn't use")
    if left:
        say(f"note: stock drives {', '.join(left)} and this image doesn't, as --not-driven allows")


def balls_refused(img: bytes, path: Path) -> list[str]:
    """The balls an image could drive beside the bus's data and the groups open so far (tools/re/fabric/drivers.py
    OPENED), and the data balls it could drive outside a read. The mapping gateware drives what it has found."""
    mapping = hashlib.sha256(img).hexdigest() == PINMAP_SHA
    allowed = set(balls.TWO_WAY if mapping else drivers.trace.DATA)
    out = set() if mapping else drivers.signal_balls(drivers.OPENED)
    used = used_balls(img)
    bad = [f"{b} ({r['direction']})" for b, r in used.items()
           if r["direction"] != "in" and not (b in allowed and r["direction"] == "in/out")
           and not (b in out and r["direction"] == "out")]
    if bad or mapping:
        return bad
    map_needed()
    return drivers.faults(str(path), out=out)


def part_end(at: int, n: int) -> int:
    """An image of n bytes goes from 0x1000 up, from 0x80 up, and its start last and whole (src/fpgaflash.c)."""
    return min(n, HEAD if at < HEAD else SECTOR if at < SECTOR else n)


class Backup:
    """The dump over SWD: stock's slot and its CRC."""

    def __init__(self, path: Path):
        if not path.exists():
            raise ERR(f"{path}: no backup there. Make it with tools/re/backup.py, or name it with --backup")
        data = path.read_bytes()
        if len(data) != SIZE:
            raise ERR(f"{path}: {len(data)} bytes, the FPGA's flash has {SIZE}")
        self.slot = data[:SLOT]
        why = image_ok(self.slot)
        if why:
            raise ERR(f"{path}: {why}")
        self.crc = zlib.crc32(self.slot)
        self.spare = data[GOLDEN:GOLDEN + SLOT]
        self.proof = path.with_name("fpgaflash-restore-proven.json")

    def notes(self) -> dict:
        """What was done with this dump: emptied, restored, proven."""
        try:
            d = json.loads(self.proof.read_text())
            return d if d["crc32"] == f"{self.crc:08X}" else {}
        except (OSError, ValueError, KeyError, TypeError):
            return {}

    def note(self, what: str):
        d = self.notes() | {"crc32": f"{self.crc:08X}", what: time.strftime("%Y-%m-%d %H:%M:%S")}
        self.proof.write_text(json.dumps(d) + "\n")

    def proven(self) -> bool:
        return "proven" in self.notes()


class Gateware:
    def __init__(self, scope, say=print):
        self.s, self.say = scope, say
        try:
            f = scope.query(":SYST:GATE:INFO?").split(",")
        except ERR as e:
            raise ERR(f"{e}: is this FreeHDS's main image, with :SYSTem:GATEware?") from None
        if len(f) != 6 or not all(x.strip().isdecimal() for x in f[2:]) or \
                [int(x) for x in f[2:5]] != [0, GOLDEN, SLOT] or int(f[5]) < LINE:
            raise ERR(f"another layout than this tool's: {f}")
        self.jedec, self.running = f[0], f[1]

    def clear_errors(self):
        for _ in range(20):
            if self.s.query(":SYST:ERR?").startswith("0"):
                break

    def accepted(self, cmd: str):
        e = self.s.query(":SYST:ERR?")
        if not e.strip():
            raise ERR(f"no answer to whether {cmd.split(' ')[0]} was accepted")
        if not e.startswith("0"):
            raise Refused(f"the scope refused {cmd.split(' ')[0]}: {e} (battery low without USB, a job running, the "
                      "flash still busy, or stock's gateware where ours is needed)")

    def order(self, cmd: str):
        self.clear_errors()
        self.s.write(cmd)
        self.accepted(cmd)

    def state(self) -> dict:
        for left in (2, 1, 0):  # asking changes nothing, so a lost reply costs only time
            try:
                f = self.s.query(":SYST:GATE:STAT?").split(",", 6)
                if len(f) == 7:
                    break
            except ERR:
                if not left:
                    raise
            self.s.link.drain()
        else:
            raise ERR(f"not a state: {f}")
        return dict(state=f[0], job=f[1], done=int(f[2]), total=int(f[3]), crc=int(f[4], 16), next=int(f[5]), why=f[6])

    def wait(self, what: str, until: str = "done") -> dict:
        end, shown = time.monotonic() + JOB_S, -1
        while True:
            st = self.state()
            if st["state"] == until:
                return st
            if st["state"] != "busy":
                raise ERR(f"{what}: {st['state']}, {st['why']}")
            part = 100 * st["done"] // max(st["total"], 1) // 10 * 10
            if part > shown:
                self.say(f"  {what}: {part} %")
                shown = part
            if time.monotonic() > end:
                raise ERR(f"{what}: still running after {JOB_S:.0f} s")
            time.sleep(0.1)

    def crc(self, addr: int, n: int) -> int:
        self.order(f":SYST:GATE:CRC {addr},{n}")
        return self.wait(f"reading {n // 1024} KB at {addr:#x}")["crc"]

    def read(self, addr: int, n: int) -> bytes:
        out = b""
        while len(out) < n:
            k = min(BLOCK, n - len(out))
            part = self.s.query_ieee(f":SYST:GATE:READ? {addr + len(out)},{k}")
            if len(part) != k:
                raise ERR(f"{len(part)} of {k} bytes at {addr + len(out):#x}")
            out += part
        if zlib.crc32(out) != self.crc(addr, n):
            raise ERR("what arrived has another CRC than the flash")
        return out

    def slots(self, stock_crc: int) -> tuple[bool, bool]:
        """Whether each slot holds stock's image: primary, golden."""
        return self.crc(0, SLOT) == stock_crc, self.crc(GOLDEN, SLOT) == stock_crc

    def keep(self, b: Backup):
        self.order(f":SYST:GATE:KEEP {b.crc:08X}")
        self.wait("copying stock's image to the golden slot")

    def restore(self, b: Backup):
        self.order(f":SYST:GATE:REST {b.crc:08X}")
        self.wait("copying the golden image back")

    def right_board(self, img: bytes, b: Backup):
        """The balls differ, and the firmware's write by a host doesn't look at them: refused before anything is erased."""
        idn = self.s.query("*IDN?")
        ours = image_board(img, b)
        if scope_board(idn) != ours:
            raise ERR(f"the image is for {BOARDS[ours]}, this scope is an {idn.split(',')[1]}: nothing written")

    def begin(self, img: bytes, b: Backup):
        self.right_board(img, b)
        self.order(f":SYST:GATE:BEG {len(img)},{zlib.crc32(img):08X},{b.crc:08X}")
        self.wait("checking golden, erasing the primary slot", "receiving")

    def write(self, img: bytes, b: Backup):
        self.begin(img, b)
        at, sent, stuck, shown = self.state()["next"], 0, 0, -1
        while sent < len(img):
            end = part_end(at, len(img))
            part = img[at:min(at + LINE, end)]
            after = (len(img) if sent + len(part) == len(img) else at + len(part) if at + len(part) < end
                     else HEAD if at >= SECTOR else 0)
            b64 = base64.b64encode(part).decode().rstrip("=")
            try:
                got = int(self.s.query(f":SYST:GATE:PUT? {at},{b64},{zlib.crc32(part):08X}"))
            except (ERR, ValueError):  # a lost or late reply: ask where it stands
                time.sleep(0.2)
                self.s.link.drain()
                st = self.state()
                if st["state"] != "receiving":
                    raise ERR(f"writing: {st['state']}, {st['why']}") from None
                got = st["next"]
            if got == after:
                at, sent, stuck = after, sent + len(part), 0
            elif got == at and stuck < TRIES:
                stuck += 1
            else:
                raise ERR(f"writing stopped at {at:#x}: the scope wants {got:#x}")
            if 100 * sent // len(img) // 10 > shown:
                shown = 100 * sent // len(img) // 10
                self.say(f"  writing: {shown * 10} %")
        self.order(":SYST:GATE:END")
        self.wait("checking what was written")

    def reload(self, which: str) -> tuple[float, str]:
        """Sends it and closes the link: when it was sent, and what the link said as the scope left. A scope that takes
        the command leaves at once, before it answers ERR? (src/main.c), so only a refusal gets an answer; that it
        did start over is checked afterwards (back())."""
        cmd, gone = f":SYST:GATE:REL {which}", ""
        self.clear_errors()
        sent = time.monotonic()
        self.s.write(cmd)  # an error here is a real one: the command did not arrive
        try:
            self.accepted(cmd)
        except Refused:
            raise
        except (ERR, OSError) as e:
            gone = str(e)
        hang_up(self.s)
        return sent, gone

    def uptime(self) -> float:
        """Seconds since the main image started (struct status in src/main.c: millis at +8)."""
        data = self.s.query_ieee(":DEB:STAT?")
        if len(data) < 12:
            raise ERR(f"a status block of {len(data)} bytes")
        return int.from_bytes(data[8:12], "little") / 1000

    def expected(self) -> str:
        """What runs when the primary image does, judged by its start: golden is always stock's."""
        if self.crc(0, PEEK) == self.crc(GOLDEN, PEEK):
            return "stock"
        if PINMAP.exists():
            img = PINMAP.read_bytes()[:PEEK]
            if img and self.crc(0, len(img)) == zlib.crc32(img):
                return "none"
        return "freehds"


def hang_up(scope):
    """Closes a link whose other end may be gone."""
    try:
        scope.close()
    except (ERR, OSError):
        pass


def back(connect, sent: float, gone: str = "", say=print, seconds: float = BACK_S) -> Gateware:
    """The scope once it answers again after a reload sent at `sent`: started over, so up for less time than that."""
    time.sleep(1.0)
    while True:
        s = None
        try:
            s = connect()
            g = Gateware(s, say)
            if g.uptime() < time.monotonic() - sent:
                return g
            raise ERR("it answers, but did not start over")
        except (ERR, OSError) as e:
            if s is not None:
                hang_up(s)
            if time.monotonic() - sent > seconds:
                raise ERR(f"reload sent, but the scope is not back after {seconds:.0f} s: {e}"
                          + (f" (as it left: {gone})" if gone else "")) from None
        time.sleep(0.5)


def check_crc(path: Path, say=print) -> int:
    """Is the backup's stock image one the firmware knows, either board's (GWI_STOCK_CRC, _LS)? Reads the file, says
    match, and for which board if it is the HDS2202S's, or no match."""
    crc = Backup(path).crc
    if crc == stock_crc(False):
        say("match")
    elif crc == stock_crc(True):
        say(f"match, for {BOARDS[True]}")
    else:
        say("no match")
        return 1
    return 0


def pack(a, say=print) -> int:
    """An image as the scope stores it (src/gwstore.h), after the same proof of what it can drive as write asks for."""
    img = Path(a.file).read_bytes()
    why = image_ok(img)
    if why:
        raise ERR(f"{a.file}: {why}")
    pad = len(img) - len(img.lstrip(b"\xff"))
    if pad + len(START) > HEAD:  # the start is programmed last, whole, from the first HEAD bytes (release review)
        raise ERR(f"{a.file}: its start lies past the first {HEAD:#x} bytes ({pad} bytes of FF before it)")
    if hashlib.sha256(img).hexdigest() == PINMAP_SHA:
        raise ERR("the mapping gateware is for the bench: write it")
    ls, version = is_ls(img), a.map_version
    if ls:
        ls_refused(img, ls_stock(getattr(a, "backup", None)), Path(a.file), a.not_driven or "", say)
        version |= LS_BOARD
    elif getattr(a, "not_driven", None):
        raise ERR(f"{a.file}: --not-driven is for an HDS2202S's image, and this isn't one")
    elif version & LS_BOARD:
        raise ERR(f"{a.file}: map version {version} is an HDS2202S's, the image isn't")
    bad = [] if ls else balls_refused(img, Path(a.file))
    if bad:
        raise ERR(f"{a.file}: it can drive balls that nothing of ours may drive: {', '.join(bad)}")
    for rec in (Path(a.file).with_suffix(".json"), Path(a.file).with_name("summary.json")):  # gw_build.py's, a copy or its own
        if rec.exists():
            built = json.loads(rec.read_text())["build"]
            if int(built, 16) != int(a.build, 16):
                raise ERR(f"{a.file}: {rec.name} says BUILD {built}, not {a.build.upper()}: the scope would wait for an ID that never comes")
            break
    words = (int.from_bytes(b"OSGW", "little"), 1, len(img), zlib.crc32(img), int(a.build, 16), version)
    head = b"".join(w.to_bytes(4, "little") for w in words).ljust(60, b"\0")
    data = head + zlib.crc32(head).to_bytes(4, "little") + img
    Path(a.out).write_bytes(data)
    say(f"{a.out}: BUILD {a.build.upper()}, {len(data)} bytes, SHA-256 {hashlib.sha256(data).hexdigest()}"
        + (f"; map version {version}, proven against the dump's stock image" if ls else ""))
    return 0


def command(a, connect, say=print) -> int:
    g = Gateware(connect(), say)
    if a.cmd == "read":
        Path(a.file).write_bytes(g.read(0, SIZE))
        say(f"{a.file}: {SIZE} bytes, SHA-256 {hashlib.sha256(Path(a.file).read_bytes()).hexdigest()}")
        return 0
    if a.cmd == "map":
        if g.running != "none":
            raise ERR(f"refused: {g.running}'s gateware runs, not the mapping one, and would take the codes for writes")
        data = g.s.query_ieee(":SYST:GATE:MAP?", 15000)
        out = Path(a.file or ROOT / "out/pinmap/result.bin")
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(data)
        import decode
        return int(decode.decode(data, out.with_suffix(".csv")))
    if a.cmd == "reload":
        golden = a.file == "golden"
        sent, gone = g.reload("GOLD" if golden else "PRIM")
        g = back(connect, sent, gone, say)
        try:
            say(f"the scope is back after {time.monotonic() - sent:.0f} s; gateware running: {g.running}")
            want = "stock" if golden else g.expected()
        finally:
            hang_up(g.s)
        if g.running != want:
            raise ERR(f"{g.running} runs, but the {a.file or 'primary'} slot holds "
                      + {"stock": "stock's image", "none": "the mapping gateware", "freehds": "another image than stock's"}[want]
                      + (": the FPGA fell back on golden" if g.running == "stock" else ""))
        return 0
    b = None
    try:
        b = Backup(Path(a.backup))
    except ERR as e:
        if a.cmd != "status":
            raise
        say(str(e))
    if a.cmd == "status":
        say(f"flash {g.jedec}, gateware running: {g.running} (none: nothing known answers, as with the mapping gateware)")
        if b:
            for name, stock in zip(("primary", "golden"), g.slots(b.crc)):
                say(f"{name} slot: {'stock image, as in the backup' if stock else 'not the stock image'}")
            say("writing stock back: " + ("proven" if b.proven() else "not proven yet (prove)"))
        return 0
    if a.cmd == "keep":
        if b.spare.strip(b"\xff") and b.spare != b.slot:
            raise ERR("the backup has something else where the golden slot goes: look at it first")
        g.keep(b)
        say("the golden slot holds stock's image")
    elif a.cmd == "prove":
        if not g.slots(b.crc)[1]:
            raise ERR("the golden slot is not stock's image: keep first")
        if "restored" not in b.notes():
            raise ERR("test-golden and restore first: they show that a write cut short can be put right")
        g.write(b.slot, b)
        if g.read(0, SLOT) != b.slot:
            raise ERR("the primary slot differs from the backup")
        b.note("proven")
        say("stock's image written back and read back whole. Switch the scope off and on: it must work as before")
    elif a.cmd == "test-golden":
        if g.slots(b.crc) != (True, True):
            raise ERR("both slots must hold stock's image: keep first, or restore")
        g.right_board(b.slot, b)    # before the note, which says that the slot was emptied
        b.note("emptied")
        g.begin(b.slot, b)
        say("the primary slot is empty. Switch the scope off and on, then run status: 'stock' means the fallback works, "
            "'none' that it doesn't. Either way run restore afterwards")
    elif a.cmd == "write":
        img = Path(a.file).read_bytes()
        why = image_ok(img)
        if why:
            raise ERR(f"{a.file}: {why}")
        if not b.proven() and img != b.slot[:len(img)]:
            raise ERR("writing stock's image back is not proven for this backup yet: run prove first (AGENTS.md)")
        if img != b.slot[:len(img)]:
            bad = balls_refused(img, Path(a.file))
            if Path(a.file).read_bytes() != img:    # the proof reads the file again
                raise ERR(f"{a.file} changed while it was checked")
            if bad:
                raise ERR(f"{a.file}: it can drive balls that nothing of ours may drive: {', '.join(bad)}")
        g.write(img, b)
        say("written and checked. " + ("Switch the scope off and on to load it: stock's gateware can't by itself" if g.running == "stock"
                                       else "Load it with reload"))
    elif a.cmd == "restore":
        g.restore(b)
        if "emptied" in b.notes():
            b.note("restored")
        say("stock's image is back in the primary slot. Load it with reload, or switch the scope off and on")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices="status keep prove test-golden write reload map restore read pack check-crc".split())
    ap.add_argument("file", nargs="?", help="write: the image; read, map: where to put it; reload: golden; pack: the image")
    ap.add_argument("out", nargs="?", help="pack: the file to make")
    ap.add_argument("--build", help="pack: the image's build ID, 8 hex digits (tools/gw_build.py; docs/development.md)")
    ap.add_argument("--map-version", type=int, default=1, help="pack: its VERSION register (default 1; an HDS2202S's gets 256 more)")
    ap.add_argument("--backup", help="the FPGA flash's dump (default: the only out/backup/*/fpgaflash.bin, else out/firmware/'s;"
                                    " pack needs it for an HDS2202S's image, and has no default)")
    ap.add_argument("--not-driven", metavar="BALL,BALL", help="pack, an HDS2202S's image: the balls that stock's image drives and "
                                                              "this one may leave alone, each named (the refusal lists them)")
    ap.add_argument("--ble", nargs="?", const="HDS25S", help="over the BLE bridge (its name)")
    a = ap.parse_args(argv)
    if a.cmd == "pack":
        if not a.file or not a.out or not a.build or len(a.build) != 8 or a.build.strip("0123456789abcdefABCDEF"):
            ap.error("pack needs the image, the file to make and --build with 8 hex digits")
        try:
            return pack(a)
        except (ERR, OSError) as e:
            print(f"FAIL: {e}", file=sys.stderr)
            return 1
    made = sorted(ROOT.glob("out/backup/*/fpgaflash.bin"))
    if not a.backup and len(made) > 1:
        ap.error("several backups: name this scope's with --backup\n  " + "\n  ".join(map(str, made)))
    a.backup = a.backup or (made[0] if made else ROOT / "out/firmware/fpgaflash.bin")
    if a.cmd == "check-crc":
        try:
            return check_crc(Path(a.backup))
        except (ERR, OSError) as e:
            print(f"FAIL: {e}", file=sys.stderr)
            return 1
    if a.cmd in ("write", "read") and not a.file:
        ap.error(f"{a.cmd} needs a file")
    if a.cmd == "reload" and a.file not in (None, "golden", "primary"):
        ap.error("reload takes golden or primary")
    try:
        return command(a, lambda: hds25s.HDS25S(ble=a.ble) if a.ble else hds25s.HDS25S())
    except (ERR, OSError) as e:
        print(f"FAIL: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
