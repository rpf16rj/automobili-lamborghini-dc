import socket,sys,time,struct
def pk(s,c):
    b=c.encode(); s.sendall(b'$'+b+b'#'+b'%02x'%(sum(b)&255))
def rd(s):
    buf=b''
    while True:
        d=s.recv(65536)
        if not d: raise EOFError
        buf+=d
        i=buf.find(b'$'); j=buf.find(b'#',i)
        if i>=0 and j>=0 and len(buf)>=j+3:
            s.sendall(b'+'); return buf[i+1:j]
s=socket.create_connection(('127.0.0.1',int(sys.argv[1])),10); s.settimeout(10)
s.sendall(b'\x03')
time.sleep(.3)
try: print(rd(s)[:60])
except Exception as e: print('sem stop',e)
def mem(a,n):
    o=b''
    while n:
        k=min(n,1024); pk(s,f'm{a:x},{k:x}'); r=rd(s)
        if len(r)!=2*k: print('resp',a,r[:40]); r=rd(s)
        o+=bytes.fromhex(r.decode()); a+=k; n-=k
    return o
base=int(sys.argv[2],16)
if len(sys.argv)>5: base=struct.unpack('<I',mem(base,4))[0]; print('base',hex(base))
d=mem(base,int(sys.argv[3],16)); open(sys.argv[4],'wb').write(d); print(len(d))
