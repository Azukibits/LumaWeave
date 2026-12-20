"""Compare one-frame history policies against an analytic moving scene."""
import json
import subprocess
import sys
from pathlib import Path
import numpy as np

build = Path(sys.argv[1]).resolve()
y, x = np.indices((180, 320))
hud = (abs(x-160)<2) | (abs(y-90)<2)
rows = []
for t in range(16):
    u = x - 1.5*t
    bg = .42 + .18*np.sin(.4*u+.15*y) + .15*((u%17)<7)
    if t >= 8:
        bg = .22 + .55*((u//11+y//9)%2)
    box = (abs(x-55-11*t)<28) & (abs(y-70)<36)
    ref = np.where(hud, 1., np.where(box, .04, bg))
    ref.reshape(90,2,160,2).mean((1,3)).astype('<f4').tofile(build/'scene.raw')
    subprocess.check_output([build/'lw_bench.exe',build/'up1.dxil','320','180',
                             build/'scene.raw',build/'recon.raw'])
    cur = np.fromfile(build/'recon.raw','<f4').reshape(ref.shape)
    if t:
        # Deliberately corrupt the background vector on frames 5 and 12.
        pos = x - np.where(hud,0,np.where(box,11,6 if t in (5,12) else 1.5))
        i = np.floor(pos).astype(int).clip(0,318)
        hist = prev[y,i] + (pos-i)*(prev[y,i+1]-prev[y,i])
        valid = pos>=0
        mix = np.where(valid,(cur+hist)/2,cur)
        accept = valid & (abs(hist-cur)<.12) & (t!=8)
        gated = np.where(accept,mix,cur)
        if t==8:
            np.testing.assert_array_equal(gated,cur)
        reveal = old_box & ~box & ~hud
        for name,out in [('single',cur),('mix',mix),('gate',gated)]:
            err = abs(ref-out)
            rows.append(dict(frame=t,method=name,psnr=float(-10*np.log10(np.mean(err**2))),
                             reveal=float(err[reveal].mean()),hud=float(err[hud].mean())))
    prev,old_box = cur,box

Path(sys.argv[2]).write_text(json.dumps(rows,indent=2))
for name in ('single','mix','gate'):
    subset = [r for r in rows if r['method']==name]
    print(name, *(round(np.mean([r[k] for r in subset]),6) for k in ('psnr','reveal','hud')),
          'cut',subset[7]['psnr'])
