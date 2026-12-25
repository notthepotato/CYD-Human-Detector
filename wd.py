import subprocess,sys,os,time,socket,collections,concurrent.futures as cf
qemu,ours,ctl=map(os.path.abspath,sys.argv[1:4]); N=int(sys.argv[4])
def fp():
    s=socket.socket(); s.bind(('127.0.0.1',0)); p=s.getsockname()[1]; s.close(); return p
def go(a):
    i,fw,wait,pause,ask=a; n='wd%d'%i; d=open(fw,'rb').read(); open(n+'.img','wb').write(d.ljust(4<<20,b'\xff')); p=fp()
    q=subprocess.Popen([qemu,'-nographic','-machine','esp32','-m','4M','-drive','file=%s.img,if=mtd,format=raw'%n,'-serial','tcp:127.0.0.1:%d,server=on,wait=%s'%(p,wait),'-monitor','none'],stdin=-3,stdout=-3,stderr=-3)
    time.sleep(pause); o=b''
    for _ in range(50):
        try: s=socket.create_connection(('127.0.0.1',p)); break
        except OSError: time.sleep(.1)
    s.settimeout(.2); t=time.time(); last=0
    while time.time()-t<14 and b'LoadProhibited' not in o and b'Cache error' not in o and not (b'Ready.' in o):
        if ask and time.time()-last>1.5: s.sendall(b'status\n'); last=time.time()
        try: o+=s.recv(9999)
        except OSError: pass
    q.kill(); q.wait(); os.remove(n+'.img')
    k='watchdog crash' if b'LoadProhibited' in o else 'cache error' if b'Cache error' in o else 'ready' if b'Ready.' in o else 'no Ready'
    return (os.path.basename(fw)[:6],'paused %ss'%pause if wait=='on' else 'not paused','asked' if ask else 'silent'),k
jobs=[]
for r in range(N):
    for fw in (ours,ctl):
        for w,p in (('on',0.5),('on',5),('off',0.5)):
            for ask in (0,1): jobs.append((len(jobs),fw,w,p,ask))
c=collections.Counter()
with cf.ThreadPoolExecutor(3) as e:
    for k,v in e.map(go,jobs): c[k,v]+=1
for k in sorted(c): print('RES',k,c[k],flush=True)
