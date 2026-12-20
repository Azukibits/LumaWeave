"""CPU reference for 1.5x; synthetic charts never include user images."""
from pathlib import Path
import sys,json
import numpy as np
from reconstruction import score

def measure(frames,step):
    prev=None
    rows=[]; errors=[]
    for frame in frames:
        base,spatial,motion=score(frame,previous=prev,experiment=True)
        prev=np.rint(255*motion)/255
        err=np.array([base,spatial,motion])-frame
        errors.append(err)
        rows.append((-10*np.log10(np.mean(err**2,axis=(1,2,3)))).tolist())
    # The upper strip contains no occluder. Exclude the contrast inversion at frame 12.
    pairs=[t for t in range(1,len(rows)) if t!=12]
    delta=[np.abs(errors[t][:,:24,8:-4]-errors[t-1][:,:24,8-step:-4-step]).mean(axis=(1,2,3)) for t in pairs]
    return dict(psnr_by_frame=rows,psnr=np.mean(rows,axis=0).tolist(),
                change=np.mean(delta,axis=0).tolist(),cut=rows[12])

def sequence(step):
    y,x=np.indices((108,192))
    for i in range(24):
        u=x-i*step
        v=.45+.16*np.cos(.32*u+.4*y)+.18*np.sin(.98*u-.5*y)
        v=np.where((u%31)<2,.97,v)
        v=np.where((abs(x-8*i)<14)&(y>25)&(y<92),.12,v)
        if i>=12:v=1-v
        yield np.repeat(v[...,None],3,axis=-1)

def chart(data):
    colors=['#60768e','#007c78','#ac4e18']
    svg=['<svg xmlns="http://www.w3.org/2000/svg" width="960" height="490" viewBox="0 0 960 490">',
         '<rect width="960" height="490" fill="#f5f8fb"/><g font-family="Segoe UI, sans-serif" fill="#182e43">']
    def label(x,y,text,size=15,color='#182e43'):
        svg.append(f'<text x="{x}" y="{y}" font-size="{size}" fill="{color}">{text}</text>')
    label(32,42,'LumaWeave  /  1.5× reconstruction',26)
    label(32,71,'Synthetic motion  ·  24 frames per speed  ·  128 × 72 to 192 × 108  ·  CPU reference')
    for i,name in enumerate(['adaptive','spatial','temporal']):
        label(32+i*185,107,name,17,colors[i])
    for col,(key,name) in enumerate([('psnr','Mean PSNR (dB)   ↑'),('change','Aligned residual change   ↓')]):
        x=32+col*462
        label(x,150,name,19)
        limit=max(max(r[key]) for r in data.values())*1.04
        for j,(speed,row) in enumerate(data.items()):
            y=181+92*j
            label(x,y,f'{speed} px / frame',14)
            for k,value in enumerate(row[key]):
                width=value/limit*320
                top=y+9+k*19
                svg.append(f'<rect x="{x}" y="{top}" width="{width:.2f}" height="12" rx="3" fill="{colors[k]}"/>')
                label(x+width+8,top+11,f'{value:.{2 if col==0 else 5}f}',14)
    label(32,471,'Zero-based bars. Motion scores exclude the scene cut and the moving foreground.',14)
    return '\n'.join(svg+['</g></svg>'])

def profile(rows):
    # A common scale keeps the scene cut and the recovery visible.
    lo=np.floor(np.min(rows)*2)/2
    hi=np.ceil(np.max(rows)*2)/2
    def y(v):return 263-184*(v-lo)/(hi-lo)
    svg=['<svg xmlns="http://www.w3.org/2000/svg" width="960" height="330" viewBox="0 0 960 330">',
         '<rect width="960" height="330" fill="#f5f8fb"/><g font-family="Segoe UI, sans-serif" fill="#182e43">',
         '<text x="32" y="36" font-size="22">1 px / frame  ·  PSNR (dB) through a contrast inversion</text>']
    for val in np.linspace(lo,hi,5):
        svg.append(f'<path d="M80 {y(val)} H910" stroke="#cdd8e1"/><text x="28" y="{y(val)+5}">{val:.2f}</text>')
    for i in (0,4,8,12,16,20,23):
        svg.append(f'<text x="{74+i*36}" y="286">{i}</text>')
    svg.append('<path d="M494 68 V265" stroke="#924327" stroke-dasharray="4 3"/><text x="506" y="65">Inversion at frame 12</text>')
    for n,(label,color) in enumerate(zip(['adaptive','spatial','temporal'],['#60768e','#007c78','#ac4e18'])):
        pts=' '.join(f'{80+i*36},{y(row[n]):.2f}' for i,row in enumerate(rows))
        svg.append(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="2.5"/><text x="{80+n*185}" y="316" fill="{color}">{label}</text>')
    return '\n'.join(svg+['</g></svg>'])

if __name__=='__main__':
    if len(sys.argv)>1:
        from PIL import Image
        im=np.asarray(Image.open(sys.argv[1]))[:,:,:3].astype(float)/255
        for x,y in [(561,270),(534,432),(480,744),(60,399)]:
            ref=im[y:y+162,x:x+192]
            print(x,y,[-10*np.log10(np.mean((img-ref)**2)) for img in score(ref,experiment=True)[:2]])
    else:
        data={step:measure(sequence(step),step) for step in [1,2,4]}
        for step,r in data.items():print(step,r['psnr'],r['change'],r['cut'])
        Path('build/motion.json').write_text(json.dumps(data,indent=1))
        Path('build/trace.svg').write_bytes(profile(data[1]['psnr_by_frame']).encode())
        Path('build/motion.svg').write_bytes(chart(data).encode())
