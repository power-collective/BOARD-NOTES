import json, numpy as np, sys
from PIL import Image
from scipy import ndimage
D='cps'; N=['PB8','PB6','PB5','PB4','PB3','PA15','PA11','PA9','PA8']
X0,Y0,X1,Y1=480,400,1600,1000
ld=lambda f: np.asarray(Image.open(f).crop((X0,Y0,X1,Y1)),dtype=np.float32)
res=[]
for hi in N:
    dk=ld('%s/dark_%s.jpg'%(D,hi))
    for lo in N:
        if lo==hi: continue
        d=ld('%s/%s_%s.jpg'%(D,hi,lo))-dk
        g=ndimage.gaussian_filter(np.clip(d,0,None).sum(2),1.5)
        thr=max(45,0.25*g.max()); lab,n=ndimage.label(g>thr); bl=[]
        for i in range(1,n+1):
            m=lab==i
            if m.sum()<5: continue
            y,x=ndimage.center_of_mass(g*m); yy,xx=int(y),int(x)
            c=d[max(0,yy-2):yy+3,max(0,xx-2):xx+3].reshape(-1,3).mean(0)
            bl.append(dict(x=int(x)+X0,y=int(y)+Y0,peak=round(float(g[m].max())),rgb=[int(v) for v in c]))
        bl.sort(key=lambda b:-b['peak'])
        res.append(dict(hi=hi,lo=lo,blobs=bl))
        print('%-4s->%-4s '%(hi,lo)+'  '.join('(%d,%d) %d rgb%s'%(b['x'],b['y'],b['peak'],tuple(b['rgb'])) for b in bl[:4]))
json.dump(res,open(D+'_res.json','w'))
