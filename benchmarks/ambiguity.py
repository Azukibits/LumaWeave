"""Compare feedback paths using identical synthetic inputs, in 8-bit units."""
import numpy as np
from reconstruction import score

y,x=np.indices((48,72))
print("scene,path,rmse,temporal_error,reveal_rmse")
for scene,speed in (("flat",0),("rail",1),("rail_fast",2),("reveal",0)):
    for path,margin in (("single",0),("history",0),("gap",.025)):
        prev=None
        errors=[]
        for t in range(18):
            u=x-speed*t
            base=.45+.13*np.cos(1.1*u+.32*y)
            if scene=="flat": base=np.full(x.shape,.45)
            if scene=="reveal": base=np.where(x>=8+3*t,.51,base)
            ref=np.repeat(base[...,None],3,axis=2)
            src=ref
            if scene=="flat":
                src=ref+np.random.default_rng(t).normal(0,.015,ref.shape)
            img=score(src,experiment=True,clean=True,lines=True,refine=True,
                      limit=True,previous=prev,margin=margin)[2]
            img=np.round(img*255)/255
            errors.append((img-ref)*255)
            if path!="single": prev=img
        e=np.array(errors)
        def rms(a): return np.sqrt(np.mean(a*a))
        delta=e[1:]-np.roll(e[:-1],speed,axis=2)
        reveal="NA"
        if scene=="reveal":
            reveal="%.5f"%rms(np.stack([e[t,:,5+3*t:8+3*t] for t in range(1,len(e))]))
        print(f"{scene},{path},{rms(e):.5f},{rms(delta[:,:,4:-4]):.5f},{reveal}")
