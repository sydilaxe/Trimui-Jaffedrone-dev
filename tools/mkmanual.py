#!/usr/bin/env python3
"""The Jaffedrone manual as a PDF: each page shows a TrimUI Brick, drawn
(a schematic, not to scale), with the app's own screen on it and the
buttons for each command lit and numbered; the Brick Pro's pages add its
two sticks.

usage: mkmanual.py SHOTS_DIR OUT.pdf
         SHOTS_DIR holds the screenshots `build/jd_test` writes (play.ppm, ...)
       mkmanual.py --check OUT.pdf
         fails if the manual is older than what it is made from

The manual carries a fingerprint of its sources (INPUTS: the screens and
controls, the version, this script); --check compares it with the files
now, so CI catches a change that was not followed by `make manual`.
"""
import hashlib
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
# what the manual shows: change any of these and the manual must be rebuilt
INPUTS = ["src/ui.c", "src/ui_midi.c", "src/ui_draw.c", "src/ui_help.c", "src/ui_int.h", "src/engine.h", "src/midi.h", "src/update.h", "src/logo_data.h", "tools/mkmanual.py", "dist/Jaffedrone/splash.jdi"]


def fingerprint():
    h = hashlib.sha256()
    for f in INPUTS:
        h.update(f.encode() + b"\0" + open(os.path.join(ROOT, f), "rb").read())
    return h.hexdigest()[:16]


def check(pdf):
    want = "jdmanual-" + fingerprint()
    data = open(pdf, "rb").read()
    if want.encode() in data:
        print("manual is up to date (%s)" % want)
        return 0
    print("the manual is out of date: run `make manual` and commit %s" % os.path.relpath(pdf, ROOT))
    return 1

if __name__ == "__main__" and len(sys.argv) > 2 and sys.argv[1] == "--check":
    sys.exit(check(sys.argv[2]))  # needs nothing but Python

from PIL import Image
from reportlab.lib import colors
from reportlab.lib.enums import TA_CENTER
from reportlab.lib.pagesizes import letter
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.units import mm
from reportlab.lib.utils import ImageReader
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.platypus import (Flowable, PageBreak, Paragraph, SimpleDocTemplate, Spacer, Table,
                                TableStyle)

FONT_DIR = "/usr/share/fonts/truetype/dejavu"
pdfmetrics.registerFont(TTFont("Sans", os.path.join(FONT_DIR, "DejaVuSans.ttf")))
pdfmetrics.registerFont(TTFont("Sans-Bold", os.path.join(FONT_DIR, "DejaVuSans-Bold.ttf")))
pdfmetrics.registerFont(TTFont("Mono", os.path.join(FONT_DIR, "DejaVuSansMono.ttf")))

# the app's palette
CEDAR = colors.HexColor("#b26a3e")
SLATE = colors.HexColor("#4a525e")
SLATE_D = colors.HexColor("#2c323c")
COPPER = colors.HexColor("#b3875c")
INK = colors.HexColor("#22262e")
DIM = colors.HexColor("#6b6f7a")
PAPER = colors.HexColor("#faf8f4")
BODY = colors.HexColor("#e6e3dc")
BODY_EDGE = colors.HexColor("#a9a59c")
KEY = colors.HexColor("#5b616c")

H1 = ParagraphStyle("h1", fontName="Sans-Bold", fontSize=20, leading=24, textColor=SLATE_D, spaceAfter=4)
H2 = ParagraphStyle("h2", fontName="Sans-Bold", fontSize=12.5, leading=16, textColor=CEDAR, spaceBefore=8,
                    spaceAfter=3)
P = ParagraphStyle("p", fontName="Sans", fontSize=9.5, leading=13.2, textColor=INK, spaceAfter=5)
SMALL = ParagraphStyle("s", parent=P, fontSize=8.3, leading=11, textColor=DIM)
CELL = ParagraphStyle("c", parent=P, fontSize=8.8, leading=11.4, spaceAfter=0)
CELLB = ParagraphStyle("cb", parent=CELL, fontName="Sans-Bold")
CAP = ParagraphStyle("cap", parent=SMALL, alignment=TA_CENTER)


# ------------------------------------------------------------------ logo
def logo_polys():
    src = open(os.path.join(ROOT, "src", "logo_data.h")).read()
    d = {k: int(v) for k, v in re.findall(r"#define (LOGO_\w+) (\d+)", src)}
    starts = [int(x) for x in re.search(r"logo_start\[[^\]]*\] = \{([^}]*)\}", src).group(1).split(",")]
    pts = [(int(a), int(b)) for a, b in re.findall(r"\{(-?\d+), (-?\d+)\}", src.split("logo_pt")[1])]
    return d, [pts[starts[i]:starts[i + 1]] for i in range(len(starts) - 1)]


LOGO_D, LOGO = logo_polys()


def draw_logo(c, x, y, h, fill=SLATE, edge=SLATE_D):
    """the wordmark, h points high, its top-left at (x, y) (y measured up)"""
    k = h / LOGO_D["LOGO_H"]
    c.saveState()
    c.setFillColor(fill)
    c.setStrokeColor(edge)
    c.setLineWidth(max(0.4, h / 90))
    c.setLineJoin(1)
    for poly in LOGO:
        p = c.beginPath()
        for i, (px, py) in enumerate(poly):
            (p.moveTo if i == 0 else p.lineTo)(x + px * k, y - py * k)
        p.close()
        c.drawPath(p, fill=1, stroke=1)
    c.restoreState()
    return LOGO_D["LOGO_W"] * k


# ---------------------------------------------------------------- device
SHOTS = {}


def shot(name):
    """a screenshot as an ImageReader (converted once from the test's PPM)"""
    if name not in SHOTS:
        path = os.path.join(SHOT_DIR, name + ".ppm")
        im = Image.open(path).convert("RGB")
        png = os.path.join(TMP_DIR, name + ".png")
        im.save(png)
        SHOTS[name] = ImageReader(png)
    return SHOTS[name]


class Brick(Flowable):
    """a TrimUI Brick from the front (a schematic), its shoulder buttons
    above, the app on its 4:3 screen; `lit` maps buttons (UP DOWN LEFT RIGHT
    DPAD A B X Y L1 L2 R1 R2 SELECT START MENU, and on the Brick Pro LS RS
    for the sticks) to a badge number or "". pro: draw the two sticks."""

    W, H = 78.0, 112.0  # the body, millimetres

    def __init__(self, screen, lit=None, width=62 * mm, caption=None, pro=False):
        super().__init__()
        self.screen, self.lit, self.caption, self.pro = screen, lit or {}, caption, pro
        self.k = width / self.W
        self.width = width
        self.height = (self.H + 9) * self.k + (14 if caption else 0)

    def wrap(self, aw, ah):
        return self.width, self.height

    # coordinates in mm on the body, origin bottom left
    def X(self, v):
        return v * self.k

    def Y(self, v):
        return (v + (14 / self.k if self.caption else 0)) * self.k

    def key(self, name, shape, *a):
        c, k = self.canv, self.k
        on = name in self.lit or (name in ("UP", "DOWN", "LEFT", "RIGHT") and "DPAD" in self.lit)
        c.setFillColor(COPPER if on else KEY)
        c.setStrokeColor(colors.HexColor("#7a5530") if on else colors.HexColor("#3b4049"))
        c.setLineWidth(0.6)
        if shape == "circle":
            cx, cy, r = a
            c.circle(self.X(cx), self.Y(cy), r * k, fill=1, stroke=1)
        elif shape == "rect":
            x, y, w, h, r = a
            c.roundRect(self.X(x), self.Y(y), w * k, h * k, r * k, fill=1, stroke=1)
        return on

    def label(self, x, y, text, size=4.2, color=colors.white, font="Sans-Bold"):
        c = self.canv
        c.setFillColor(color)
        c.setFont(font, size * self.k * 0.9)
        c.drawCentredString(self.X(x), self.Y(y) - size * self.k * 0.32, text)

    def badge(self, x, y, n):
        if n in (None, ""):
            return
        c, k = self.canv, self.k
        c.setFillColor(CEDAR)
        c.setStrokeColor(colors.white)
        c.setLineWidth(0.8)
        c.circle(self.X(x), self.Y(y), 3.3 * k, fill=1, stroke=1)
        self.label(x, y, str(n), 4.0)

    def draw(self):
        c, k = self.canv, self.k
        W, H = self.W, self.H
        # shoulders: L2 / R2 behind, L1 / R1 in front, on the top edge
        for name, x in (("L2", 7), ("R2", W - 7 - 17)):
            self.key(name, "rect", x, H + 3.0, 17, 5.5, 1.6)
            self.label(x + 8.5, H + 6.1, name, 3.6)
        for name, x in (("L1", 4), ("R1", W - 4 - 21)):
            self.key(name, "rect", x, H - 1.5, 21, 4.6, 1.6)
            self.label(x + 10.5, H + 1.2, name, 3.6)
        # the body
        c.setFillColor(BODY)
        c.setStrokeColor(BODY_EDGE)
        c.setLineWidth(0.9)
        c.roundRect(self.X(0), self.Y(0), W * k, H * k, 7 * k, fill=1, stroke=1)
        # the screen: a 1024 x 768 picture (the app's 640 x 480, scaled) in its bezel
        c.setFillColor(colors.HexColor("#15171c"))
        c.roundRect(self.X(4), self.Y(55), 70 * k, 53 * k, 3.5 * k, fill=1, stroke=0)
        if self.screen:
            c.drawImage(shot(self.screen), self.X(7), self.Y(57.5), 64 * k, 48 * k)
        # the d-pad
        cx, cy = 18.0, 35.0
        c.setFillColor(colors.HexColor("#cfcbc2"))
        c.circle(self.X(cx), self.Y(cy), 12.5 * k, fill=1, stroke=0)
        for name, dx, dy in (("UP", 0, 1), ("DOWN", 0, -1), ("LEFT", -1, 0), ("RIGHT", 1, 0)):
            self.key(name, "rect", cx + dx * 6.2 - 3.4, cy + dy * 6.2 - 3.4, 6.8, 6.8, 1.2)
        c.setFillColor(KEY if "DPAD" not in self.lit else COPPER)
        c.rect(self.X(cx - 3.4), self.Y(cy - 3.4), 6.8 * k, 6.8 * k, fill=1, stroke=0)
        # the face buttons
        fx, fy, off = 60.0, 35.0, 7.8
        c.setFillColor(colors.HexColor("#cfcbc2"))
        c.circle(self.X(fx), self.Y(fy), 13.5 * k, fill=1, stroke=0)
        for name, dx, dy in (("X", 0, 1), ("A", 1, 0), ("B", 0, -1), ("Y", -1, 0)):
            self.key(name, "circle", fx + dx * off, fy + dy * off, 4.2)
            self.label(fx + dx * off, fy + dy * off, name, 4.4)
        # menu, select, start
        self.key("MENU", "circle", 39, 47.0, 2.4)
        self.label(39, 42.8, "MENU", 2.6, DIM, "Sans")
        sy_ = 9.0 if self.pro else 14.0
        self.key("SELECT", "rect", 27.5, sy_, 9, 3.4, 1.7)
        self.key("START", "rect", 41.5, sy_, 9, 3.4, 1.7)
        self.label(32, sy_ - 3.4, "SELECT", 2.6, DIM, "Sans")
        self.label(46, sy_ - 3.4, "START", 2.6, DIM, "Sans")
        if self.pro:  # the Brick Pro's two sticks, pressed for L3 / R3
            for name, x in (("LS", 22.0), ("RS", 56.0)):
                c.setFillColor(colors.HexColor("#cfcbc2"))
                c.circle(self.X(x), self.Y(14.5), 6.6 * k, fill=1, stroke=0)
                self.key(name, "circle", x, 14.5, 4.6)
                self.label(x, 14.5, "L" if name == "LS" else "R", 3.6)
        else:  # a speaker grille
            c.setFillColor(colors.HexColor("#b9b5ac"))
            for i in range(4):
                for j in range(3):
                    c.circle(self.X(66 + i * 2.2), self.Y(6 + j * 2.2), 0.55 * k, fill=1, stroke=0)
        # badges on the lit buttons
        pos = {"UP": (cx, cy + 6.2), "DOWN": (cx, cy - 6.2), "LEFT": (cx - 6.2, cy), "RIGHT": (cx + 6.2, cy),
               "DPAD": (cx - 8.8, cy + 8.8), "X": (fx + 4.6, fy + off + 4.0), "A": (fx + off + 4.6, fy + 4.0),
               "B": (fx + 4.6, fy - off + 4.0), "Y": (fx - off - 3.8, fy + 4.0), "MENU": (43.5, 49.0),
               "SELECT": (27.0, sy_ + 5.5), "START": (51.0, sy_ + 5.5), "L1": (29.0, H + 0.8),
               "R1": (W - 29.0, H + 0.8), "L2": (2.6, H + 6.3), "R2": (W - 2.6, H + 6.3),
               "LS": (22.0 - 7.5, 21.0), "RS": (56.0 + 7.5, 21.0)}
        for name, n in self.lit.items():
            if name in pos:
                self.badge(*pos[name], n)
        if self.caption:
            c.setFillColor(DIM)
            c.setFont("Sans", 7.5)
            c.drawCentredString(self.width / 2, 2, self.caption)


# --------------------------------------------------------------- helpers
def table(rows, widths=(30 * mm, None), head=None):
    """a button table: [badge, buttons, what it does]"""
    data = []
    if head:
        data.append([Paragraph(h, CELLB) for h in head])
    for r in rows:
        data.append([Paragraph(str(x), CELLB if i == 0 else CELL) for i, x in enumerate(r)])
    t = Table(data, colWidths=widths, hAlign="LEFT")
    style = [("VALIGN", (0, 0), (-1, -1), "TOP"), ("LINEBELOW", (0, 0), (-1, -1), 0.4, colors.HexColor("#e2ddd3")),
             ("TOPPADDING", (0, 0), (-1, -1), 3), ("BOTTOMPADDING", (0, 0), (-1, -1), 3),
             ("LEFTPADDING", (0, 0), (-1, -1), 3)]
    if head:
        style += [("LINEBELOW", (0, 0), (-1, 0), 0.8, CEDAR)]
    t.setStyle(TableStyle(style))
    return t


def num(n):
    return '<font color="#b26a3e"><b>%s</b></font>' % n


def side(device, *flow, dw=66 * mm):
    """the device on the left, the words on the right"""
    right = [f for f in flow]
    t = Table([[device, right]], colWidths=(dw, None), hAlign="LEFT")
    t.setStyle(TableStyle([("VALIGN", (0, 0), (-1, -1), "TOP"), ("LEFTPADDING", (0, 0), (-1, -1), 0),
                           ("RIGHTPADDING", (0, 0), (0, 0), 10)]))
    return t


def B(name):
    return '<font name="Mono" color="#2c323c"><b>%s</b></font>' % name


# ------------------------------------------------------------------ pages
def cover(c, doc):
    w, h = letter
    c.saveState()
    c.setFillColor(CEDAR)
    c.rect(0, 0, w, h, fill=1, stroke=0)
    # the house's two roofs
    c.setStrokeColor(colors.HexColor("#8f5230"))
    c.setLineWidth(3)
    c.line(0, h - 70, w * 0.49, h - 190)
    c.line(w * 0.49, h - 190, w, h - 110)
    lh = 46
    lx = (w - LOGO_D["LOGO_W"] * lh / LOGO_D["LOGO_H"]) / 2
    draw_logo(c, lx, h - 230, lh)
    c.setFillColor(SLATE_D)
    c.setFont("Sans-Bold", 13)
    c.drawCentredString(w / 2, h - 300, "A drone instrument and meditation tool for the TrimUI Brick and Brick Pro")
    c.setFont("Sans", 10.5)
    c.drawCentredString(w / 2, h - 318, "User manual  ·  version %s" % VERSION)
    d = Brick("splash", width=78 * mm)
    d.drawOn(c, (w - d.width) / 2, 110)
    c.setFont("Sans", 8)
    c.setFillColor(colors.HexColor("#5a3520"))
    c.drawCentredString(w / 2, 60, "github.com/sydilaxe/Trimui-Jaffedrone-dev")
    c.restoreState()


def later(c, doc):
    w, h = letter
    c.saveState()
    c.setFillColor(PAPER)
    c.rect(0, 0, w, h, fill=1, stroke=0)
    c.setFillColor(CEDAR)
    c.rect(0, h - 26, w, 26, fill=1, stroke=0)
    draw_logo(c, 36, h - 6.5, 13)
    c.setFillColor(colors.white)
    c.setFont("Sans", 8)
    c.drawRightString(w - 36, h - 17, "Jaffedrone %s manual" % VERSION)
    c.setFillColor(DIM)
    c.drawCentredString(w / 2, 22, str(doc.page))
    c.restoreState()


def build(out):
    doc = SimpleDocTemplate(out, pagesize=letter, leftMargin=40, rightMargin=40, topMargin=46, bottomMargin=42,
                            title="Jaffedrone manual", author="Jaffedrone", subject="User manual",
                            keywords="jdmanual-" + fingerprint())
    s = [PageBreak()]

    # -------------------------------------------------- getting started
    s += [Paragraph("Getting started", H1),
          side(Brick("splash", {"START": 1, "L1": 2, "R1": 2, "MENU": 3}),
               Paragraph("Jaffedrone is a drone of five voices, tuned to a scale and moving through chords. Each can "
                         "be a string, bowed and plucked; a wind, blown and tongued; a gong, bowl or other struck "
                         "body; or a singer. Each has its own rhythm, or you play it by hand.", P),
               Paragraph("Install", H2),
               Paragraph("Jaffedrone runs on MustardOS. Copy <b>Jaffedrone-mustardos-brick.muxapp</b> (TrimUI "
                         "Brick and Brick Hammer) or <b>Jaffedrone-mustardos-brickpro.muxapp</b> (Brick Pro: it adds "
                         "the sticks) into the <b>ARCHIVE</b> folder of the first SD card, install it from "
                         "<b>Applications → Archive Manager</b> and open <b>Applications → Jaffedrone</b>. The "
                         "start-up screen shows for a moment; any button moves on.", P),
               Paragraph("Updates", H2),
               Paragraph("Jaffedrone updates itself. A few seconds after it starts it looks for a newer release "
                         "(over Wi-Fi) and, if there is one, asks: " + B("A") + " downloads it and restarts, "
                         + B("B") + " asks again next time. The sound goes on meanwhile. Your song, presets, MIDI "
                         "map and settings are kept, and a failed update changes nothing. While it is open, "
                         "Jaffedrone also keeps MustardOS from dimming, muting or sleeping when the buttons go "
                         "quiet, so a drone plays on untouched.", P),
               Paragraph("The screen and the battery", H2),
               Paragraph("The battery's level shows in the top right (red at 15%, green while it charges), with a "
                         "word on screen at 15% and 5%. After five minutes without a press the screen dims and "
                         "the sound plays on; the first press only brings the screen back. <b>JD_DIM=10</b> in "
                         "launch.sh waits ten minutes, <b>JD_DIM=0</b> never dims.", P),
               Paragraph("The first buttons", H2),
               table([(num(1), B("START"), "start or stop the drone (it fades in and out): its rings, chord "
                                         "changes and clock. Only START (or a MIDI or Wi-Fi START) starts it; "
                                         "playing by hand or from MIDI sounds with it stopped"),
                      (num(2), B("L1") + " / " + B("R1"),
                       "previous / next page: PLAY, RHYTHM, SOUND, COMPOSE, MIX, SONG, MIDI"),
                      ("", B("SELECT"), "the next chord"),
                      (num(3), B("MENU"), "leave the app")], widths=(9 * mm, 30 * mm, None)),
               Spacer(1, 6),
               Paragraph("Listen on headphones for the deepest low end and for binaural beats; the speaker "
                         "plays little below about 200 Hz.", SMALL)), PageBreak()]

    # -------------------------------------------------- the seven pages
    s += [Paragraph("The seven pages", H1),
          Paragraph(B("R1") + " moves right along the tabs at the top, " + B("L1") + " left, on every page (round "
                    "from MIDI to PLAY).", P)]
    thumbs = [("play", "<b>PLAY</b>: the strings and their rhythms"),
              ("rhythm", "<b>RHYTHM</b>: the rings to the number, and how they move"),
              ("wind_sound", "<b>SOUND</b>: each voice's instrument and tone"),
              ("compose", "<b>COMPOSE</b>: scale, chords, tempo, LFOs"),
              ("mix", "<b>MIX</b>: levels, AURA and effects"),
              ("song", "<b>SONG</b>: presets, chord memory, key, output"),
              ("midi", "<b>MIDI</b>: channels, keys, clock, CC map")]
    cells = [[ImageFlow(name, 172), Paragraph(cap, CAP)] for name, cap in thumbs]
    cells += [""] * (-len(cells) % 3)
    t = Table([cells[k:k + 3] for k in range(0, len(cells), 3)], colWidths=[178] * 3)
    t.setStyle(TableStyle([("VALIGN", (0, 0), (-1, -1), "TOP"), ("LEFTPADDING", (0, 0), (-1, -1), 2),
                           ("RIGHTPADDING", (0, 0), (-1, -1), 4), ("BOTTOMPADDING", (0, 0), (-1, -1), 10)]))
    s += [t, PageBreak()]

    # -------------------------------------------------- PLAY: rings
    s += [Paragraph("PLAY: the rhythm rings", H1),
          side(Brick("play", {"LEFT": 1, "RIGHT": 1, "UP": 2, "DOWN": 2, "A": 3, "B": 4, "X": 5, "Y": 6}),
               Paragraph("Each string has two Euclidean rings: the <b>pluck ring</b> plucks on its pulses and "
                         "the <b>bow ring</b> swells the bow on its pulses (off, the bow plays steadily). A ring "
                         "spreads its pulses as evenly as it can over its steps, like the rhythms of HI5 and "
                         "RadioScan. Each string keeps its own step length, so they play polyrhythms: eighths "
                         "against eighth triplets, sixteenths against 5/16ths. ACCENT (MIX) makes a string's hits "
                         "stand out of the drone.", P),
               table([(num(1), B("◀") + " " + B("▶"), "choose a string"),
                      (num(2), B("▲") + " " + B("▼"), "choose its pluck ring or bow ring"),
                      (num(3), B("A"), "switch the ring on or off"),
                      (num(4), B("B"), "fewer pulses"),
                      (num(5), B("X"), "more pulses"),
                      (num(6), B("Y"), "a new simple pattern")], widths=(9 * mm, 22 * mm, None)),
               Spacer(1, 6),
               Paragraph("A label like <b>PLUCK 70%</b> means each pulse of that ring plays seven times in "
                         "ten (set with " + B("R2") + " + " + B("X") + " / " + B("Y") + ").", SMALL))]
    s += [Spacer(1, 8), Paragraph("Shaping a ring: hold L2", H2),
          side(Brick("play", {"L2": 1, "UP": 2, "DOWN": 2, "LEFT": 3, "RIGHT": 3, "B": 4, "X": 5, "Y": 5, "A": 6}),
               table([(num(1), "hold " + B("L2"), "then:"),
                      (num(2), B("▲") + " " + B("▼"), "more / fewer steps"),
                      (num(3), B("◀") + " " + B("▶"), "the selected ring's note value (right is shorter): 1/32, "
                                                             "1/16, 1/8, 1/4, 1/2, 1 bar, 2 bars, keeping its feel "
                                                             "where it has one. On the bow ring it is the bow's own "
                                                             "rate (B RATE)"),
                      (num(4), B("B"), "its feel: straight, triplet, dotted, quintuple (each value has those "
                                       "that fit: 1/8 has all four, 1 bar only straight)"),
                      (num(5), B("X") + " " + B("Y"), "rotate the pattern on / back"),
                      (num(6), B("A"), "mute or unmute the string (a red bar marks it)")],
                     widths=(9 * mm, 22 * mm, None))),
          Paragraph("A new step length takes over on its own next step, the ring going on from where it was, "
                    "so it never jumps mid-pattern.", SMALL), PageBreak()]

    # -------------------------------------------------- RHYTHM
    s += [Paragraph("RHYTHM: the rings, and how they move", H1),
          Paragraph("Every ring setting of every string on one page, to the number, and the ones that make the "
                    "rings move, as AmbleLite's percussion lanes move. " + B("B") + " / " + B("X") + " lower or "
                    "raise a row (hold " + B("L2") + ": one step at a time), " + B("Y") + " rolls the dice on it; " + B("A") + " on a ring's rows switches that ring on or off.", P),
          Paragraph("Settings that belong together share a cell, which shows one of them at a time: nine rows "
                    "in place of fifteen. Two small marks at the end of its bar say there is a second. " + B("B") + " / " + B("X") + " move the first; hold " + B("R2") + " and "
                    + B("B") + " / " + B("X") + " (or " + B("Y") + ", the dice) move the second: while "
                    + B("R2") + " is held the page shows every pair's second. The footer names both; a message "
                    "takes its place for a moment.", P),
          Table([[ImageFlow("rhythm", 185), ImageFlow("rhythm_pair", 185)],
                 [Paragraph("RHYTHM: RATE, then the PLUCK ring, the BOW ring and the GROOVE. Under PLUCK and BOW each "
                            "string's pattern as it plays: a block a pulse, a line a rest, grey when it is off.", SMALL),
                  Paragraph(B("R2") + " held on string 1's pattern: STEPS shown, the footer says what each "
                            "button moves.", SMALL)]], colWidths=(250, 250)), Spacer(1, 6),
          table([("RATE", "the pluck ring's step (the bow ring's too, unless it has its own): a note value in "
                          "a feel, as on PLAY"),
                 ("PULSES · STEPS", "the pattern: pulses on " + B("B") + " / " + B("X") + ", steps with "
                                          + B("R2") + ", as on PLAY"),
                 ("ROTATE · PHASE", "the turn: rotate now on " + B("B") + " / " + B("X") + ", PHASE with "
                                          + B("R2") + " (below)"),
                 ("PHASE", "the ring turns on one step every 16, 8, 4, 2 or 1 bars, so strings drift "
                                 "against each other and come back in line (Reich's phasing); START brings it "
                                 "back home. On PLAY the pattern swings round as it turns"),
                 ("COMP", "interlock, as a gamelan's paired parts: the pluck ring listens to the previous "
                          "string's (string 1 to string 5). AVOID leaves out the hits that land with that "
                          "ring's; FILL plays each of its own steps on which that ring is silent"),
                 ("BOW: RATE · LEN", "the bow ring's time: its own step (SAME: RATE's), and with " + B("R2") +
                                    " how long a pulse holds the bow (below)"),
                 ("BOW: LEN", "how long a bow pulse holds the bow open: STEP (until the next step), 1/4, 1/2, "
                           "3/4 of a step for short swells, or 2, 3, 4, 8 steps through the rests"),
                 ("SWING · FEEL", "the groove: how much on " + B("B") + " / " + B("X") + ", its shape with " + B("R2")),
                 ("SWING", "how far every other hit is held back, up to half a step"),
                 ("FEEL", "the shape of the hold over four steps: SWING (the 2nd and 4th late), LILT (a rolling "
                          "late-later-latest), DRAG (later and later) or LIMP (only the 3rd)"),
                 ("LOOSE", "hits a little late at random (up to about 15 ms) and their strength more varied: "
                           "a hand, not a machine")], widths=(48 * mm, None)),
          Spacer(1, 6),
          Paragraph("The LFOs (COMPOSE) can move the rings too, with TO on <b>SWING</b>, <b>LOOSE</b>, "
                    "<b>PULSES</b> or <b>ROTATE</b>: every string alike, the song's values in the middle, each "
                    "ring's pulses and rotation up to half its steps either way.", SMALL),
          Paragraph("The default song moves a little: string 2's pluck ring turns a step every 8 bars and "
                    "string 5 lilts, loosely. A song saved before this version loads with no motion and plays "
                    "as it did.", SMALL), PageBreak()]

    # -------------------------------------------------- the lanes
    s += [Paragraph("The lanes", H1),
          side(Brick("lanes", {"START": 1, "Y": 1}),
               Paragraph(B("START") + " + " + B("Y") + " on PLAY shows every string's rings as lines of hits in "
                         "time, half a bar behind and a bar and a half ahead of the playhead, so the strings' "
                         "rhythms can be read against each other: how COMP interlocks them, how a triplet ring "
                         "crosses a straight one. Pluck pulses are diamonds (a hit COMP leaves out is a small "
                         "ring), bow pulses are bars as long as they hold, a bow ring that's off a steady line. "
                         "Every PLAY control still works. Again to see the rings.", P),
               table([(num(1), B("START") + " + " + B("Y"), "the lanes / the rings")],
                     widths=(9 * mm, 24 * mm, None))),
          Spacer(1, 6), PageBreak()]

    # -------------------------------------------------- PLAY: by hand
    s += [Paragraph("Playing by hand", H1),
          Paragraph("The lower shoulder buttons play the string selected on PLAY, over whatever its rings are "
                    "doing. A wind voice is tongued and blown instead.", P),
          side(Brick("play_bow", {"L2": 1, "START": 2, "R2": 3}),
               table([(num(1), B("L2"), "pluck the selected string, the moment you press (wind: tongue a note; "
                                        "struck: the mallet). Held, " + B("L2") + " still shapes the ring"),
                      (num(2), B("START") + " + " + B("L2"),
                       "drop a dulcimer mallet on it: a bright hit, then the mallet bounces, each rebound lower "
                       "and sooner, until it rests (wind: a flutter tongue, the breath rolling \"frrr\" and "
                       "settling; struck: a hard mallet, bouncing)"),
                      (num(3), B("R2") + " held",
                       "bow it: the bow is drawn in slowly, swelling over about two seconds and brightening as "
                       "it bites, and sings while you hold (wind: blow). Press another button with " + B("R2") +
                       " held and it is a quick sound change (below): the bow lifts"),
                      ("", B("L2") + " + " + B("R2") + ", either first",
                       "bow with a light touch at a node: the next harmonic up sings (wind: overblow, an octave "
                       "up, a twelfth for the reed). Bowing with " + B("R2") + ", add " + B("L2") + " for "
                       "overblows as you bow")], widths=(9 * mm, 26 * mm, None)),
               Spacer(1, 6),
               Paragraph("The bowed string's column lights while the bow is on it.", SMALL))]
    s += [Spacer(1, 8), Paragraph("Quick sound changes: hold R2", H2),
          side(Brick("play", {"R2": 1, "LEFT": 2, "RIGHT": 2, "UP": 3, "DOWN": 3, "X": 4, "Y": 4, "A": 5, "B": 5}),
               table([(num(1), "hold " + B("R2"), "then:"),
                      (num(2), B("◀") + " " + B("▶"), "previous / next scale"),
                      (num(3), B("▲") + " " + B("▼"), "tone: brighter / darker"),
                      (num(4), B("X") + " / " + B("Y"), "the selected ring's chance, more / less"),
                      (num(5), B("A") + " / " + B("B"), "body resonance, more / less")],
                     widths=(9 * mm, 22 * mm, None))), PageBreak()]

    # -------------------------------------------------- LATCH
    s += [Paragraph("LATCH: hold each string yourself", H1),
          Paragraph("In LATCH the rings rest and every string is silent until you play it. A string you pluck "
                    "or bow keeps droning, with no need to hold the button, until you play it again; then it "
                    "fades over its own RELEASE. The drone needn't be started; stopping it (" + B("START") + ") lets "
                    "every latched string go.", P),
          side(Brick("latch", {"START": 1, "A": 5, "LEFT": 2, "RIGHT": 2, "L2": 3, "R2": 3, "UP": 4,
                               "DOWN": 4, "B": 6, "X": 7, "Y": 7}),
               table([(num(1), B("START") + " + " + B("A"), "switch PLAY MODE between RINGS and LATCH (also on "
                                                             "the SONG page)"),
                      (num(2), B("◀") + " " + B("▶"), "choose a string"),
                      (num(3), B("L2") + " / " + B("R2"),
                       "pluck / bow it on: it drones (" + B("START") + " + " + B("L2") + ": the mallet drops it "
                       "on). Again: it lets go and fades. " + B("R2") + " held for a quick sound change puts the "
                       "string back as it was"),
                      (num(4), B("▲") + " " + B("▼"), "that string's RELEASE, 0.05 s to 20 s"),
                      (num(5), B("A"), "let every string go"),
                      (num(6), B("B") + " held, or " + B("L2") + " + " + B("R2"),
                       "the next harmonic up on the droning string (wind: overblow); with both shoulders, "
                       "either first, it lasts while both are held"),
                      (num(7), B("Y") + " / " + B("X"), "that string's bow ATTACK, shorter / longer, 0.05 s to "
                                                         "10 s")], widths=(9 * mm, 26 * mm, None)),
               Spacer(1, 6),
               Paragraph("Each column shows a board with a shed-roof top. It fills while its string drones and "
                         "drains as it fades, marked <b>STRUCK</b>, <b>PLUCKED</b>, <b>BOWED</b>, "
                         "<b>HARMONIC</b> or <b>FADING</b>, with its ATTACK and RELEASE beneath. A pluck or "
                         "strike starts at once; a bow swells in over its ATTACK. RELEASE is also on the MIX "
                         "page; LATCH, ATTACK and RELEASE are saved with songs and presets.", SMALL))]
    s += [Spacer(1, 6), Paragraph("Try it", H2),
          Paragraph("Press " + B("START") + " + " + B("A") + ". Bow string 1 with " + B("R2") + " for a low "
                    "drone, move to string 3 and pluck it with " + B("L2") + ", then press " + B("L2") + " on "
                    "string 3 again to let it ring away. Raise string 5's RELEASE with " + B("▲") + " to ten "
                    "seconds or more for a long dying shimmer. Press " + B("START") + " + " + B("L2") + " on string "
                    "4 to drop the mallet on it, "
                    "and hold " + B("B") + " to let its harmonic sing. Lower string 1's ATTACK with " + B("Y") +
                    " for a bow that bites at once.", P), PageBreak()]

    # -------------------------------------------------- edit pages
    s += [Paragraph("SOUND, COMPOSE and MIX", H1),
          Paragraph("On these pages the d-pad moves to the nearest control in that direction, and " + B("B") +
                    " / " + B("X") + " lower / raise it. Held, they speed up; hold " + B("L2") + " to keep to one "
                    "step at a time. These are the controls every sydilaxe TrimUI app shares.", P),
          side(Brick("wind_sound", {"DPAD": 1, "B": 2, "X": 2, "Y": 3, "A": 4, "L2": 5}),
               table([(num(1), "d-pad", "move between controls"),
                      (num(2), B("B") + " / " + B("X"), "lower / raise the control"),
                      (num(3), B("Y"), "the dice: a random value for the control"),
                      (num(4), B("A"), "on a string's control: mute or unmute that string; on VOICE: the voices by kind"),
                      (num(5), B("L2"), "tapped: pluck the string (to hear a change)")], widths=(9 * mm, 20 * mm, None)),
               Paragraph("SOUND", H2),
               Paragraph("The <b>VOICE</b> row makes each column a <b>STRING</b>, one of seven winds (LIP, "
                         "REED, DOUBLE, FLUTE, FREE, RECORDER, BANSURI), one of twelve struck voices or one of five singers (see "
                         "Struck voices and Sung voices). " + B("A") + " on VOICE opens them by kind (see The voices, by kind); " + B("R2") + " + " + B("B") + " / " + B("X") + " on VOICE jumps to "
                         "the previous / next family; " + B("B") + " / " + B("X") + " alone step one at a time. "
                         "The rows below follow the voice. Six rows hold its ten settings: two of them share a "
                         "cell, one shown at a time: the first on " + B("B") + " / " + B("X") + ", the second on " + B("R2") + " + " +
                         B("B") + " / " + B("X") + " (and " + B("R2") + " + " + B("Y") + " for its dice), shown "
                         "while " + B("R2") + " is held. A string: NOTE · HARM, BOW, DECAY, BRIGHT, STIFF · POS, "
                         "FOLD · BUZZ; a wind: NOTE · REG, BREATH, AIR, BRIGHT, EMBOUCH · VIBRATO, FOLD · GROWL; a "
                         "struck voice: NOTE · SING, BOW, RING, MALLET, STRETCH · SPOT, FOLD · SIZZLE; a sung voice: NOTE · REG, BREATH, AIR, BRIGHT, "
                         "HEAD · VOWEL, FOLD · RASP. The shared "
                         "row holds COUPLE, BODY · TYPE, BLEND · TYPE 2 and the winds' BORE; the last row the sympathetic "
                         "strings (how many · their tuning, their octave, LEVEL · RING) and CUTOFF. BLEND slides the "
                         "body's resonances from TYPE to TYPE 2: in between it is a body of neither kind.", P))]
    s += [Spacer(1, 4),
          Table([[ImageFlow("compose", 230), ImageFlow("mix", 230)],
                 [Paragraph("<b>COMPOSE</b>: the scale and root (a wheel of the scale's notes, the chord "
                            "lit), how often chords change and how: MOTION, HOME, COLOR, CHANCE, RELATE, "
                            "EVOLVE, GLIDE, tempo, Wi-Fi sync and three LFOs (TO BODY sweeps the body's BLEND, TO VOWEL the singers' vowel).", SMALL),
                  Paragraph("<b>MIX</b>: each voice's LEVEL, PAN, GATE (RELEASE in LATCH), ACCENT (how its pluck ring's "
                            "hits stand out: the bow lifts, the hit is louder) and AURA, the master, "
                            "undertones (SUB), then AURA, delay, reverb and binaural, and MORPH and FADE "
                            "for the sound snapshots.", SMALL)]],
                colWidths=(250, 250))]
    s += [PageBreak()]

    s += [Paragraph("AURA: voices that listen", H1),
          Paragraph("AURA lets voices hear each other, and some sound only from the others, as if they "
                    "stood side by side in one room: a gong humming along with a flute, bowls singing when a reed plays. On MIX, set "
                    "each voice's <b>AURA</b> to <b>SEND</b> (it plays, and its sound goes into the air), "
                    "<b>LISTEN</b> (it is never bowed, blown, struck or plucked; it sounds only from what "
                    "reaches it), <b>BOTH</b> (it plays, and hears the others too) or <b>OFF</b> (it "
                    "plays, out of the air). Then raise <b>AMOUNT</b> under AURA, from OFF to 100.", P),
          Paragraph("Each voice stands where its PAN puts it: the players' sound reaches a listener later and "
                    "fainter the further it stands. A listener rings where its own notes meet the players': "
                    "struck bodies with a long RING sing most. BOTH is gentler: with all five voices on it, a "
                    "drone thickens and its quiet voices come forward. The sound goes one way through the air, "
                    "so it never comes back round: a BOTH voice hears the SEND voices and the BOTH voices before "
                    "it (by number); a LISTEN voice hears all of those, and the LISTEN voices before it. The "
                    "stage above AMOUNT draws who hears whom. With every voice on SEND, AURA does nothing: at "
                    "least one must be on LISTEN or BOTH. Delay, reverb and binaural "
                    "come after, on everything.", P),
          Spacer(1, 6), ImageFlow("mix_aura", 300),
          Paragraph("Voice 1 sends; 2 plays and hears it; 3 and 5 only listen; 4 is out of the air.", P),
          PageBreak()]

    # -------------------------------------------------- sound snapshots
    s += [Paragraph("Sound snapshots: A, B and MORPH", H1),
          Paragraph("A song keeps two snapshots of its sound, A and B: each voice's sound and mix (its voice, "
                    "tone, level, pan, gate, accent, AURA) and every effect, but not its notes or rings, so "
                    "the chords and rhythms go on as they are.", P),
          side(Brick("mix", {"START": 1, "L2": 1, "R2": 2, "A": 3}),
               table([(num(1), B("START") + " + " + B("L2"), "store the sound now as A (on any page but PLAY)"),
                      (num(2), B("START") + " + " + B("R2"), "store it as B"),
                      (num(3), B("A") + " on MORPH", "crossfade to the other snapshot over FADE"),
                      ("", B("Y") + " / " + B("X") + " on MORPH", "move between them by hand")],
                     widths=(9 * mm, 30 * mm, None))),
          table([("MORPH", "where the sound sits: A, B or between (\u2013 until both are stored). A setting "
                           "with a wide range (a level, a send, the tone) moves smoothly; a choice (a voice, a "
                           "body type, the delay time) changes halfway. A MIDI CC can be learnt on it"),
                 ("FADE", "how long " + B("A") + " on MORPH takes: NOW, 1 BEAT, 1 BAR (the default), 2, 4, 8 or "
                          "16 BARS, at the tempo playing")], widths=(24 * mm, None)),
          Paragraph("Store A, change the sound, store B, then press " + B("A") + " on MORPH: the drone "
                    "travels from one to the other. While MORPH stands still, an edit by hand stays as it is; "
                    "once MORPH moves, the snapshots set the sound again. They are saved with the song and its "
                    "presets.", P),
          PageBreak()]

    # -------------------------------------------------- struck voices
    s += [Paragraph("Struck voices", H1),
          Paragraph("A struck voice is a physical model of a vibrating body: its resonant modes, struck by a "
                    "mallet (a mass on a spring that meets the surface and bounces off, so a hard mallet makes "
                    "a short bright contact and a soft one a long dark push) or bowed (stick-slip friction, "
                    "so the modes it meets grow until they sing, as on a rubbed bowl or a bowed cymbal). "
                    "Every voice can be struck and bowed.", P),
          side(Brick("wind_play", {"L2": 1, "R2": 2, "B": 3}),
               table([(num(1), B("L2"), "strike (" + B("START") + " + " + B("L2") + ": a hard mallet, dropped, "
                                        "bouncing)"),
                      (num(2), B("R2"), "bow: the body catches and sings"),
                      (num(3), B("L2") + " + " + B("R2") + ", " + B("B"),
                       "a touch: the fundamental is damped and the next mode rings and sings")],
                     widths=(9 * mm, 24 * mm, None)),
               Spacer(1, 4),
               table([("GENDER", "gamelan metallophone bars, in beating pairs (ombak)"),
                      ("BONANG", "gamelan kettle gongs, paired"),
                      ("GONG", "a large gong, low, its pairs beating slowly"),
                      ("BOWL", "a singing bowl: struck, or rubbed until it sings"),
                      ("HANDPAN", "fundamental, octave and fifth above, tuned"),
                      ("STEELPAN", "the same family, brighter"),
                      ("TONGUE", "a steel tongue drum: pure, a bar held at one end"),
                      ("CYMBAL", "a dense shimmer of modes; bowed, it screams and sings"),
                      ("DRUM", "a membrane: a short pitched thud"),
                      ("GLASS", "a glass harmonica: pure, long, made to be bowed"),
                      ("CHORD", "metal tuned to the scale: it rings as a chord"),
                      ("ALIEN", "golden-ratio modes: a metal no body has")], widths=(22 * mm, None)),
               Spacer(1, 4),
               table([("RING", "how long it rings; from 95 up a metal drone (DRONE)"),
                      ("MALLET", "soft felt to hard metal"),
                      ("STRETCH", "pulls the modes apart, far at the top: unearthly clangor"),
                      ("SPOT", "where it is struck and bowed: which modes speak"),
                      ("SIZZLE", "a rattle that follows the ring"), ("SING", "the mode the bow favours"),
                      ("BOW", "bow pressure: from a whisper to a scream")], widths=(22 * mm, None))),
          Paragraph("Each struck body has its own limiter, so strikes on a long ring never pile up. "
                    "The mode frequencies follow measurements and theory: rectangular-bar modes and the "
                    "makers' harmonic partials for the gamelan bars (Sethares), 1 : 2 : 3 for handpan and pan, "
                    "1, 2.9, 5.7, 9.1 for the bowl (Inacio, Henrique and Antunes), a clamped bar for the "
                    "tongue drum, a thin plate's dense series for the cymbal, the Bessel-function modes of a "
                    "membrane for the drum.", SMALL), PageBreak()]

    # -------------------------------------------------- sung voices
    s += [Paragraph("Sung voices", H1),
          Paragraph("Five voices sing. Each is a model of a voice, not a sample: the pulses of the vocal folds "
                    "through the resonances of a throat and mouth, so the vowel is a setting that slides.", P),
          side(Brick("sung_play", {"L2": 1, "R2": 2, "B": 3}),
               table([(num(1), B("L2"), "sing a syllable, \"ma\" (" + B("START") + " + " + B("L2") + ": a rolled R)"),
                      (num(2), B("R2"), "hold the note"),
                      (num(3), B("L2") + " + " + B("R2") + ", " + B("B"), "the falsetto, an octave up")],
                     widths=(9 * mm, 24 * mm, None)),
               Spacer(1, 4),
               table([("BASS", "a low, dark voice"), ("TENOR", "a higher, warmer voice"), ("SOPRANO", "a high, clear voice"),
                      ("CHOIR", "four singers, a little apart in pitch and vibrato"),
                      ("THROAT", "overtone singing: a drone with a harmonic whistling above it")], widths=(22 * mm, None)),
               Spacer(1, 4),
               table([("BREATH", "how strongly it holds its note (0: only syllables and the hand)"),
                      ("AIR", "breath in the voice, to a whisper"),
                      ("BRIGHT", "from a soft voice to one that carries"),
                      ("HEAD", "the size of the head, up to a giant's, on the same note"),
                      ("VOWEL", "OO, OH, AH, EH, EE, sliding from one to the next"),
                      ("HARM", "in THROAT, in VOWEL's place: the harmonic that whistles, the 4th to the 16th"),
                      ("RASP", "a growl an octave below"), ("REG", "the register, 1st to 5th")], widths=(24 * mm, None))),
          Paragraph("An LFO with TO on VOWEL moves every singer's vowel. On a Brick Pro, put VOWEL on the right stick "
                    "(R3 on its row): in THROAT it plays the overtones as a melody.", P), PageBreak()]

    # -------------------------------------------------- SONG
    s += [Paragraph("SONG: presets, chord memory and key", H1),
          side(Brick("song", {"DPAD": 1, "A": 2, "X": 3, "R2": 4, "Y": 5}),
               table([(num(1), "d-pad", "choose a preset slot or a setting"),
                      (num(2), B("A"), "load the preset (your Wi-Fi and output settings stay)"),
                      (num(3), B("X"), "save the sound and rhythms to the slot (over a used slot: twice)"),
                      (num(4), B("R2") + " + " + B("Y"), "clear the slot (twice; once more on the empty slot brings it back), or the chord memory"),
                      (num(5), B("Y"), "name the preset: " + B("A") + " on NAME opens the keyboard, " + B("START") + " ends it, and again saves")],
                     widths=(9 * mm, 20 * mm, None)),
               Paragraph("Ten preset slots keep everything: voices, rhythms, scale, effects, the chord memory "
                         "and PLAY MODE.", P),
               Paragraph("Chord memory", H2),
               Paragraph("Set <b>PROG</b> to RECORD and every chord change (" + B("SELECT") + " or CHANGES) "
                         "is kept, up to 16. PLAY steps through them round and round; FREE lets the "
                         "algorithm choose again.", P),
               Paragraph("Playing with others", H2),
               Paragraph("<b>KEY LOCK</b> holds the root, scale and MODE (the mode chords come from in EQUAL) "
                         "and tunes chords exactly. <b>ATTACK</b> and <b>RELEASE</b> set how the drone fades "
                         "in and out with " + B("START") + ".", P),
               Paragraph("Output: mono + clock", H2),
               Paragraph("<b>OUTPUT</b> MONO+CLK plays the sound in mono on one side of the headphone jack and "
                         "clock pulses on the other, to lead a Pocket Operator, Volca or other gear with a sync "
                         "input (use a stereo-to-two-mono cable). <b>CLOCK ON</b> picks the side, <b>PPQN</b> the "
                         "pulses per quarter note (2 for Pocket Operators and Volcas, 24 for DIN sync) and "
                         "<b>PULSE</b> the width. The pulses run while the drone plays, on the beat and with "
                         "Wi-Fi sync. Every PAN and stereo spread plays from the centre; the settings are kept "
                         "for STEREO, and binaural becomes OMBAK.", P)), PageBreak()]

    # -------------------------------------------------- the preset chain
    s += [Paragraph("The preset chain", H1),
          Paragraph("The presets can play one after another, as a set list: each for its own number of bars, "
                    "then the next, and round again.", P),
          side(Brick("song_chain", {"DPAD": 1, "L2": 2, "X": 2, "Y": 2, "A": 3}),
               table([(num(1), "d-pad", "choose a preset slot"),
                      (num(2), B("L2") + " + " + B("X") + " / " + B("Y"), "its bars in the chain: OUT, 1, 2, 4, 8, "
                                                                        "16 or 32 (shown at its top right)"),
                      (num(3), B("L2") + " + " + B("A"), "start the chain from this preset; again to stop it")],
                     widths=(9 * mm, 24 * mm, None))),
          Paragraph("While the drone plays, the next preset in the chain comes in the last step of the bar, once "
                    "that step has played, so its rings start on the downbeat. The preset playing is underlined "
                    "and the top of SONG counts its bars. Loading a preset this way is the same as " + B("A") +
                    ": your Wi-Fi, output and MIDI clock settings stay. The bars belong to the Brick (kept in "
                    "<b>chain.cfg</b>, which an update leaves alone); the chain itself starts only when you start "
                    "it.", P),
          PageBreak()]

    # -------------------------------------------------- quiet view
    s += [Paragraph("The quiet view", H1),
          side(Brick("quiet", {"START": 1, "R2": 1}),
               Paragraph(B("START") + " + " + B("R2") + " on PLAY for the quiet view: the five strings across "
                         "the screen with their rings, and only the chord in words. Again to come back.", P),
               table([(num(1), B("START") + " + " + B("R2"), "the quiet view on / off")],
                     widths=(9 * mm, 24 * mm, None))),
          Spacer(1, 10)]

    # -------------------------------------------------- binaural & tunings
    s += [Paragraph("Binaural, ombak and tunings", H1),
          Paragraph("On MIX, <b>BEAT</b> sets a binaural beat from 0.1 to 40 Hz: the voices below about 1 kHz "
                    "are shifted down in the left ear and up in the right, so every low partial beats between "
                    "the ears. <b>DEPTH</b> sets how much. <b>MODE</b>:", P),
          table([("FREE", "the beat as set"),
                 ("TEMPO", "the beat moves to a power-of-two multiple of the tempo"),
                 ("A>T 10M", "a journey from alpha (10 Hz) down to theta (6 Hz) over ten minutes"),
                 ("T>D 15M", "from theta (6 Hz) down to delta (2.5 Hz) over fifteen minutes"),
                 ("OMBAK", "the beat for both ears, like a Balinese gamelan's paired instruments: the low end "
                           "swells and fades, and it works on the speaker")], widths=(24 * mm, None)),
          Paragraph("Settings to start from", H2),
          table([("Meditation", "BEAT 6 MEDITATE, headphones; or MODE A>T 10M to drift down from alpha"),
                 ("Sleep", "MODE T>D 15M, headphones, a long ATTACK and RELEASE"),
                 ("Gamelan shimmer", "scale TIRUS or BEGBEG, MODE OMBAK, BEAT 7 Hz, on the speaker")],
                widths=(34 * mm, None)),
          Paragraph("The research on binaural beats is limited and mixed; these are the settings most used, "
                    "not a promise of an effect.", SMALL),
          Paragraph("Tunings", H2),
          Paragraph("COMPOSE, or " + B("R2") + " + " + B("◀") + " / " + B("▶") + " on PLAY, chooses the scale: "
                    "EQUAL (with its modes), just major and minor, the harmonic series, just pentatonics, the "
                    "ragas YAMAN, BHAIRAV, KAFI, BHUPALI and MALKAUNS, the gamelan tunings SLENDRO, PELOG and "
                    "SELISIR, and the Balinese gong kebyar tunings BEGBEG, SEDANG and TIRUS (Toth's profiles, "
                    "as reproduced by Vitale and Sethares). Each scale has its own way of moving through "
                    "chords.", P), PageBreak()]

    # -------------------------------------------------- the RHYTHMS pop-up
    s += [Paragraph("Ready-made rhythms", H1),
          Paragraph("On RHYTHM, " + B("START") + " + " + B("Y") + " opens rhythms for all five strings at once, to start from. "
                    "Each is heard as you come to it while the drone plays, and drawn under the list: two bars of each string, "
                    "its plucks as ticks and its bow as bars.", P),
          side(Brick("rhythms", {"DPAD": 1, "START": 2, "SELECT": 3, "A": 4, "B": 5}),
               table([(num(1), B("▲") + " " + B("▼"), "the rhythm"),
                      (num(2), B("START"), "start or stop the drone, to hear it"),
                      (num(3), B("SELECT"), "the next chord"),
                      (num(4), B("A"), "keep it: one step to undo"),
                      (num(5), B("B"), "put yours back")],
                     head=("", "Press", "What it does"), widths=(8 * mm, 25 * mm, None))),
          Spacer(1, 6),
          Paragraph("A rhythm sets each string's RATE, its two rings, their PHASE, COMP and B RATE. The string's note, voice, "
                    "chances and groove stay as they are.", P), PageBreak()]

    # -------------------------------------------------- the VOICES pop-up
    s += [Paragraph("The voices, by kind", H1),
          Paragraph("On SOUND, put the cursor on a string's <b>VOICE</b> and press " + B("A") + ": the kinds of voice are "
                    "across the top and the chosen kind's few voices under them. Each is plucked as you come to it, with the "
                    "string's own settings, over the drone if it plays.", P),
          side(Brick("voices", {"DPAD": 1, "L2": 2, "L1": 3, "R1": 3, "A": 4, "B": 5}),
               table([(num(1), B("◀") + " " + B("▶"), "the kind: STRING, REEDS, FLUTES, GONGS, PANS, DRUMS or SUNG"),
                      ("", B("▲") + " " + B("▼"), "one of its voices"),
                      (num(2), B("L2"), "hear it again"),
                      (num(3), B("L1") + " / " + B("R1"), "another string"),
                      (num(4), B("A"), "keep them: one step to undo"),
                      (num(5), B("B"), "put back what was there")],
                     head=("", "Press", "What it does"), widths=(8 * mm, 25 * mm, None))),
          Spacer(1, 6),
          Paragraph("Back in a kind, the cursor is on the voice you left. " + B("L2") + " + " + B("A") + " mutes the string "
                    "on this row, as " + B("A") + " does on the others.", P), PageBreak()]

    # -------------------------------------------------- the TUNING page
    s += [Paragraph("Your own tuning, and Scala files", H1),
          Paragraph("On COMPOSE or SONG, put the cursor on <b>SCALE</b> and press " + B("A") + ": the TUNING page has a row "
                    "for each note of the scale playing, in cents above the root. Beside it is the scale round its octave, and "
                    "how far the note is from the nearest pure interval.", P),
          side(Brick("tuning", {"DPAD": 1, "B": 2, "X": 2, "Y": 3, "A": 4, "L1": 5, "R1": 5, "R2": 6, "MENU": 7}),
               table([(num(1), B("▲") + " " + B("▼"), "choose a row"),
                      (num(2), B("B") + " / " + B("X"), "a cent down / up (with " + B("L2") + " a tenth)"),
                      (num(3), B("Y"), "make it the nearest pure interval"),
                      (num(4), B("A"), "hear the note on a string"),
                      (num(5), B("L1") + " / " + B("R1"), "which string"),
                      (num(6), B("R2") + " + " + B("A") + " / " + B("Y"), "add a note above / take this one away"),
                      (num(7), B("MENU"), "back")],
                     head=("", "Press", "What it does"), widths=(8 * mm, 25 * mm, None))),
          Spacer(1, 6),
          Paragraph("<b>FILE</b> steps through your Scala tunings, playing each as you come to it. Put <b>.scl</b> files in "
                    "the <b>scales</b> folder inside Jaffedrone's own (MUOS/application/Jaffedrone/scales; it is made the "
                    "first time the page opens). A tuning has 2 to 12 notes; a file with more can't be played.", P),
          Paragraph("<b>MOVES AS</b> is what SELECT and CHANGES do in it: stack CHORDS, wander as a RAGA over a tanpura, or "
                    "move a GAMELAN's beating pairs. <b>OCTAVE</b> is where the tuning repeats: 1200 cents, or a little "
                    "more for a stretched one, up to 3600.", P),
          Paragraph("The built in scales never change. The first change makes a tuning of the song's own, with a * after "
                    "its name: it is saved in the song and its presets and comes last on SCALE. " + B("START") + " + " +
                    B("◀") + " / " + B("▶") + " undo and redo, and KEY LOCK holds it.", P), PageBreak()]

    # -------------------------------------------------- USB and the sticks
    # -------------------------------------------------- the MIDI page
    s += [Paragraph("The MIDI page", H1),
          Paragraph("A MIDI keyboard or controller plays the voices and moves the settings. The MIDI page "
                    "sets how; it belongs to the Brick, not the song (kept in <b>midi.cfg</b>, kept when a preset "
                    "loads).", P),
          side(Brick("midi", {"DPAD": 1, "Y": 2, "X": 2, "A": 3, "R2": 4, "START": 5, "B": 5}),
               table([(num(1), B("◀") + " " + B("▶") + " " + B("▲") + " " + B("▼"), "choose a setting or a CC"),
                      (num(2), B("B") + " / " + B("X"), "change it (on the map: the CC, by hand)"),
                      (num(3), B("A"), "on the map: learn the entry's CC again (move a knob)"),
                      (num(4), B("R2") + " + " + B("Y"), "on the map: forget the entry"),
                      (num(5), B("START") + " + " + B("B"), "MIDI learn, on any page's selected control; again "
                                                             "to cancel")], widths=(9 * mm, 26 * mm, None)),
               Spacer(1, 6),
               Paragraph("Each key sounds its voice (its instrument and SOUND settings, level and pan) at its own "
                         "pitch on one of eight key voices beside the strings, so the drone and the song are "
                         "untouched and a muted string still plays from the keys. A voice plays four keys at once; a "
                         "fifth takes the place of its key held longest.", SMALL)),
          table([("VOICE 1-5", "each voice's own channel (OFF, or 1-16): its keys, and its CCs, come on it"),
                 ("OUT 1-5", "NOTE OUT, under each voice: OFF (the default), or the channel its ring hits "
                             "are sent on as notes (below, MIDI out)"),
                 ("KEYS", "the channel of the keys that play the voice selected on PLAY: ANY (every channel "
                          "that is no voice's) or one"),
                 ("VEL", "how much velocity matters: 100 as struck, 0 every key alike"),
                 ("TOUCH", "what aftertouch moves, a key's own on its note only: BOW (harder), TONE "
                           "(brighter), SWELL (level, from 35% up), VIBRATO, PITCH (up to two semitones), "
                           "HARM (the next harmonic past halfway), FOLD, BUZZ, or OFF"),
                 ("MOD", "what the mod wheel moves, the same choice"),
                 ("BEND", "the pitch bend range, 1 to 24 semitones"),
                 ("PLAY", "what a key does: BOTH plucks and bows while held, PLUCK only plucks (it rings on), "
                          "BOW only bows (it swells in), STRIKE drops the mallet"),
                 ("HOLD", "how long: SONG as PLAY MODE (RINGS while held, LATCH until let go), GATE while held, "
                          "LATCH a key drones on and the same key again lets it go"),
                 ("SHIFT", "every key moved, -24 to +24 semitones"),
                 ("SNAP", "SCALE: each key moves to the nearest note of the song's scale and root"),
                 ("POLY", "how many keys a voice plays at once, 1 to 4 (at 1, each key takes the last's place)"),
                 ("MIDI CLOCK", "CLOCK IN and OUT, START IN and OUT, IN DIV and OUT DIV: see MIDI CLOCK on the "
                                "next page"),
                 ("CC MAP", "each CC and what it sets. Select any control on SOUND, COMPOSE, MIX or SONG, "
                            "press " + B("START") + " + " + B("B") + " and move a knob: that CC now sets it. A "
                            "voice's control moves the voice of the channel the CC comes on (the selected one "
                            "on the others). CCs 1, 64, 74, 91, 120 and 123 are fixed")],
                widths=(24 * mm, None)),
          PageBreak()]
    s += [Paragraph("USB: MIDI and audio", H1),
          Paragraph("The Brick's USB-C port takes class-compliant MIDI and audio devices (through an OTG adapter "
                    "or a hub): keyboards, controllers, sequencers, drum machines and USB sound cards. They are "
                    "found as they are plugged in; a message names each one.", P),
          Paragraph("MIDI in", H2),
          table([("Notes", "a key plays the voice of its channel (the MIDI page), at its own pitch, four at once "
                           "a voice; it plucks as hard as it is struck and bows while held (a wind voice is "
                           "tongued and blown). In LATCH a key drones (a soft key swells in with the bow, a firm "
                           "one plucks) until let go, then fades over the voice's RELEASE. Keys sound with the "
                           "drone stopped and never start it"),
                 ("Pitch bend", "BEND semitones (2 at first)"),
                 ("Aftertouch, mod wheel", "what TOUCH and MOD move (BOW at first)"),
                 ("Program change", "1-10 load the presets 1-10, at once (gear that counts from 0: 0-9)"),
                 ("CC64", "sustain"), ("CC74", "TONE: darker / brighter"), ("CC91", "more / less reverb"),
                 ("Clock", "the tempo follows it (fitted over the last four beats of ticks, so USB's jitter "
                           "averages out; a new tempo taken in a beat), its phase held on the sound as it is heard; "
                           "START, CONTINUE, STOP and song position start, stop and place the drone, on the tick. "
                           "A tick lost on the way (a busy hub) is counted all the same")], widths=(34 * mm, None)),
          Paragraph("MIDI out", H2),
          Paragraph("While the drone plays, and no clock is coming in, Jaffedrone sends MIDI clock (24 a "
                    "quarter note) with START and STOP to every MIDI port, timed to the sound as it is heard "
                    "(the MIDI CLOCK switches, below, turn each off; OUT DIV sends it faster or slower). "
                    "It leads a drum machine or sequencer over USB as MONO+CLK does over the headphone jack. "
                    "Following a clock with CLOCK IN and CLOCK OUT both on, it passes the clock on to its other "
                    "MIDI ports and the Bricks following it, timed to its own sound as heard and never back to "
                    "the port it comes from, so a chain of gear lines up with what each one plays.", P),
          Paragraph("NOTE OUT: with a voice's OUT set to a channel (the MIDI page, under its channel), each hit "
                    "of its rings is sent as a note on that channel, at the string's pitch (to the nearest note) "
                    "and as hard as the ring hit it (ACCENT and LOOSE included), timed to when it is heard. Each "
                    "note is let go before the ring's next step, and every note at STOP, so a synth or sampler "
                    "doubles the rings in time. OUT is off at first; while every OUT is off, nothing is sent and "
                    "nothing is kept for it.", P),
          Paragraph("MIDI CLOCK (on the MIDI page)", H2),
          table([("CLOCK IN", "ON (the default) follows a clock that comes in; OFF ignores it (notes and CCs "
                              "still come in)"),
                 ("CLOCK OUT", "ON (the default) sends clock while the drone plays; with CLOCK IN on, only "
                               "until a clock comes in. OFF sends none"),
                 ("START IN", "ON (the default) starts, stops and places the drone with the clock's START, "
                              "STOP, CONTINUE and song position; OFF follows the clock's tempo only, so you "
                              "start and stop it yourself"),
                 ("START OUT", "ON (the default) sends START and STOP with the clock; OFF sends the clock "
                               "alone, for gear you start by hand"),
                 ("IN DIV", "the drone's tempo as a ratio of the clock that comes in: 1/4, 1/3, 1/2, 2/3, x1 "
                            "(the default), 3/2, x2, x3, x4. At 1/2 a drum machine at 120 drives the drone at "
                            "60, half time; song position lands at the same ratio"),
                 ("OUT DIV", "the clock sent as a ratio of the drone's tempo, the same choice: at x2 the gear "
                             "runs double time")], widths=(34 * mm, None)),
          Paragraph("They belong to the Brick, like WIFI SYNC: loading a preset keeps them.", SMALL),
          Paragraph("Linking Bricks", H2),
          Paragraph("Several Bricks play in time with one by cable, with no MIDI interface: the leader has a "
                    "powered USB hub in its top port, and each follower plugs its bottom (charging) port into "
                    "the hub with a data cable. The wiring decides who leads. Nothing to set up: Jaffedrone "
                    "offers its bottom port as a \"TrimUI clock link\", and a leader sends its clock, START and "
                    "STOP and where its sound is, about 50 times a second, so the followers sound together "
                    "within a tenth of a millisecond, up to 250 BPM. A follower plugged in mid-song comes in "
                    "at the leader's place; one with START IN off keeps the leader's tempo and bar but "
                    "starts and stops by hand. Columbia Street, HI5 and RadioScan link the same way, so any "
                    "of them can lead. A leader can use USB audio and MIDI gear on the same hub; one that "
                    "follows a drum machine's clock passes it on. <b>JD_LINK=0</b> in launch.sh leaves the "
                    "bottom port alone.", P),
          Paragraph("The leader also sends its sound to the Bricks on its hub that take it, over the same "
                    "cable, with where each moment of it falls in the music: Columbia Street records it "
                    "into a break, starting on the bar. <b>JD_LINK_AUDIO=0</b> doesn't send it.", P),
          Paragraph("Audio", H2),
          Paragraph("A USB sound card or DAC, once plugged in, takes the sound from the speaker and "
                    "headphones; unplugged, the sound comes back to them. It is played straight through "
                    "ALSA, not the system's mixer, from a thread on a core of its own (brickio, the sydilaxe "
                    "TrimUI apps' shared audio), and its buffer is kept for each interface in audio.txt. "
                    "Everything that keeps time (the MIDI clock out, the link, Wi-Fi sync) is timed to the "
                    "sound as heard through that interface, so Bricks on different interfaces meet at their "
                    "outputs.", P),
          Paragraph("Hold MENU for the audio pop-up's settings. Three of its rows show only when they apply. "
                    "<b>CLOCK</b>: an interface's own clock or its ADAT input's; NOT LOCKED means the chosen one has "
                    "no signal. <b>USB MIDI</b>: OFF leaves the output interface's own MIDI alone, for one whose MIDI "
                    "makes the sound stall, such as the bluebox; other MIDI devices keep working. <b>IPAD USB</b>: an "
                    "iPad on the bottom USB-C port records Jaffedrone (RECORD) or is its input (SAMPLE), with MIDI "
                    "both ways; choose the Brick as the input or output on the iPad. SAMPLE needs an input in use on the "
                    "ROUTING page when the app starts. The clock link stops following "
                    "while it is on. Tried on a Brick Pro only so far.", P),
          Paragraph("Settings", H2),
          Paragraph("In <b>launch.sh</b> in the app folder: <b>JD_MIDI_NOTES=CHANNELS</b> gives voices 1-5 "
                    "channels 1-5 until the MIDI page sets them; <b>JD_MIDI_CLOCK=0</b> never sends clock; <b>JD_MIDI_FOLLOW=0</b> never "
                    "follows it, whatever MIDI is set to; <b>JD_MIDI_RELAY=0</b> doesn't pass on a clock it follows; "
                    "<b>JD_MIDI_PROGRAM=0</b> ignores program changes; "
                    "<b>JD_AUDIO=internal</b> keeps the sound on the speaker and headphones; <b>JD_BUFFER=256</b> fixes "
                    "the interface's buffer; <b>JD_AUDIO_PATH=sdl</b> plays through the system's mixer as before.", SMALL),
          PageBreak()]
    s += [Paragraph("Routing: the inputs and outputs", H1),
          Paragraph("Hold MENU for the audio pop-up, choose <b>ROUTING</b> and press A: what comes into the USB "
                    "interface, through which effects, and where everything goes. It belongs to the Brick, not to the "
                    "song. L1 / R1 choose the source, UP / DOWN a row, B / X change it, R2 + B / X change an effect's "
                    "amount, START + X is the help, MENU goes back.", P),
          Spacer(1, 6), ImageFlow("routing", 300),
          Paragraph("One stereo input through a body, sympathetic strings, gongs and binaural.", P),
          Paragraph("<b>Presets.</b> MIX ONLY: the drone alone, as at first. STEMS: strings 1-5 on outputs 3-7 too. "
                    "TWO OUTS: the strings together on 3-4. FOUR OUTS: strings 1-2 on 3-4, 3-4 on 5-6 and 5 on 7-8, for "
                    "up to four USB interfaces on a powered hub (choose the others on the pop-up: MORE, OUTPUT 2 to 4). "
                    "THROUGH: the input in plain stereo. SEND FX: for a mixer's send, only what the effects make comes "
                    "back. RESONATOR: the same effects with the input heard too.", P),
          Paragraph("<b>An input</b> has IN, LEVEL (80 is as it comes), its effects in order, DRY SOUND (ON or WET "
                    "ONLY) and OUT: the main mix, outputs of its own, or the drone's own effects. STANDARD is one "
                    "stereo input with up to five effects; MULTI up to five inputs, each a pair or one channel, with up "
                    "to three effects each.", P),
          Paragraph("<b>The effects</b> are the input's own and sound with the drone stopped. BODY is an instrument's "
                    "wood; SYMP, sympathetic strings; AURA BOWL, GONG or GLASS ring on the drone's five notes; "
                    "BINAURAL sets the ears a beat apart; DELAY and REVERB follow. Body type, ring, beat (5 Hz while it "
                    "is OFF), delay and reverb times are the song's.", P),
          PageBreak(),
          ImageFlow("routing_multi", 300),
          Paragraph("MULTI: every input, its effects and its output at once, and how loud each comes in.", P),
          Paragraph("<b>On a mixer's send</b>: the send into the interface, the interface's output back into a stereo "
                    "channel, SEND FX. While the drone plays it comes back too: leave it stopped, or give it another "
                    "OUT, or OFF. Keep the return channel's own send down, or it feeds back.", P),
          Paragraph("<b>The first input turned on comes in at the next start</b>: the interface's inputs are opened only "
                    "then, and only if one is in use. LOAD is the inputs' share of the audio core's time: in red, use "
                    "fewer effects. An input sent to the drone's effects is about 11 ms later than one with its own.", P),
          Paragraph("<b>DRONE</b> sets the order of the drone's own effects, and its OUT: the main mix, a pair of its "
                    "own, or OFF. <b>STRINGS</b> gives each string an output of its own, dry and lined up with the mix, "
                    "to record or mix the five apart. They stay in the mix too; a string on the mix's pair takes it "
                    "over. What the interface has no output for is in the main mix.", P),
          PageBreak()]
    s += [Paragraph("Brick Pro: the sticks", H1),
          side(Brick("play_bow", {"LS": 1, "RS": 2}, pro=True),
               Paragraph("On the Brick Pro the sticks play the string selected on PLAY, and spring back when let "
                         "go: nothing they do is saved. Each stick reaches its controls' whole range, straight or "
                         "on a diagonal: it learns how far it really goes the first time it is pushed all the "
                         "way.", P),
               table([(num(1), "left stick ▲", "bow the string by hand: a light touch draws the bow lightly, "
                                               "all the way up as hard as the bow goes, half again as hard as R2 "
                                               "(a wind voice: blow)"),
                      ("", "left stick ◀ ▶", "bend the string, up to two semitones either way"),
                      (num(2), "right stick ▲ ▼", "HARM: up touches higher harmonics, to the 5th; down, lower, to "
                                                 "none (a wind voice: its register; struck: the mode the bow "
                                                 "sings)"),
                      ("", "right stick ◀ ▶", "the SOUND control on the stick (BRIGHT at first): right up to "
                                             "its most, left down to its least"),
                      ("", "L3 (left click)", "pluck the string"),
                      ("", "R3 (right click)", "the next chord; on SOUND, put the row under the cursor on the "
                                              "right stick"),
                      ("", "START + right stick ◀ ▶", "on PLAY, scrub the selected ring: it turns back or on, up "
                                                     "to half its steps, and springs back when let go")],
                     widths=(9 * mm, 30 * mm, None)),
               Spacer(1, 6),
               Paragraph("<b>JD_BEND=7</b> in launch.sh bends up to seven semitones.", SMALL)),
          Paragraph("Choosing the right stick's control", H2),
          side(Brick("sound_stick", {"RS": 1}, pro=True),
               Paragraph("On SOUND, move to a row (BOW, DECAY, BRIGHT, STIFF, FOLD or NOTE) and click "
                         "the right stick " + num(1) + ": its left / right now plays that control (hold " + B("R2") +
                         " as you click for a cell's second setting: POS, BUZZ). The choice is "
                         "kept. The rows the stick plays are marked on the selected string's column, and light up "
                         "while the stick moves them; the row shows the value playing (a pair shows its second, such as HARM, when that is what moves).", P),
               Paragraph("The lights", H2),
               Paragraph("The lights around the sticks show how far they are pushed: the left glows amber as it "
                         "bows and rose as it bends, the right green for the harmonics and gold for its SOUND "
                         "control, brighter the further each goes. At rest they are dark; on leaving, they show "
                         "what they showed before.", P),
               Paragraph("In launch.sh: <b>JD_LEDS=0</b> leaves the lights alone; <b>JD_STICK_REACH=80</b> takes a "
                         "stick to reach 80% of the way before it shows how far it goes (60 at first).", SMALL)),
          PageBreak()]

    # -------------------------------------------------- help, undo, copy and paste
    s += [Paragraph("Help, undo, copy and paste", H1),
          Paragraph("Four more " + B("START") + " combinations work on every page. The sound goes on through "
                    "all of them. Every page's footer ends with <b>START+X:HELP</b>, so the help is never "
                    "more than one press away.", P),
          side(Brick("help", {"START": 1, "X": 1, "DPAD": 2}),
               table([(num(1), B("START") + " + " + B("X"), "help: what the selected control does, and what "
                                                          "the buttons do on this page. Any press closes it "
                                                          "(and does nothing else)"),
                      (num(2), B("START") + " + " + B("◀"), "undo the last change (64 are kept)"),
                      ("", B("START") + " + " + B("▶"), "redo what was undone, until something new is changed"),
                      ("", B("START") + " + " + B("▲"), "copy the selected string's settings"),
                      ("", B("START") + " + " + B("▼"), "paste them onto the selected string")],
                     widths=(9 * mm, 26 * mm, None))),
          Paragraph("Undo takes back a change made by hand, from MIDI or by learning: quick presses on one "
                    "setting are one step, so a run of " + B("X") + " comes back at once. A chord change by "
                    "the song is not a step and stays.", P),
          Paragraph("What is copied follows the page: on RHYTHM the string's rings (their steps, pulses, "
                    "rotation, rate, chance, phase and length), on SOUND its voice and tone, on MIX its level, "
                    "pan, gate, attack, release, accent and AURA, and elsewhere everything but its note and fine tuning. Paste is one step to undo.", P),
          PageBreak()]
    # -------------------------------------------------- recording, tap tempo
    s += [Paragraph("Record, and tap the tempo", H1),
          Paragraph("Both work on every page, with " + B("START") + " held.", P),
          side(Brick("recording", {"START": 1, "R1": 1, "L1": 2}),
               table([(num(1), B("START") + " + " + B("R1"), "record what you hear; again ends it. The light in the "
                                                           "header blinks until the bar line, then stays red with the "
                                                           "time beside it"),
                      (num(2), B("START") + " + " + B("L1"), "tap the tempo: keep " + B("START") + " held and tap "
                                                           "on the beat. The last six taps count")],
                     widths=(9 * mm, 26 * mm, None))),
          Paragraph("With the drone running, a recording begins on the next bar line. With it stopped, it begins at "
                    "once, for strings played by hand. It is saved in Jaffedrone's folder as "
                    "<b>rec/JAFFEDRONE_001.wav</b>, then 002 and on; nothing is written over.", P),
          Paragraph("To have each string in a file of its own as well, hold " + B("MENU") + " for the audio pop-up and "
                    "set <b>RECORD</b> to MIX + EACH STRING. These are dry, without the delay, reverb and body, and "
                    "line up with the mix.", P),
          Paragraph("The inputs played through the app are in the recording. While a MIDI clock or Wi-Fi sync sets "
                    "the tempo, it can't be tapped.", P),
          PageBreak()]
    # -------------------------------------------------- log + quick reference
    s += [Paragraph("Quick reference", H1),
          side(Brick("play", {"START": "S", "SELECT": "s", "MENU": "M", "L1": "1", "R1": "2", "L2": "3",
                              "R2": "4"}, width=56 * mm),
               table([(B("START"), "start / stop the drone"),
                      (B("L1") + " / " + B("R1"), "previous / next page"),
                      (B("START") + " + " + B("A"), "PLAY MODE: RINGS / LATCH"),
                      (B("START") + " + " + B("L1") + " / " + B("R1"), "tap the tempo / record, and end it"),
                      ("LATCH " + B("B") + " / " + B("Y") + " " + B("X"), "harmonic (held) / bow attack"),
                      (B("START") + " + " + B("SELECT"), "the log: OFF / BASIC / DETAIL"),
                      (B("START") + " + " + B("B"), "MIDI learn the selected control"),
                      (B("START") + " + " + B("X"), "help on the selected control"),
                      (B("START") + " + " + B("◀") + " / " + B("▶"), "undo / redo"),
                      (B("START") + " + " + B("▲") + " / " + B("▼"), "copy / paste a string"),
                      (B("START") + " + " + B("L2") + " / " + B("R2"), "off PLAY: store snapshot A / B"),
                      ("SONG " + B("L2") + " + " + B("A"), "the preset chain from a slot / stop"),
                      (B("SELECT"), "next chord"),
                      (B("L2"), "pluck (wind: tongue); LATCH: on / let go"),
                      (B("START") + " + " + B("L2"), "drop the dulcimer mallet (wind: flutter tongue)"),
                      (B("R2"), "bow while held (wind: blow); LATCH: bow on / let go"),
                      (B("L2") + " + " + B("R2"), "harmonic (wind: overblow), either first"),
                      (B("START") + " + " + B("R2"), "quiet view"),
                      (B("L2") + " + ...", "shape the ring, mute (" + B("A") + ")"),
                      (B("R2") + " + ...", "scale, tone, chance, body"),
                      (B("MENU"), "leave")], widths=(36 * mm, None)), dw=60 * mm),
          Paragraph("The log", H2),
          Paragraph(B("START") + " + " + B("SELECT") + " cycles the log through OFF, BASIC and DETAIL. It is "
                    "written to <b>jaffedrone_log.txt</b> in the app folder: how hard the audio is working, any "
                    "dropouts, the levels, each voice's tuning (DETAIL) and what was played, with suggestions "
                    "when something could be better. If you hear crackles, set <b>JD_BUFFER=1024</b> in "
                    "<b>launch.sh</b>.", P)]

    doc.build(s, onFirstPage=cover, onLaterPages=later)


class ImageFlow(Flowable):
    """a screenshot, w points wide, with a fine frame"""

    def __init__(self, name, w):
        super().__init__()
        self.name, self.width, self.height = name, w, w * 0.75

    def wrap(self, aw, ah):
        return self.width, self.height

    def draw(self):
        self.canv.drawImage(shot(self.name), 0, 0, self.width, self.height)
        self.canv.setStrokeColor(colors.HexColor("#c9c3b8"))
        self.canv.setLineWidth(0.5)
        self.canv.rect(0, 0, self.width, self.height, fill=0, stroke=1)


if __name__ == "__main__":
    SHOT_DIR, OUT = sys.argv[1], sys.argv[2]
    TMP_DIR = os.path.join(ROOT, "build", "manual_png")  # the screenshots as PNG, made once
    os.makedirs(TMP_DIR, exist_ok=True)
    # a release build passes its tag's version; otherwise the one in the source
    VERSION = os.environ.get("JD_VERSION") or re.search(r'#define JD_VERSION "([^"]+)"', open(os.path.join(ROOT, "src", "engine.h")).read()).group(1)
    build(OUT)
