from pathlib import Path
import csv
"""Compare 1.5x interpolation with one reference at a time. No image data saved."""
import numpy as np

def weights(t):
    return (-t*(1-t)**2/2, 1-2.5*t*t+1.5*t**3, t*(.5+2*t-1.5*t*t), -.5*t*t*(1-t))

def score(ref, mode):
    cut,mix,blend=mode
    # 3 high-resolution pixels span two low-resolution cells.
    def area(x):
        return np.stack([(2*x[:,::3]+x[:,1::3])/3,(x[:,1::3]+2*x[:,2::3])/3],2).reshape(len(x),-1,3)
    low=area(area(ref).transpose(1,0,2)).transpose(1,0,2)
    h,w=ref.shape[:2]
    y,x=np.ogrid[:h,:w]
    u,v=(x+.5)/1.5-.5,(y+.5)/1.5-.5
    i,j=np.floor(u).astype(int),np.floor(v).astype(int)
    f,g=(u-i)[...,None],(v-j)[...,None]
    def at(dx,dy):
        return low[(j+dy).clip(0,len(low)-1),(i+dx).clip(0,low.shape[1]-1)]
    a,b,c,d=[at(x,y) for y in range(2) for x in range(2)]
    luma=np.array([.2126,.7152,.0722])
    new=sum(wy*sum(wx*at(dx,dy) for dx,wx in enumerate(weights(f),-1))
            for dy,wy in enumerate(weights(g),-1))
    new=np.clip(new,np.minimum.reduce([a,b,c,d]),np.maximum.reduce([a,b,c,d]))
    wx=[(1-f)/4,(2-f)/4,(1+f)/4,f/4]
    wy=[(1-g)/4,(2-g)/4,(1+g)/4,g/4]
    blur=sum(yw*sum(xw*at(dx,dy) for dx,xw in enumerate(wx,-1)) for dy,yw in enumerate(wy,-1))
    residual=(new-blur)@luma
    boost=np.clip(.45*residual,-.04,.04)[...,None]
    enhanced=np.clip(new+boost,np.minimum.reduce([a,b,c,d]),np.maximum.reduce([a,b,c,d]))
    # Estimate the tangent from agreement along the two diagonals.
    ad=abs((a-d)@luma)
    bc=abs((b-c)@luma)
    signed=np.clip((bc-ad)/(bc+ad+.04),-1,1)[...,None]
    along=np.where(signed>0,np.minimum(f,g)-f*g,np.maximum(f+g-1,0)-f*g)
    linear=(a*(1-f)+b*f)*(1-g)+(c*(1-f)+d*f)*g
    tri=linear+along*(a-b-c+d)
    edge=(abs(signed)**2)*np.clip((bc+ad)[...,None]*3,0,1)
    broad=np.clip(abs((a+b-c-d)@luma)+abs((a+c-b-d)@luma),0,1)[...,None]
    mixed=new+np.minimum(1,mix*edge)*(tri-new)
    lo=np.minimum.reduce([a,b,c,d])
    hi=np.maximum.reduce([a,b,c,d])
    # Preserve more of the cubic estimate in textured regions.
    structure=np.clip(abs((a-b-c+d)@luma)*3,0,1)[...,None]
    patch=[at(i,j)[...,1] for i in range(-1,3) for j in range(-1,3)]
    spread=(np.maximum.reduce(patch)-np.minimum.reduce(patch))[...,None]
    gain=(.9-.40*edge)*(1-.38*broad*broad)
    gain-=1.15*np.clip(2-20*spread,0,1)*np.clip(10*structure-6*broad,0,1)
    gain-=.3*np.clip(20*spread-3,0,1)*np.clip(2-6*broad,0,1)*np.clip(6*structure-2*broad,0,1)
    gain+=.38*np.clip(12*structure-1.6,0,1)*np.clip(2-6*broad,0,1)*np.clip(20*spread-2,0,1)*np.clip(4-20*spread,0,1)
    mask=np.clip(5*spread-1.2,0,1)*np.clip(4*broad-1,0,1)
    gain+=mask*(.24-.56*np.clip(3*np.minimum(abs((a+c-b-d)@luma),abs((a+b-c-d)@luma))[...,None],0,1))
    gain+=mask*(.10-.22*np.clip(7*np.minimum(abs((a+c-b-d)@luma),abs((a+b-c-d)@luma))[...,None]-.35,0,1))*np.clip(2-4*structure,0,1)
    gain-=.65*mask*np.clip(6-10*spread,0,1)*np.maximum(gain-.52,0)*np.clip(18*abs((mixed-blur)@luma)[...,None]-.45,0,1)
    gain*=1-cut*mask*(1-structure)
    spatial=np.clip(mixed+np.clip(gain*((mixed-blur)@luma)[...,None],-.065,.065),lo,hi)
    spatial+=structure*blend*(enhanced-spatial)
    return spatial




y,x=np.indices((36,60))
def run(seed,mode):
    rng=np.random.default_rng(seed)
    slope=rng.uniform(-.95,.95)
    w=rng.uniform(.5,1.3)
    phase=rng.uniform(-1,1)
    color=rng.uniform(.5,.9,3)
    errors=[[],[],[]]
    for t in range(6):
        v=y-18
        p=(x-27-t+phase-slope*v)/(1+slope*slope)**.5
        q=p+2*np.sin(.17*v+phase)
        for i,z in enumerate([w-abs((q+3)%6-3),np.hypot(x-4-t+phase,v)-23,p]):
            ref=.05+np.clip(z+.5,0,1)[...,None]*color
            errors[i].append(score(ref,mode)-ref)
    e=np.array(errors)
    return np.array([np.sqrt((v[:,:,5:-5,5:-5]**2).mean((1,2,3,4))) for v in (e,e[:,1:]-np.roll(e[:,:-1],1,axis=3))])
if __name__=='__main__':
    modes=[(0,.65,.35),(.25,6,.45)]
    samples=np.array([[run(seed,mode) for mode in modes] for seed in range(13700,13732)])
    boot=np.random.default_rng(5).integers(32,size=(10000,32))
    ratio=lambda a:100*(a[...,1,:,:]/a[...,0,:,:]-1)
    ci=np.quantile(ratio(samples[boot].mean(1)),[.025/6,1-.025/6],axis=0)
    print(ratio(samples.mean(0)),ci)
    with Path(__file__).with_suffix('.csv').open('w',newline='') as out:
        w=csv.writer(out)
        w.writerow(['seed','version','metric','strands','arc','edge'])
        for seed,pair in enumerate(samples,13700):
            for version,metrics in zip(['0.2.0','0.2.1'],pair):
                for metric,row in zip(['spatial','temporal'],metrics):
                    w.writerow([seed,version,metric,*row])
    svg=['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 800 310">',
         '<rect width="800" height="310" rx="16" fill="#101b29"/>',
         '<g font-family="Segoe UI,Microsoft YaHei,sans-serif" fill="#eff7ff" font-size="16">',
         '<text x="32" y="39" font-size="21">动态轮廓 · 误差相对变化</text>',
         '<text x="560" y="39" fill="#8faaca">0.2.1 对比 0.2.0</text>',
         '<text x="32" y="71" fill="#63e0c0">时间误差</text><text x="150" y="71" fill="#ffbf78">单帧误差</text>',
         '<path d="M500 83V263" stroke="#8faaca"/>']
    for i,label in enumerate(['发丝状曲线','圆弧','斜边']):
        y0=103+60*i
        svg.append(f'<text x="32" y="{y0+15}">{label}</text>')
        for j,v in enumerate(ratio(samples.mean(0))[::-1,i]):
            pos=500+40*v
            x0=min(pos,500)
            y1=y0+21*j
            color=['#63e0c0','#ffbf78'][j]
            anchor='end' if v<0 else 'start'
            svg.append(f'<rect x="{x0}" y="{y1-9}" width="{abs(v)*40}" height="12" rx="3" fill="{color}"/>')
            svg.append(f'<text x="{pos+(-7 if v<0 else 7)}" y="{y1+2}" text-anchor="{anchor}">{v:+.2f}%</text>')
    svg.append('<text x="32" y="290" fill="#adc2d7">32 组模拟序列 · 负值表示误差降低</text></g></svg>')
    (Path(__file__).resolve().parents[1]/'docs/contour021.svg').write_text('\n'.join(svg)+'\n',encoding='utf8')
