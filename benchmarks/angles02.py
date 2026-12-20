"""Run from repo root. Write the angle sweep and figure under build/."""
from pathlib import Path
import numpy as np
from reconstruction import score

out = Path("build")
out.mkdir(exist_ok=True)
y, x = np.indices((72, 96))
angles = range(0, 91, 5)
rows = []
for deg in angles:
    theta = np.deg2rad(deg)
    u = x*np.cos(theta) + y*np.sin(theta)
    errors = []
    for phase in (.125, .625, 1.125, 1.625):
        ink = np.exp(-((u+phase) % 9-4.5)**2/1.2)
        ref = np.array([.84,.89,.92])-ink[...,None]*[.74,.57,.39]
        pair = []
        for limited in (False,True):
            img = score(ref, experiment=True, clean=True, lines=True, refine=True, limit=limited)[1]
            pair.append(np.mean((np.round(img*255)-ref*255)**2))
        errors.append(pair)
    a,b = np.sqrt(np.mean(errors, axis=0))
    rows.append((deg,a,b,100*(a-b)/a))
np.savetxt(out/'angles02.csv', rows, delimiter=',', header='degrees,rmse01,rmse02,reduction_pct',
           comments='',fmt=['%d','%.6f','%.6f','%.6f'])
values = np.array(rows)[:,3]
print('wins',sum(values>0),'min/max',min(values),max(values),'mean',values.mean())
scale = 105/max(abs(values))
svg = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 960 410" font-family="sans-serif" fill="#172942">',
       '<rect width="960" height="410" rx="15" fill="#f4f7fa"/>']
def label(x,y,size,title,align="start"):
    svg.append(f'<text x="{x}" y="{y}" font-size="{size}" text-anchor="{align}">{title}</text>')
label(32,41,24,"细线方向对重建误差的影响")
label(926,40,16,"LumaWeave   /   0.1 → 0.2","end")
label(32,73,16,"8 位 RGB 均方根误差降幅（%）     绿色为改善，红色为回退，零值为持平")
svg.append('<path d="M30 218H930" stroke="#8291a1"/>')
for deg,_,_,pct in rows:
    x = 57+deg*9.4
    h = abs(pct)*scale
    top = 218-max(pct,0)*scale
    color = "#00786c" if pct>0 else "#c44837"
    svg.append(f'<rect x="{x-14}" y="{top:.2f}" width="28" height="{h:.2f}" rx="2" fill="{color}"/>')
    label(x,round(top-8 if pct>0 else 238+h),13,f"{pct:+.2f}","middle")
    label(x,365,14,f"{deg}°","middle")
label(32,395,15,"合成彩色平行线   /   横轴为法线方向   /   每个方向 4 个采样相位   /   1.5 倍放大")
(out/'angles02.svg').write_text(chr(10).join(svg+['</svg>']),encoding='utf8')

# Additional rotating stripe sequence with different pitch, color and phases.
sequence = []
for frame in range(48):
    a = np.deg2rad(1.75 + frame*1.9)
    d = (x-48)*np.cos(a)+(y-36)*np.sin(a)+frame*.38
    ink = np.exp(-((d%11.5)-5.75)**2/1.85)
    ref = np.array([.92,.77,.68])-ink[...,None]*[.54,.48,.32]
    pair = []
    for limited in (False,True):
        img = score(ref,experiment=True,clean=True,lines=True,refine=True,limit=limited)[1]
        pair.append(np.sqrt(np.mean((np.round(img*255)-ref*255)**2)))
    sequence.append(pair)
np.savetxt(out/'rotation.csv',sequence,delimiter=',',header='rmse01,rmse02',comments='',fmt='%.6f')
print('rotation mean frame RMSE',np.mean(sequence,axis=0))
