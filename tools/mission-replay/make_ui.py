# Makes the small pictures of the menu in the folder ui, at twice the size of a 1080p screen, in the look Slipstream. Needs Pillow.
# render SHOT.txt OUT.png [BACKGROUND]: draws what fakehost.cpp wrote in build\fake, to look at a page without the game.
import os, sys
from PIL import Image, ImageChops, ImageDraw, ImageFont, ImageOps

HERE = os.path.dirname(os.path.abspath(__file__))
UI = os.path.join(HERE, 'ui')
PINK, MIDDLE, CYAN, ACCENT, WHITE = (255, 61, 139), (140, 121, 178), (25, 180, 216), (111, 224, 247), (255, 255, 255)
TOP, LOW = (30, 35, 80), (14, 16, 41)
S, AA, LEAN = 2, 4, 0.14


def shape(w, h, points):  # points are in pixels of a 1080p screen
    m = Image.new('L', (round(w * S) * AA, round(h * S) * AA))
    ImageDraw.Draw(m).polygon([(x * S * AA, y * S * AA) for x, y in points], 255)
    return m.resize((round(w * S), round(h * S)), Image.LANCZOS)


def leaning(w, h, x=0, y=0, of=None):  # a box that leans to the right. of: the size of the picture, if it is bigger
    k = LEAN * h
    W, H = of or (w + k, h)
    return shape(W, H, [(x + k, y), (x + k + w, y), (x + w, y + h), (x, y + h)])


def mix(a, b, t):
    return tuple(round(p + (q - p) * t) for p, q in zip(a, b))


def gradient(size, stops, down=False):
    n = size[1] if down else size[0]
    line = Image.new('RGB', (1, n) if down else (n, 1))
    for i in range(n):
        t = i / max(1, n - 1) * (len(stops) - 1)
        j = min(int(t), len(stops) - 2)
        line.putpixel((0, i) if down else (i, 0), mix(stops[j], stops[j + 1], t - j))
    return line.resize(size)


def save(name, color, alpha):
    img = color.convert('RGBA')
    img.putalpha(alpha)
    img.save(os.path.join(UI, name + '.png'), optimize=True)


def bright(name, w, h):
    m = leaning(w, h)
    save(name, gradient(m.size, [PINK, MIDDLE, CYAN]), m)


def glass(name, w, h, line=0):  # a window: darker at the bottom, and a bright line of LINE pixels at the top
    m = leaning(w, h)
    img = gradient(m.size, [TOP, LOW], True)
    alpha = ImageChops.multiply(m, gradient(m.size, [(round(255 * 0.93),) * 3, (round(255 * 0.96),) * 3], True).convert('L'))
    if line:
        img.paste(gradient((m.width, line * S), [PINK, MIDDLE, CYAN]), (0, 0))
        alpha.paste(m.crop((0, 0, m.width, line * S)), (0, 0))
    save(name, img, alpha)


def flat(name, m, rgb, a=1.0):
    save(name, Image.new('RGB', m.size, rgb), m.point(lambda v: round(v * a)))


def title():  # the card for the name of the mod, and its shadow. kTitleW in menu_draw.inc is this width
    font = ImageFont.truetype(os.path.join(UI, 'GoldmanSlanted-Bold.ttf'), 480)
    w = round(font.getlength('MISSION & MOMENTS REPLAY') / 10) + 80
    code = open(os.path.join(HERE, 'menu_draw.inc'), encoding='utf8').read()
    assert 'kTitleW = %d' % w in code, 'kTitleW must be %d' % w
    k = LEAN * 82
    size = (w + k + 10, 92)
    card, shadow = leaning(w, 82, 0, 0, size), leaning(w, 82, 10, 10, size)
    img = Image.new('RGBA', card.size, LOW + (0,))
    img.putalpha(shadow.point(lambda v: round(v * 0.75)))
    front = gradient(card.size, [PINK, MIDDLE, CYAN]).convert('RGBA')
    front.putalpha(card)
    Image.alpha_composite(img, front).save(os.path.join(UI, 'title.png'), optimize=True)


def make():
    title()
    glass('left', 590, 640, 5)
    glass('right', 690, 640, 5)
    glass('keys', 1292, 48)
    glass('tab', 210, 56)
    flat('tab_on', leaning(230, 56), ACCENT)
    for name, w, h in (('row', 566, 58), ('row_more', 550, 58), ('low', 566, 53), ('low_more', 550, 53), ('step', 42, 36), ('pill', 110, 24)):
        bright(name, w, h)
    for name, rgb in (('arrow', ACCENT), ('arrow_on', WHITE)):
        flat(name, shape(10, 16, [(0, 0), (10, 8), (0, 16)]), rgb)
        flat(name + '_back', shape(10, 16, [(10, 0), (0, 8), (10, 16)]), rgb)
    outer = leaning(538, 58)  # the field for a name: dark, with a thin bright edge
    inner = leaning(534, 54, 2, 2, (538 + LEAN * 58, 58))
    img = Image.new('RGB', outer.size)
    edge = ImageChops.subtract(outer, inner)
    img.paste(ACCENT, mask=edge)
    save('field', img, ImageChops.lighter(inner.point(lambda v: v // 2), edge))
    save('bar', gradient((6 * S, 64 * S), [PINK, MIDDLE, CYAN], True), Image.new('L', (6 * S, 64 * S), 255))


def render(shot, out, back=None):
    W, H = 1920, 1080
    img = ImageOps.fit(Image.open(back).convert('RGBA'), (W, H)) if back else Image.new('RGBA', (W, H), (70, 84, 98, 255))
    files = {}
    rgba = lambda c: tuple(int(c[i:i + 2], 16) for i in (0, 2, 4, 6))
    for line in open(shot, encoding='utf8'):
        p = line.rstrip('\n').split('\t')
        if p[0] == 'N':
            files[p[1]] = p[2]
            continue
        layer = Image.new('RGBA', img.size)
        if p[0] == 'R':
            x, y, w, h = (float(v) for v in p[1:5])
            layer.paste(rgba(p[5]), (round(x * W), round(y * H), round((x + w) * W), round((y + h) * H)))
        elif p[0] == 'I':
            x, y, w, h, a = (float(v) for v in p[2:7])
            pic = Image.open(files['i' + p[1]]).convert('RGBA').resize((max(1, round(w * W)), max(1, round(h * H))), Image.BILINEAR)
            pic.putalpha(pic.getchannel('A').point(lambda v: round(v * a)))
            layer.paste(pic, (round(x * W), round(y * H)))
        elif p[0] == 'T':  # x, y, size, align, color, font, text
            px = float(p[3]) * H
            own = files.get('f' + p[6])
            text = p[7] if len(p) > 7 else ''
            font = ImageFont.truetype(own or ('seguisym.ttf' if '\u2605' in text or '\u25cf' in text else 'seguisb.ttf'), round(px))
            d = ImageDraw.Draw(layer)
            d.text((float(p[1]) * W - d.textlength(text, font=font) * int(p[4]) / 2, float(p[2]) * H), text, font=font, fill=rgba(p[5]))
        img = Image.alpha_composite(img, layer)
    img.convert('RGB').save(out)


if __name__ == '__main__':
    render(*sys.argv[2:]) if sys.argv[1:2] == ['render'] else make()
