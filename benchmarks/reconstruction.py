"""Compare 1.5x interpolation with one reference at a time. No image data saved."""
import sys
import numpy as np

def weights(t):
    return (-t*(1-t)**2/2, 1-2.5*t*t+1.5*t**3, t*(.5+2*t-1.5*t*t), -.5*t*t*(1-t))

def score(ref, contour=False, previous=None, experiment=False, clean=False, noise=0, lines=False, refine=False, limit=False, margin=0):
    # 3 high-resolution pixels span two low-resolution cells.
    def area(x):
        return np.stack([(2*x[:,::3]+x[:,1::3])/3,(x[:,1::3]+2*x[:,2::3])/3],2).reshape(len(x),-1,3)
    low=area(area(ref).transpose(1,0,2)).transpose(1,0,2)
    if noise:
        low+=np.random.default_rng(14).normal(0,noise,low.shape[:2]+(1,))
    h,w=ref.shape[:2]
    y,x=np.ogrid[:h,:w]
    u,v=(x+.5)/1.5-.5,(y+.5)/1.5-.5
    i,j=np.floor(u).astype(int),np.floor(v).astype(int)
    f,g=(u-i)[...,None],(v-j)[...,None]
    def at(dx,dy):
        return low[(j+dy).clip(0,len(low)-1),(i+dx).clip(0,low.shape[1]-1)]
    a,b,c,d=[at(x,y) for y in range(2) for x in range(2)]
    luma=np.array([.2126,.7152,.0722])
    contrast=(abs(a-b)+abs(c-d)-abs(a-c)-abs(b-d))@luma
    k=.5*np.clip(2*abs(contrast)-.1,0,1)[...,None]
    s,t=[q+k*(np.round(q)-q) for q in (f,g)]
    old=(a*(1-s)+b*s)*(1-t)+(c*(1-s)+d*s)*t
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
    mixed=new+.65*edge*(tri-new)
    sharp=np.clip((.774-.405*edge)*(1-.67*broad*broad)*((mixed-blur)@luma)[...,None],-.052,.052)
    final=np.clip(mixed+sharp,np.minimum.reduce([a,b,c,d]),np.maximum.reduce([a,b,c,d]))
    if experiment:
        lo=np.minimum.reduce([a,b,c,d])
        hi=np.maximum.reduce([a,b,c,d])
        # Preserve more of the cubic estimate in textured regions.
        structure=np.clip(abs((a-b-c+d)@luma)*3,0,1)[...,None]
        spatial=np.clip(mixed+np.clip((.9-.40*edge)*(1-.38*broad*broad)*((mixed-blur)@luma)[...,None],-.065,.065),lo,hi)
        spatial=spatial+structure*.35*(enhanced-spatial)
        if clean:
            patch=[at(i,j)[...,1] for i in range(-1,3) for j in range(-1,3)]
            spread=(np.maximum.reduce(patch)-np.minimum.reduce(patch))[...,None]
            gain=(.9-.40*edge)*(1-.38*broad*broad)
            gain-=1.15*np.clip(2-20*spread,0,1)*np.clip(10*structure-6*broad,0,1)
            gain-=.3*np.clip(20*spread-3,0,1)*np.clip(2-6*broad,0,1)*np.clip(6*structure-2*broad,0,1)
            gain+=.38*np.clip(12*structure-1.6,0,1)*np.clip(2-6*broad,0,1)*np.clip(20*spread-2,0,1)*np.clip(4-20*spread,0,1)
            if lines:
                mask=np.clip(5*spread-1.2,0,1)*np.clip(4*broad-1,0,1)
                gain+=mask*(.24-.56*np.clip(3*np.minimum(abs((a+c-b-d)@luma),abs((a+b-c-d)@luma))[...,None],0,1))
                if refine: gain+=mask*(.10-.22*np.clip(7*np.minimum(abs((a+c-b-d)@luma),abs((a+b-c-d)@luma))[...,None]-.35,0,1))*np.clip(2-4*structure,0,1)
                if limit: gain-=.65*mask*np.clip(6-10*spread,0,1)*np.maximum(gain-.52,0)*np.clip(18*abs((mixed-blur)@luma)[...,None]-.45,0,1)
            spatial=np.clip(mixed+np.clip(gain*((mixed-blur)@luma)[...,None],-.065,.065),lo,hi)
            spatial+=structure*.35*(enhanced-spatial)
        result=spatial
        if previous is not None:
            pad=np.pad(previous,((1,1),(1,1),(0,0)),mode="edge")
            best=previous
            cost=np.max(abs(spatial-previous),axis=-1,keepdims=True)
            if margin: second=np.full_like(cost,np.inf)
            for xx,yy in ((0,1),(2,1),(1,0),(1,2)):
                match=pad[yy:yy+h,xx:xx+w]
                err=np.max(abs(spatial-match),axis=-1,keepdims=True)+.003
                if margin: second=np.minimum(second,np.maximum(cost,err))
                best=np.where(err<cost,match,best)
                cost=np.minimum(err,cost)
            gate=np.clip(1-cost/.14,0,1)
            if margin: gate*=np.clip((second-cost)/margin,0,1)
            result=np.clip(spatial+.45*gate*(best-spatial),lo,hi)
        return final,spatial,result
    if contour:
        def jitter(img):
            centers=np.sum(1-img[:,:,0],axis=1)
            return round(float(np.std(centers-np.sum(1-ref[:,:,0],axis=1))),5)
        return [jitter(img) for img in (enhanced,final)]
    return [round(float(-10*np.log10(np.mean((img-ref)**2))),3) for img in (old,new,enhanced,final)]

if __name__=='__main__':
    if len(sys.argv)>1:
        from PIL import Image
        src=np.asarray(Image.open(sys.argv[1]))[:,:,:3]
    else:
        y,x=np.indices((720,960))
        src=np.stack([.5+.4*np.sin(x*.4+y*.7),((x+y//3)%37<18)*.8,.5+.4*np.cos(.5*x)],2)*255
    if len(sys.argv)==1:
        y,x=np.indices((288,432))
        for m in (.25,.5,.75,1):
            ramp=np.repeat(np.clip(x-y*m-60.4,0,1)[...,None],3,2)
            print("slope",m,"contour_error_px",score(ramp,True),"psnr",score(ramp))
    for x,y in [(0,0),(384,240),(192,96)] if len(sys.argv)==1 else [(96,516),(1674,813),(2190,309)]:
        print(x,y,score(src[y:y+432,x:x+576].astype(float)/255))
