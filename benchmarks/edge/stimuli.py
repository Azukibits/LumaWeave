"""Procedural RGB fixtures. No images or capture APIs are required."""

import numpy as np


def still_cases():
    """Interleave 12 groups of 12 images in acquisition order."""
    for i in range(12):
        for kind in range(4):
            yield 83880 + 4*i + kind, kind
        for kind, offset in enumerate((0, 2, 3), 4):
            yield 83928 + 4*i + offset, kind
        for phase in range(4):
            yield 83976 + 4*i + phase, 7 + phase
        yield 84024 + i, 11


def _tile(seed):
    """Analytic curves, highlights and intersecting shapes, sampled at 3:2."""
    y, x = np.indices((36, 60))
    r = np.random.default_rng(seed)
    t = seed % 4
    u = x - 30 - r.uniform(-2, 2) - t*r.uniform(-1.4, 1.4)
    v = y - 18 - r.uniform(-2, 2) - t*r.uniform(-.95, .95)
    slope = r.uniform(-.6, .6)

    def ink(d):
        return np.clip(.5 + d, 0, 1)

    lines = np.zeros_like(u + v)
    for j in range(-4, 5):
        d = u - slope*v - .015*v*v - j*4 + r.uniform(-1, 1) + np.sin(v*.22 + j)
        lines = np.maximum(lines, ink(r.uniform(.24, .91) - abs(d))*r.uniform(.4, 1))
    lid = v + 4 - .027*u*u - slope*u*.3
    iris = np.hypot(u*.85, v-1)
    eye = .87 - .45*ink(6-iris) - .28*ink(3-iris) + .55*ink(1-np.hypot(u+1, v+1))
    eye = .8 + ink(lid)*ink(5-.02*u*u-v)*(eye-.8)
    lashes = ink(.8-abs(lid))*ink(15-abs(u))

    r = np.random.default_rng(seed)
    radius, width, slope = r.uniform(4, 9), r.uniform(1.5, 4), r.uniform(-.5, .5)
    vx, wx = r.uniform(1, 3, 2)
    cx, cy = r.uniform(26, 34), r.uniform(15, 21)
    t -= 1.5
    disk = (x-cx-vx*t)**2 + (y-cy)**2 < radius**2
    bar = abs(x-cx+wx*t-slope*(y-cy)) < width
    bg = .4 + .17*np.sin(.6*(x+t) + r.uniform(0, 6))*np.cos(.4*y)
    red = np.where(bar, .15, np.where(disk, .85, bg))
    rgb = np.stack([red, .86-.75*lines, eye*(1-lashes)+.06*lashes], -1)
    if seed % 2:
        rgb = .02 + .4*rgb

    def area(a):
        left = (2*a[:, ::3]+a[:, 1::3])/3
        right = (a[:, 1::3]+2*a[:, 2::3])/3
        return np.stack([left, right], 2).reshape(len(a), -1)

    low = np.stack([area(area(channel).T).T for channel in rgb.transpose(2, 0, 1)], -1)
    return np.rint(low*255).astype(np.uint8)


def _surface(x, y, r=None):
    rgba = np.full((1472, 2592, 4), 255, np.uint8)
    if r is not None:
        rgba[:, :, :3] = r.integers(0, 256, 3)
    return rgba, rgba[y:y+1440, x:x+2560, :3]


def still(seed, kind):
    r = np.random.default_rng(seed)
    if kind < 4:
        x, y = seed % 31, seed % 17
        rgba, a = _surface(x, y)
        patch = _tile(seed)
        if kind == 0:
            rgba[:, :, :3] = r.integers(0, 256, (1472, 2592, 3), dtype=np.uint8)
        elif kind == 2:
            a[:] = np.tile(patch, (60, 64, 1))
        elif kind == 3:
            u, v = np.meshgrid(np.arange(2560, dtype='f'), np.arange(1440, dtype='f'))
            a[:] = np.where((u+50*np.sin(v/100)) % 70 < 30, 50, 193)[..., None]
        a[:24, :40] = patch
        return x, y, rgba

    if kind == 11:
        x, y = 32*((seed % 4)//2), 32*(seed % 2)
        rgba, a = _surface(x, y, r)
        levels = np.array([0, 3, 4, 24, 25, 26, 126, 127, 128, 129, 130, 251, 252, 255], np.uint8)
        ids = r.integers(len(levels), size=(720, 1280, 3))
        a[:] = levels[ids].repeat(2, 0).repeat(2, 1)
        corner = a[::4, ::2].astype(np.int16)
        jitter = r.choice([-4, -3, 3, 4], corner.shape)
        a[::4, ::2] = np.clip(corner+jitter, 0, 255)
        a[512:768, 512:1280, 1:] = a[512:768, 512:1280, :1]
        return x, y, rgba

    i = (seed//4) % 12
    offsets = [(0, 0), (32, 32), (0, 32), (32, 0)]
    x, y = offsets[i] if i < 4 else r.integers(0, 33, 2)
    rgba, a = _surface(x, y, r)
    v, u = np.ogrid[:1440, :2560]
    dx, dy = r.integers(1, 257, 2)
    if 7 <= kind <= 10:
        phase = kind-7
        dx, dy = dx-dx%2+phase//2, dy-dy%2+phase%2
    u, v = (u+dx).astype('f'), (v+dy).astype('f')
    if kind == 4:
        hue = r.uniform(0, 6.28)
        for j in range(3):
            a[:, :, j] = np.rint(125 + 62*np.sin(u/179+hue+j) + 55*np.cos(v/96-j))
        for _ in range(68):
            left, top = r.integers([0, 0], [2560, 1440])
            color = r.integers(5, 250, 3)
            a[top:top+r.integers(12, 200), left:left+r.integers(32, 450)] = color
        a[((u+v*r.uniform(.13, 1.8)) % r.uniform(23, 57)) < 1.4] = [233, 248, 253]
    elif kind == 5:
        grid = r.integers(0, 2, (720, 1280, 3), dtype=np.int16)
        span = r.permutation([24, 25, 26])
        b = r.integers(0, 180, 3) + grid.repeat(2, 0).repeat(2, 1)*span
        b += r.integers(-1, 2, (1440, 2560, 3), dtype=np.int16)
        a[:] = b
    elif kind == 6:
        w = u + 83*np.cos(v/105) + 12*np.sin(v/11)
        d = np.minimum((w+v*.41) % 87, abs(v-735-370*np.sin(u/290)))
        for j in range(3):
            clean = np.where(d < 5, 189-12*j, 44+9*j+21*np.sin(u/125+v/54))
            a[:, :, j] = np.rint(clean+r.normal(0, 1.8, (1440, 2560))).clip(0, 255)
        a[120:360, 128:836] = a[120:360, 128:836, :1]
    else:
        palette = np.array([r.integers(0, 72, 3), r.integers(172, 256, 3)], np.uint8)
        a[:] = palette[((u.astype('i')//2) ^ (v.astype('i')//2)) & 1]
    return int(x), int(y), rgba


def motion(seed, i):
    """Four successive frames, moving occlusion and a different crop per frame."""
    r = np.random.default_rng(seed)
    x, y = [(0, 0), (32, 0), (0, 32), (32, 32)][i]
    rgba, a = _surface(x, y, r)
    v, u = np.ogrid[:1440, :2560]
    v, u = v.astype('f'), u.astype('f')
    phi = r.uniform(0, 6.28)
    h = u + np.sin(v/73+phi)*57 + i*r.uniform(-2.5, 2.5)
    waves = np.cos(h/4.2-v/17)*np.sin(h/21+v/6)
    for c in range(3):
        a[:, :, c] = np.rint(105+47*np.sin(h/32+v/19+phi+c)+48*waves)
    disk = (u-1260-47*i)**2+(v-750+21*i)**2 < 500**2
    a[disk] = r.integers(41, 228, 3)
    line = (u-970-28*i+v*.41) % r.uniform(10, 42)
    a[(line < 1.8) & (v > 140)] = [230, 220, 20]
    a[(h > 860-90*i) & (h < 1180-90*i) & (v > 220) & (v < 1170)] = [35, 51, 66]
    return x, y, rgba


def bgra(frame):
    x, y, pixels = frame
    pixels[:, :, [0, 2]] = pixels[:, :, [2, 0]]
    return x, y, pixels
