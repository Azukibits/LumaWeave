"""Compare complete GPU shading paths against the native shader."""
from pathlib import Path
import sys
import json
import subprocess
import numpy as np

build = Path(sys.argv[1]).resolve()

def render(mode, w, h):
    output = build / 'scene.raw'
    data = subprocess.check_output([build/'lw_bench.exe', build/f'scene{mode}.dxil',
                                    str(w), str(h), '--scene', output])
    batch, cpu, *times = map(float, data.split())
    image = np.fromfile(output, '<f4').reshape(h,w)
    assert len(times)==100 and min(times)>0 and 0<=image.min()<image.max()<=1
    return image, dict(mode=mode, gpu_ms=times, batch_ms=batch, cpu_ms=cpu)

def expand(a):
    pos = np.arange(a.shape[1]*2)*.5-.25
    i = np.floor(pos).astype(int)
    return a[:,i.clip(0)]*(1-pos+i)+a[:,(i+1).clip(max=a.shape[1]-1)]*(pos-i)

# Non-aligned dimensions exercise the final partial tile and border clamping.
low,_ = render(0,162,94)
tiled,_ = render(1,324,188)
np.testing.assert_allclose(tiled,expand(expand(low).T).T,atol=2e-5)

native,_ = render(0,324,188)
adaptive,_ = render(2,324,188)
y,x = np.indices(native.shape)
i,j = (y-1)//2,(x-1)//2
samples = [low[(i+dy).clip(0,93),(j+dx).clip(0,161)] for dy in (0,1) for dx in (0,1)]
mask = np.ptp(samples, axis=0) > .12
assert mask.any() and not mask.all()
np.testing.assert_allclose(adaptive,np.where(mask,native,tiled),atol=2e-5)

rows = []
for run, order in enumerate(((0,1,2),(1,2,0),(2,0,1))):
    for mode in order:
        img,row = render(mode,3840,2160)
        if not run and not mode:
            ref = img
        if mode:
            err = img-ref
            row['psnr'] = float(-10*np.log10(np.mean(err**2)))
            row['mae'] = float(np.abs(err).mean())
        else:
            np.testing.assert_array_equal(img,ref)
        row['run'] = run
        rows.append(row)
        print(run,mode,np.median(row['gpu_ms']),row.get('psnr'),row.get('mae'))
Path(sys.argv[2]).write_text(json.dumps(rows,indent=1))
