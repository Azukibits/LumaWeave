"""Check both packed BGRA shaders against an independent vectorized reference."""
import ctypes
import os
import sys
import numpy as np

os.chdir(sys.argv[1])
run = ctypes.CDLL(os.path.abspath('lw_gpu.dll')).reconstruct
run.argtypes = [ctypes.c_uint,ctypes.c_uint,ctypes.c_void_p,ctypes.c_void_p,ctypes.c_int]
for h,w in [(2,2),(186,322),(720,1280)]:
    low = np.random.default_rng(42).integers(0,256,(h//2,w//2,4),dtype=np.uint8)
    dst = np.empty((h,w,4),dtype=np.uint8)
    y,x = np.ogrid[:h,:w]
    u,v = x*.5-.25,y*.5-.25
    i,j = np.floor(u).astype(int),np.floor(v).astype(int)
    a,b,c,d = [low[(j+dy).clip(0,h//2-1),(i+dx).clip(0,w//2-1),:3].astype(float)
               for dy in range(2) for dx in range(2)]
    weights = np.array([.0722,.7152,.2126])/255
    gx = (abs(a-b)+abs(c-d))@weights
    gy = (abs(a-c)+abs(b-d))@weights
    for mode in (0,1):
        assert run(w,h,low.ctypes.data,dst.ctypes.data,mode)==0
        k = mode*.5*np.clip(2*abs(gx-gy)-.1,0,1)
        s,t = [(f+k*(np.round(f)-f))[...,None] for f in (u-i,v-j)]
        ref = ((1-s)*a+s*b)*(1-t)+((1-s)*c+s*d)*t
        assert np.max(abs(dst[:,:,:3]-ref))<=.501 and np.all(dst[:,:,3]==255)
        print(w,h,mode,'OK')
