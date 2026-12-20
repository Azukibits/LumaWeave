import json, sys, subprocess, time, os
from pathlib import Path
import numpy as np

build = Path(sys.argv[1]).resolve()
records = []
previous = {}
history = None
temporal_rows = []
def ssim(a,b):
    def mean(x):
        return x.reshape(len(x)//8,8,-1,8).mean((1,3))
    x,y=mean(a),mean(b)
    return float(np.mean((2*x*y+.0001)*(2*(mean(a*b)-x*y)+.0009)/
        ((x*x+y*y+.0001)*(mean(a*a)+mean(b*b)-x*x-y*y+.0009))))

for t in range(9):
    w,h=(3840,2160) if t==8 else (640,360)
    y,x=np.ogrid[:h,:w]
    x=x-t
    ref=np.where(y<h/2, ((x+0.35*y)%31<14)*.9+.05,
                 .5+.24*np.sin(.7*x)+.25*np.cos(.23*y+.11*x))
    ref[:,w//2:]=np.where(((x[:,w//2:]//5+y//7)%2)==0,.1,.9)
    low=ref.reshape(h//2,2,w//2,2).mean((1,3)).astype('<f4')
    low.tofile(build/'low.raw')
    for mode in [t%2,1-t%2]:
        start=time.perf_counter()
        raw=subprocess.check_output([build/'lw_bench.exe',build/f'up{mode}.dxil',str(w),str(h),
                                     build/'low.raw',build/'out.raw'])
        wall=(time.perf_counter()-start)*1000
        batch,cpu,*gpu=map(float,raw.split())
        out=np.fromfile(build/'out.raw','<f4').reshape(h,w)
        assert len(gpu)==100 and min(gpu)>0 and np.isfinite(out).all()
        if mode==0 and t<8:
            def up(a):
                u=np.arange(a.shape[1]*2)/2-.25
                i=np.floor(u).astype(int)
                return a[:,i.clip(0)]*(1-u+i)+a[:,(i+1).clip(max=a.shape[1]-1)]*(u-i)
            np.testing.assert_allclose(out,up(up(low).T).T,atol=1e-6)
        err=out-ref
        temporal=None
        if 0<t<8:
            temporal=float(np.abs(err[:,1:]-previous[mode][:,:-1]).mean())
        if mode==1 and t<8:
            fused=out.copy()
            if history is not None:
                fused[:,1:]=.5*(out[:,1:]+history[:,:-1])
            history=out
            residual=fused-ref
            if t:
                temporal_rows.append([float(-10*np.log10(np.mean(residual**2))),ssim(ref,fused),
                    float(np.abs(residual[:,1:]-previous[2][:,:-1]).mean()),
                    float(-10*np.log10(np.mean(err**2))),ssim(ref,out),temporal])
            previous[2]=residual
        previous[mode]=err
        records.append(dict(mode=mode,t=t,width=w,height=h,psnr=-10*np.log10(np.mean(err**2)),
            ssim=ssim(ref,out),motion_mae=temporal,batch_ms=batch,cpu_ms=cpu,
            process_wall_ms=wall,cpu_pct=100*cpu/wall/os.cpu_count(),gpu_ms=gpu))
print("fused vs adaptive, frames 1-7", np.mean(temporal_rows,axis=0))
Path(sys.argv[2]).with_suffix('.motion.json').write_text(json.dumps(temporal_rows,indent=1))
Path(sys.argv[2]).write_text(json.dumps(records,indent=1))
for m in range(2):
    seq=[r for r in records if r['mode']==m]
    print(m, *(round(np.mean([r[k] for r in seq[:-1] if r[k]!=None]),6)
               for k in ('psnr','ssim','motion_mae')))
    r=seq[-1]
    g=np.array(r['gpu_ms'])
    print('4K median p99 std batch cpu wall pct',np.median(g),np.percentile(g,99),g.std(),
          r['batch_ms'],r['cpu_ms'],r['process_wall_ms'],r['cpu_pct'])
