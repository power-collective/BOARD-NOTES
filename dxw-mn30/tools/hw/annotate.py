import json, numpy as np
from PIL import Image, ImageDraw, ImageFont
N=['PB8','PB6','PB5','PB4','PB3','PA15','PA11','PA9','PA8']
T={ # cathode row -> list over anode columns N
'PB8':[None,'17a.0','17a.1','17a.2','17a.3','17a.4','17a.5','17a.6',None],
'PB6':['17b.0',None,'17b.1','17b.2','17b.3','17b.4','17c','17c','17c'],
'PB5':['182.0','182.1',None,'182.2','182.3','182.4','184','184',None],
'PB4':['17d.0','17d.1','17d.2',None,'17d.3','17d.4','17f','17f',None],
'PB3':['183.0','183.1','183.2','183.3',None,'183.4','17e.0','17e.1',None],
'PA15':['17e.2','17e.3','17e.4','178.0','178.1',None,'178.2','178.3','178.4'],
'PA11':['177.0','177.1','177.2','177.3','177.4','179',None,'179','179'],
'PA9':['185','185','185','185','186=0','186=1','186=2',None,'186=3'],
'PA8':['180','180','180','180','181=0','181=1','181=2','181=3',None]}
GRP={'17a':'ch1','17b':'ch1','17c':'ch1','17d':'ch2','17e':'ch2','17f':'ch2','182':'ch3','183':'ch3','184':'ch3',
     '177':'bat','178':'bat','179':'bat','180':'selA','181':'selA','185':'selB','186':'selB'}
COL={'ch1':(255,80,80),'ch2':(80,255,80),'ch3':(90,160,255),'bat':(255,220,0),'selA':(255,120,255),'selB':(0,255,255)}
res={(r['hi'],r['lo']):r['blobs'] for r in json.load(open('cps_res.json'))}
strong={'PB5':(1269,477),'PB4':(1231,742),'PA11':(1100,553),'PA9':(919,606),'PA8':(903,718),'PB6':(1334,580),'PB3':(1212,514),'PA15':(1224,826)}
pts=[]
for lo in N:
    for j,hi in enumerate(N):
        lab=T[lo][j]
        if lab is None: continue
        if hi=='PB8': x,y=strong[lo]; src='strong'
        else:
            b=res[(hi,lo)]
            if not b: print('MISSING',hi,lo); continue
            x,y=b[0]['x'],b[0]['y']; src='weak'
        pts.append(dict(anode=hi,cathode=lo,ram=lab,group=GRP[lab[:3]],x=x,y=y,src=src))
json.dump(pts,open('led_map.json','w'),indent=0)
print(len(pts),'LEDs placed')
# near-duplicate check
for i,a in enumerate(pts):
    for b in pts[i+1:]:
        if abs(a['x']-b['x'])<12 and abs(a['y']-b['y'])<12: print('CLOSE',a['anode'],a['cathode'],a['ram'],'|',b['anode'],b['cathode'],b['ram'],(a['x'],a['y']),(b['x'],b['y']))
im=Image.open('cps/dark_PB6.jpg').crop((560,400,1600,960)).resize((2080,1120))
im=Image.fromarray((np.asarray(im)*0.55).astype(np.uint8)); dr=ImageDraw.Draw(im)
try: f=ImageFont.truetype('/System/Library/Fonts/Supplemental/Arial Bold.ttf',17)
except Exception: f=ImageFont.load_default()
for p in pts:
    X,Y=(p['x']-560)*2,(p['y']-400)*2; c=COL[p['group']]
    dr.ellipse([X-6,Y-6,X+6,Y+6],outline=c,width=3)
    dr.text((X+8,Y-9),p['ram'],fill=c,font=f)
y=10
for g,c in COL.items():
    dr.text((10,y),{'ch1':'ch1 / coil A (PA6)','ch2':'ch2 / coil B (PA3)','ch3':'ch3 / coil C (PA1)','bat':'battery','selA':'selector A (7F4)','selB':'selector B (7F5)'}[g],fill=c,font=f); y+=22
im.save('led_map.png')
