import sys,struct
f=open(sys.argv[1],'rb'); m=f.read(12); ver=m[3]; hs,ds=struct.unpack('<ii',m[4:12]); f.seek(0); b=f.read(hs); p=12; out=[]
def rd(path):
    global p
    n=b[p]; p+=1; name=b[p:p+n].decode('utf8','replace'); p+=n; fl=b[p]; p+=1
    if fl&1:
        c,=struct.unpack_from('<i',b,p); p+=4
        for _ in range(c): rd(path+name+'/')
    else:
        if fl&2: pos,=struct.unpack_from('<d',b,p); p+=8
        else: pos,=struct.unpack_from('<i',b,p); p+=4
        sz,=struct.unpack_from('<i',b,p); p+=8; out.append((path+name,int(pos)+hs,sz))
rd('')
if len(sys.argv)==2:
    print(len(out),'files')
    for n,o,s in out:
        if n.count('/')<=1 or any(k in n.lower() for k in('cdb','data.','.img')): print(n,s)
else:
    for n,o,s in out:
        if n.strip('/')==sys.argv[2]: f.seek(o); open(sys.argv[3],'wb').write(f.read(s)); print('wrote',n,s)
