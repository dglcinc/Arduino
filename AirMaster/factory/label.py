# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright David Lewis
"""One AirMaster's label, full size: the Rev C label from pivac hardware/label/gen-label.py (`revc`), with the title block
centred and moved up to make room for the unit's setup details and a QR code that joins its setup network. The Rev C LEDs
shine through holes in the base's floor under the right-hand cover screw, so that screw's notch runs on to the bottom
edge and the LED names stand left of the slot. Every pointer and pin letter sits at
its part's true position, as on the generic label. Coordinates are millimetres from the box's centre, seen from outside
the base with the top panel up, y up. Needs segno for the QR code and Chrome for the PDF.

`rev="d"` draws the Rev D label instead, for the face of the printed case (pivac hardware/ahpd-case.py, whose case
drawing shows the same layout): a plain 56.8 x 54.4 mm rectangle with each port named at its notch, the LED names down
the left edge beside the holes, and the setup details beside a larger code, all inside a heavy black frame with
rounded corners that leaves a thin white border at the cut line. Its coordinates are the board's, in millimetres from
the board's top left corner as seen from the front, y down."""
import os, subprocess, tempfile
import segno

CHROME = os.environ.get("AIRMASTER_CHROME", "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")
HW, HH = 28.5, 30.0                # label half width and height: the base's flat face is +/-28.67 by +/-30.13
SY, NH, NX = 7.33, 3.7, 21.3       # screw height, notch half height, notch inner x
INK, GREY, BLUE = "#111111", "#777777", "#062d60"            # BLUE: JLCPCB blue mask, the mean of its order preview and a photo of the board
FONT = "Helvetica Neue, Helvetica, Arial, sans-serif"
MONO = "Menlo, Consolas, monospace"
LEDS = (("PWR", 1.5, "#18a848"), ("FAN", -2.5, "#e8b400"), ("Y1", -6.5, "#1f5fd8"), ("Y2", -10.5, "#1f5fd8"),
        ("W1", -14.5, "#d8261c"), ("W2", -18.5, "#d8261c"))
QR_SIZE, QR_LEFT, QR_TOP = 11.5, -25.0, -7.0     # 1.3 mm or more of white on every side: the code's quiet zone
BT, BP = -24.75, -27.15            # bottom legends' baselines: plug name, pin letters and arrow 0.8 mm apart

def X(x): return x + HW
def Y(y): return HH - y

def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")

def text(x, y, s, size, weight="normal", anchor="middle", fill=INK, font=FONT):
    return f'<text x="{X(x):.2f}" y="{Y(y):.2f}" font-size="{size}" font-weight="{weight}" text-anchor="{anchor}" fill="{fill}" font-family="{font}">{s}</text>'

def tri(x, y, d):
    s = 0.9
    p = {"up": [(x - s, y - 1.3), (x + s, y - 1.3), (x, y)], "down": [(x - s, y + 1.3), (x + s, y + 1.3), (x, y)],
         "right": [(x - 1.3, y - s), (x - 1.3, y + s), (x, y)]}[d]
    return '<polygon points="%s" fill="%s"/>' % (" ".join(f"{X(a):.2f},{Y(b):.2f}" for a, b in p), INK)

def outline():
    r, n = 3.0, 1.2
    top, bot = SY + NH, SY - NH
    p = [f"M {X(-HW + r):.2f} {Y(HH):.2f}", f"L {X(HW - r):.2f} {Y(HH):.2f}", f"A {r} {r} 0 0 1 {X(HW):.2f} {Y(HH - r):.2f}",
         f"L {X(HW):.2f} {Y(top):.2f}", f"L {X(NX + n):.2f} {Y(top):.2f}", f"A {n} {n} 0 0 0 {X(NX):.2f} {Y(top - n):.2f}",
         f"L {X(NX):.2f} {Y(-HH + r):.2f}", f"A {r} {r} 0 0 1 {X(NX - r):.2f} {Y(-HH):.2f}", f"L {X(-HW + r):.2f} {Y(-HH):.2f}",
         f"A {r} {r} 0 0 1 {X(-HW):.2f} {Y(-HH + r):.2f}", f"L {X(-HW):.2f} {Y(bot):.2f}", f"L {X(-NX - n):.2f} {Y(bot):.2f}",
         f"A {n} {n} 0 0 0 {X(-NX):.2f} {Y(bot + n):.2f}", f"L {X(-NX):.2f} {Y(top - n):.2f}", f"A {n} {n} 0 0 0 {X(-NX - n):.2f} {Y(top):.2f}",
         f"L {X(-HW):.2f} {Y(top):.2f}", f"L {X(-HW):.2f} {Y(HH - r):.2f}", f"A {r} {r} 0 0 1 {X(-HW + r):.2f} {Y(HH):.2f}", "Z"]
    return " ".join(p)

def monogram(cx, cy, scale, fill="none", letters=INK, outer=None, at=None):
    """hardware/dl-monogram.svg, ring and letters, without its white square, all in `letters`. With `fill`, the disc
    behind them takes that colour, as the board's silkscreen sits on its mask; with `outer`, a ring of the same weight
    in that colour closes round the monogram's own."""
    px, py = at or (X(cx), Y(cy))
    return (f'<g transform="translate({px:.2f} {py:.2f}) scale({scale})" fill="{letters}">'
            + (f'<circle r="4.775" fill="{fill}" stroke="{outer}" stroke-width="0.35"/>' if outer else "")
            + f'<circle r="4.425" fill="{"none" if outer else fill}" stroke="{letters}" stroke-width="0.35"/>'
            '<path d="M -2.35 1.01 L -2.35 -2.51 A 0.24 0.24 0 0 1 -2.11 -2.75 L -1.55 -2.75 A 2 2 0 0 1 -1.55 1.25 L -2.11 1.25 A 0.24 0.24 0 0 1 -2.35 1.01 Z M -1.55 -1.95 L -1.55 0.45 A 1.2 1.2 0 0 0 -1.55 -1.95 Z"/>'
            '<path d="M 0.8 -1.23 A 0.24 0.24 0 0 1 1.04 -1.47 L 1.36 -1.47 A 0.24 0.24 0 0 1 1.6 -1.23 L 1.6 1.59 A 0.14 0.14 0 0 0 1.74 1.73 L 2.793 1.73 A 0.24 0.24 0 0 1 3.033 1.97 L 3.033 2.29 A 0.24 0.24 0 0 1 2.793 2.53 L 1.04 2.53 A 0.24 0.24 0 0 1 0.8 2.29 Z"/></g>')

def wifi_qr_text(ssid, password):
    """The standard WiFi QR text. The unit id and the password alphabet hold none of the characters it would need to escape."""
    for c in ';,:\\"':
        if c in ssid or c in password:
            raise ValueError("needs escaping: " + c)
    return f"WIFI:T:WPA;S:{ssid};P:{password};;"

def qr_svg(payload, left=None, top=None, size=QR_SIZE):
    """The code with its top left at left, top on the page; the Rev C position when they are not given."""
    q = segno.make(payload, error="m", micro=False)
    rows = list(q.matrix)
    m = size / len(rows)
    left, top = (X(QR_LEFT), Y(QR_TOP)) if left is None else (left, top)
    d = "".join(f"M{left + c * m:.3f} {top + r * m:.3f}h{m:.3f}v{m:.3f}h-{m:.3f}z"
                for r, row in enumerate(rows) for c, v in enumerate(row) if v)
    return f'<path d="{d}" fill="#000" shape-rendering="crispEdges"/>'

def art(serial, unit_id, password):
    ssid = "AirMaster-" + unit_id
    a = [f'<path d="{outline()}" fill="#ffffff"/>']
    # title block
    a += [monogram(0, 16.0, 0.846, BLUE, "#ffffff", BLUE), text(0, 6.53, "AirMaster", 5.6, "bold"), text(0, SY - NH, "for Unico SMART controller", 1.9)]
    # the monogram 10 % up from its centred size, its top kept at 20.2 below the R C line; the tagline's baseline on the bottom of the cover-screw notches (y SY - NH)
    # this unit: scan the code, or type what it says
    a.append(qr_svg(wifi_qr_text(ssid, password)))
    tx = QR_LEFT + QR_SIZE + 1.5
    a += [text(tx, -6.3, "To set up:", 2.1, anchor="start"),
          text(tx, -8.9, "scan QR or join WiFi &#8595;", 2.1, anchor="start"),
          text(tx, -12.0, esc(ssid), 2.8, "bold", "start"),
          text(tx, -14.7, "Password", 2.1, anchor="start"),
          text(tx, -17.6, esc(password), 2.8, "bold", "start", font=MONO),
          text(tx, -20.2, "S/N " + esc(serial), 2.0, anchor="start", fill=GREY)]
    # top panel: 24 VAC with its true pin positions, the Pico's port, the Unico's USB
    a += [tri(-19.0, HH - 0.25, "up"), text(-19.0, 24.9, "24 VAC", 2.5, "bold"), text(-20.91, 22.2, "R", 2.2), text(-17.09, 22.2, "C", 2.2)]
    a += [tri(0, HH - 0.25, "up"), text(0, 24.9, "PROG", 2.5, "bold"), text(0, 22.2, "24 VAC off", 2.0)]
    a += [tri(19.8, HH - 0.25, "up"), text(19.8, 24.9, "UNICO", 2.5, "bold"), text(19.8, 22.2, "USB", 2.2)]
    # bottom panel: sensor plugs, pin letters at the true 2.5 mm pitch
    a += [tri(-20.0, -HH + 0.25, "down"), text(-20.0, BT, "AIR NTC", 2.5, "bold")]
    for x, s in ((-23.75, "S"), (-21.25, "&#8211;"), (-18.75, "R"), (-16.25, "&#8211;")):
        a.append(text(x, BP, s, 2.2))
    # the slot takes the plug's G end, so the legend and its pin letters stand 1.5 mm left of true
    a += [tri(18.9, -HH + 0.25, "down"), text(20.3, BT, "1-WIRE", 2.5, "bold", "end")]
    for x, s in ((14.9, "V"), (17.4, "D"), (19.9, "G")):
        a.append(text(x, BP, s, 2.2))
    a.append(text(0, -27.6, "&#169; 2026 David Lewis", 1.5, fill=GREY))
    # LEDs through the floor, in the slot, so the lit LED shows its own colour: a name and a pointer to its hole
    for name, y, col in LEDS:
        a.append(tri(NX - 0.4, y, "right"))
        a.append(text(19.0, y - 0.8, name, 2.3, "bold", "end"))
    return "\n".join(a)

# Rev D: the label's rectangle in the board's frame, 0.3 mm inside the face's pocket on every side
DX0, DX1, DY0, DY1 = 7.9, 64.7, 0.8, 55.2
D_LEDS = (("PWR", 21.0), ("FAN", 25.0), ("Y1", 29.0), ("Y2", 33.0), ("W1", 37.0), ("W2", 41.0))   # each LED's y on the board
D_NAME, D_CAP = 15.6, 0.716        # the name's baseline, and Helvetica's capital height as a share of the font size
D_EDGE, D_LINE, D_PAD, D_R = 0.7, 0.9, 0.5, 3.0   # the frame: white border outside it, line width, clear space inside, outer corner radius
D_GX, D_GP = 20.5, 6.3             # the setup block's left edge, and the pitch of its three key and value groups

def size(rev="c"):
    """A label's width and height in millimetres."""
    return (DX1 - DX0, DY1 - DY0) if rev == "d" else (2 * HW, 2 * HH)

def art_d(serial, unit_id, password):
    ssid = "AirMaster-" + unit_id
    def t(x, y, s, size, weight="normal", anchor="middle", fill=INK, font=FONT):
        return f'<text x="{x - DX0:.2f}" y="{y - DY0:.2f}" font-size="{size}" font-weight="{weight}" text-anchor="{anchor}" fill="{fill}" font-family="{font}">{s}</text>'
    def tri(x, y, d):
        a, b = {"up": ((-0.9, 1.3), (0.9, 1.3)), "down": ((-0.9, -1.3), (0.9, -1.3)), "left": ((1.3, -0.9), (1.3, 0.9))}[d]
        return '<polygon points="%s" fill="%s"/>' % (" ".join(f"{px - DX0:.2f},{py - DY0:.2f}" for px, py in ((x, y), (x + a[0], y + a[1]), (x + b[0], y + b[1]))), INK)
    a = [f'<rect width="{DX1 - DX0}" height="{DY1 - DY0}" fill="#ffffff"/>']
    # power end: the Unico's USB, the Pico's port, 24 VAC with its true pin positions
    for xc, name, sub in ((14.7, "UNICO", "USB"), (35.5, "PROG", "24 VAC off"), (54.5, "24 VAC", "")):
        a += [tri(xc, DY0 + 0.25, "up"), t(xc, DY0 + 4.6, name, 2.5, "bold")]
        if sub:
            a.append(t(xc, DY0 + 7.3, sub, 2.1))
    a += [t(52.6, DY0 + 7.3, "C", 2.2), t(56.4, DY0 + 7.3, "R", 2.2)]
    # sensor end: J3 stands left of the label's edge, so its pointer and name sit at the edge
    a += [tri(8.8, DY1 - 0.25, "down"), t(DX0 + 0.7, DY1 - 5.0, "SUP", 2.5, "bold", "start"), t(11.2, DY1 - 2.6, "NTC", 2.0)]
    a += [tri(17.85, DY1 - 0.25, "down"), t(17.85, DY1 - 5.0, "RET", 2.5, "bold"), t(17.85, DY1 - 2.6, "NTC", 2.0)]
    a += [tri(56.5, DY1 - 0.25, "down"), t(56.5, DY1 - 5.0, "1-WIRE", 2.5, "bold")]
    a += [t(x, DY1 - 2.6, c, 2.2) for x, c in ((54.0, "G"), (56.5, "D"), (59.0, "V"))]
    # the LEDs show through holes left of the label: a pointer at each one's height, and its name
    for name, y in D_LEDS:
        a += [tri(DX0 + 0.3, y, "left"), t(DX0 + 2.4, y + 0.85, name, 2.3, "bold", "start")]
    # title block: the monogram, the name and the tag line, centred as one between the side margins. Widths are
    # Helvetica's: the name is 4.612 em in bold and the tag line 13.837 em in regular
    my = D_NAME - D_CAP * 5.6 / 2 + 0.5
    mr = (4.775 + 0.175) * 0.95
    tw = max(6.0 + 4.612 * 5.6, 6.2 + 13.837 * 1.9) + mr
    tx0 = (DX0 + DX1) / 2 - tw / 2 + mr
    a += [monogram(0, 0, 0.95, BLUE, "#ffffff", BLUE, at=(tx0 - DX0, my - DY0)),
          t(tx0 + 6.0, D_NAME, "AirMaster", 5.6, "bold", "start"),
          t(tx0 + 6.2, my + mr - 0.5, "for the Unico SMART controller", 1.9, anchor="start")]
    # this unit: one line of instruction, then the code as tall as the three groups beside it, the block midway
    # between the monogram's foot and the tops of the plug names
    gy = ((my + mr) + (DY1 - 5.0 - D_CAP * 2.5)) / 2 - ((2 * D_GP + 3.2) - (3.3 + D_CAP * 2.1)) / 2
    qs = 2 * D_GP + 3.2 + 1.5
    a += [t(D_GX, gy - 3.3, "To set up, scan the code or join the WiFi:", 2.1, anchor="start"),
          qr_svg(wifi_qr_text(ssid, password), D_GX - DX0, gy - 1.5 - DY0, qs)]
    for i, (key, value, font) in enumerate((("WiFi", ssid, FONT), ("Password", password, MONO), ("Serial number", serial, FONT))):
        a += [t(D_GX + qs + 2.2, gy + i * D_GP, key, 1.9, anchor="start", fill=GREY),
              t(D_GX + qs + 2.2, gy + i * D_GP + 3.2, esc(value), 2.8, "bold", "start", font=font)]
    a.append(t(36.0, DY1 - 0.9, "&#169; 2026 David Lewis", 1.5, fill=GREY))
    return "\n".join(a)

def svg(serial, unit_id, password, cut=True, rev="c"):
    w, h = size(rev)
    if rev == "d":
        # a heavy black line with rounded corners frames the label, D_EDGE in from the cut line, so a label cut on
        # the grey line keeps a thin white border outside the black. The art is drawn for the whole rectangle and
        # shrunk about its centre to stand D_PAD clear of the line, so each pointer falls a little inside its plug.
        c = f'<rect width="{w:.2f}" height="{h:.2f}" rx="{D_R + D_EDGE:.2f}" fill="none" stroke="{GREY}" stroke-width="0.1"/>' if cut else ""
        k = 1 - 2 * (D_EDGE + D_LINE + D_PAD) / w
        body = (f'<g transform="translate({w / 2:.3f} {h / 2:.3f}) scale({k:.4f}) translate({-w / 2:.3f} {-h / 2:.3f})">{art_d(serial, unit_id, password)}</g>'
                f'<rect x="{D_EDGE + D_LINE / 2:.2f}" y="{D_EDGE + D_LINE / 2:.2f}" width="{w - 2 * D_EDGE - D_LINE:.2f}" height="{h - 2 * D_EDGE - D_LINE:.2f}" '
                f'rx="{D_R - D_LINE / 2:.2f}" fill="none" stroke="#000000" stroke-width="{D_LINE}"/>')
    else:
        c = f'<path d="{outline()}" fill="none" stroke="{GREY}" stroke-width="0.1"/>' if cut else ""
        body = art(serial, unit_id, password)
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{w:.1f}mm" height="{h:.1f}mm" viewBox="0 0 {w:.1f} {h:.1f}">{body}{c}</svg>'

def _chrome(html, pdf=None, png=None, size=None):
    fd, name = tempfile.mkstemp(suffix=".html")
    os.fchmod(fd, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(html)
    args = [CHROME, "--headless=new", "--disable-gpu", "--no-pdf-header-footer", "--force-device-scale-factor=4"]
    if pdf:
        args.append("--print-to-pdf=" + pdf)
    if png:
        args += ["--screenshot=" + png, "--window-size=%d,%d" % size]
    try:
        subprocess.run(args + ["file://" + name], check=True, capture_output=True, timeout=120)
    finally:
        os.unlink(name)

def _page(w, h, body):
    return f'<!doctype html><html><head><style>@page{{size:{w} {h};margin:0}}html,body{{margin:0;padding:0;background:#fff}}svg{{display:block}}</style></head><body>{body}</body></html>'

def sheet_pdf(units, path, rev="c"):
    """Letter pages of 12 labels, in serial order, with a scale check. units: dicts with serial, unit_id, password."""
    w, h = size(rev)
    cut = "Cut on the grey line." if rev == "d" else "Cut on the grey line, including the left notch and the right slot, which clear the cover screws and the LED holes."
    gap_x, gap_y, top = 6.0, 2.5, 6.0
    left = (215.9 - 3 * w - 2 * gap_x) / 2          # centred across Letter
    bar_top = top + 4 * h + 3 * gap_y + 3.0          # 3 mm under the last row
    spots = [(left + c * (w + gap_x), top + r * (h + gap_y)) for r in range(4) for c in range(3)]
    bar = (f'<div style="position:absolute;left:{left:.1f}mm;top:{bar_top:.1f}mm;width:{3 * w + 2 * gap_x:.1f}mm;font:8pt Helvetica,Arial,sans-serif">'
           '<div style="width:50mm;height:1.5mm;background:#111"></div>'
           '<div style="margin-top:1mm">Print at 100 %: this bar must measure 50 mm. ' + cut + '</div></div>')
    pages = []
    for i in range(0, len(units), 12):
        cells = "".join(f'<div style="position:absolute;left:{x}mm;top:{y}mm">{svg(u["serial"], u["unit_id"], u["password"], rev=rev)}</div>'
                        for (x, y), u in zip(spots, units[i:i + 12]))
        pages.append(f'<div style="position:relative;width:8.5in;height:11in;overflow:hidden;page-break-after:always">{cells}{bar}</div>')
    _chrome(_page("8.5in", "11in", "".join(pages)), pdf=path)

def preview_png(u, path, k=10, rev="c"):
    w, h = size(rev)
    big = f'<div style="padding:{k*2}px;background:#fff">' + svg(u["serial"], u["unit_id"], u["password"], rev=rev).replace(f'width="{w:.1f}mm" height="{h:.1f}mm"', f'width="{w*k:.0f}" height="{h*k:.0f}"') + '</div>'
    _chrome(_page("auto", "auto", big), png=path, size=(int(w * k + 4 * k), int(h * k + 4 * k)))
