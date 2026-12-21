"""Generate the Automobili Lamborghini VMU screen from the user's two images (not in the repository):
  art/logo_vmu.png      the oval badge on a transparent background: its layout is redrawn by hand
                        for the 48x32 monochrome frame (src/dc_vmu_art.h), since script lettering
                        does not survive a direct conversion;
  art/vmu_dreamcolor.png the badge over the sky: the DreamColor Plus colour image (dreamcolor_vmu/)
                        and, reduced to 32x32 16 colours, the save-file icon (src/dc_vmu_icon.h).
Run: python tools/make_vmu_art.py"""
import math, os, sys
W, H = 48, 32
g = [[0] * W for _ in range(H)]
F3 = {
    'A': [".#.", "#.#", "###", "#.#", "#.#"], 'U': ["#.#", "#.#", "#.#", "#.#", "###"],
    'T': ["###", ".#.", ".#.", ".#.", ".#."], 'O': [".#.", "#.#", "#.#", "#.#", ".#."],
    'M': ["#.#", "###", "###", "#.#", "#.#"], 'B': ["##.", "#.#", "##.", "#.#", "##."],
    'I': ["###", ".#.", ".#.", ".#.", "###"], 'L': ["#..", "#..", "#..", "#..", "###"],
    'R': ["##.", "#.#", "##.", "#.#", "#.#"], 'G': [".##", "#..", "#.#", "#.#", ".##"],
    'H': ["#.#", "#.#", "###", "#.#", "#.#"], 'N': ["#.#", "###", "###", "###", "#.#"]}
CX, CY, RX, RY = 23.5, 15.5, 23.6, 15.4
def inside(x, y, rx, ry):
    return ((x - CX) / rx) ** 2 + ((y - CY) / ry) ** 2 <= 1.0
# the badge: a dark 2-pixel ring (the red rim) around a light field (the yellow oval)
for y in range(H):
    for x in range(W):
        if inside(x, y, RX, RY) and not inside(x, y, RX - 2.2, RY - 2.2):
            g[y][x] = 1
TXT = set()
def text3(s, y):
    w = len(s) * 4 - 1; x0 = (W - w) // 2
    for i, ch in enumerate(s):
        for r, row in enumerate(F3[ch]):
            for c, p in enumerate(row):
                if p == '#': TXT.add((x0 + i * 4 + c, y + r))
text3("AUTOMOBILI", 7)
# LAMBORGHINI: the big word, 3x5 letters doubled in height (3x10) with an underline swash
w = 11 * 4 - 1; x0 = (W - w) // 2
for i, ch in enumerate("LAMBORGHINI"):
    for r, row in enumerate(F3[ch]):
        for c, p in enumerate(row):
            if p == '#':
                for k in (0, 1): TXT.add((x0 + i * 4 + c, 15 + r * 2 + k))
for (x, y) in TXT:                       # a clear 1-pixel halo so the letters read over the rim
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            if 0 <= x + dx < W and 0 <= y + dy < H: g[y + dy][x + dx] = 0
for (x, y) in TXT: g[y][x] = 1
for y in range(H): print(''.join('#' if v else '.' for v in g[y]), file=sys.stderr)
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
import vmu_out
root = os.path.dirname(here)
color_src = os.path.join(root, "art", "vmu_dreamcolor.png")
h = vmu_out.write_header(os.path.join(root, "src", "dc_vmu_art.h"), g, "k_vmu_lcd", "Automobili Lamborghini")
vmu_out.write_dreamcolor(os.path.join(root, "dreamcolor_vmu"), "AUTOMOBILI_LAMBORGHINI_DC", h, color_src, os.path.join(root, "art"))
icon = vmu_out.write_icon_header(os.path.join(root, "src", "dc_vmu_icon.h"), color_src, "Automobili Lamborghini")
vmu_out.write_icon_preview(icon, os.path.join(root, "art", "vmu_icon_preview.png"))
vmu_out.write_mono_preview(g, os.path.join(root, "art", "vmu_mono_preview.png"))
print(f"hash 0x{h:08X}")
