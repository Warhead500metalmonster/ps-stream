# Turns what ai_train.c learned into src/ai_weights.h: ai_pack.py net.bin ai_weights.h
import struct,sys
C=16;L=6
d=open(sys.argv[1],'rb').read(); n=len(d)//4; f=struct.unpack(f'<{n}f',d[:n*4])
W=L*9*C*C; out=[];scale=[]
for l in range(L):
    i_n=1 if l==0 else C; o_n=4 if l==L-1 else C
    v=[f[((l*9+t)*C+i)*C+o] for t in range(9) for i in range(i_n) for o in range(o_n)]+[f[W+l*C+o] for o in range(o_n)]
    m=max(map(abs,v)); s=m/32767; scale.append(s); out+=[round(x/s) for x in v]
with open(sys.argv[2],'w',newline='\n') as h:
    h.write('// Made by scripts/ai_train.c. See ai.c for how they are used.\n#define AI_LAYERS %d\n#define AI_WIDE %d\n'%(L,C))
    h.write('static const float ai_scale[AI_LAYERS] = { '+', '.join('%.9gf'%s for s in scale)+' };\nstatic const short ai_weights[] = {\n')
    for i in range(0,len(out),24): h.write(','.join(map(str,out[i:i+24]))+',\n')
    h.write('};\n')
print(len(out),scale)
