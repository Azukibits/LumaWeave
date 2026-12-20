"""Eight half-pixel phases. Exclude atlas seams and side borders."""
import json
import subprocess
import sys
from pathlib import Path
import numpy as np

build = Path(sys.argv[1]).resolve()
rows = []
for mode in range(4):
    path = build/'wire.raw'
    values = subprocess.check_output([build/'lw_bench.exe',build/f'motion{mode}.dxil',
                                      '640','2880','--scene',path])
    img = np.fromfile(path,'<f4').reshape(8,360,640)[:,2:-2,4:-4]
    if mode == 0:
        ref = img
        assert .01 < (ref>.5).mean() < .05
    err = img-ref
    # Two half-pixel steps give exact integer alignment.
    delta = err[2:,:,1:] - err[:-2,:,:-1]
    np.testing.assert_array_equal(ref[2:,:,1:],ref[:-2,:,:-1])
    row = dict(mode=mode,miss=float((img[ref>.5]<.5).mean()),
               mae=float(abs(err).mean()),motion=float(abs(delta).mean()),
               gpu_ms=list(map(float,values.split()[2:])))
    assert len(row['gpu_ms'])==100 and min(row['gpu_ms'])>0
    rows.append(row)
    print(mode,row['miss'],row['mae'],row['motion'],np.median(row['gpu_ms']))
assert rows[2]['miss']>0 and rows[3]['mae']==0
Path(sys.argv[2]).write_text(json.dumps(rows,indent=1))
