import socket,ssl,struct,json,subprocess,time,threading,collections,sys
from cryptography.hazmat.primitives.ciphers import Cipher,algorithms,modes
D=sys.argv[1]
subprocess.run(['openssl','req','-x509','-newkey','rsa:2048','-nodes','-keyout',D+'/k.pem','-out',D+'/c.pem','-days','2','-subj','/CN=tv'],capture_output=True)
def vi(n):
    o=b''
    while n>127:o+=bytes([n&127|128]);n>>=7
    return o+bytes([n])
def enc(s,d,ns,j):
    b=b'\x08\x00'
    for i,v in((2,s),(3,d),(4,ns)):b+=bytes([i<<3|2])+vi(len(v))+v.encode()
    p=json.dumps(j).encode();b+=b'\x28\x00\x32'+vi(len(p))+p
    return struct.pack('>I',len(b))+b
def dec(b):
    i=0;r={}
    def rv():
        nonlocal i
        n=s=0
        while 1:
            c=b[i];i+=1;n|=(c&127)<<s;s+=7
            if c<128:return n
    while i<len(b):
        t=rv()
        if t&7==0:r[t>>3]=rv()
        else:
            l=rv();r[t>>3]=b[i:i+l].decode();i+=l
    return r
u=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);u.bind(('127.0.0.1',0));u.settimeout(.5)
S={};pk=collections.defaultdict(dict);meta={};rt=collections.defaultdict(list);fim=False
def udp():
    while not fim:
        try:d,_=u.recvfrom(3000)
        except TimeoutError:continue
        if 200<=d[1]<=207:continue
        pt=d[1]&127;ts=struct.unpack('>I',d[4:8])[0];fid=d[13];p,m=struct.unpack('>HH',d[14:18]);
        k=(pt,ts)
        if k not in meta:rt[pt].append((time.time(),ts));meta[k]=(fid,m,d[12]>>7)
        pk[k][p]=d[19:]
threading.Thread(target=udp).start()
l=socket.create_server(('127.0.0.1',8009));l.settimeout(20)
c=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);c.load_cert_chain(D+'/c.pem',D+'/k.pem')
s=c.wrap_socket(l.accept()[0],server_side=True);f=s.makefile('rb')
R='urn:x-cast:com.google.cast.receiver';W='urn:x-cast:com.google.cast.webrtc'
try:
  while 1:
    h=f.read(4)
    if len(h)<4:break
    m=dec(f.read(struct.unpack('>I',h)[0]));j=json.loads(m[6])
    if j['type']=='LAUNCH':
        s.sendall(enc('receiver-0',m[2],R,{'type':'LAUNCH_STATUS','status':'USER_PENDING_AUTHORIZATION'}));time.sleep(1)
        s.sendall(enc('receiver-0',m[2],R,{'type':'RECEIVER_STATUS','status':{'applications':[{'appId':'0F5096E8','sessionId':'x','transportId':'x'}]}}))
    if j['type']=='OFFER':
        S['o']=j['offer']['supportedStreams'];print(json.dumps([{k:v for k,v in x.items() if 'aes' not in k} for x in S['o']]))
        s.sendall(enc('x',m[2],W,{'type':'ANSWER','result':'ok','seqNum':j['seqNum'],'answer':{'udpPort':u.getsockname()[1],'sendIndexes':[x['index'] for x in S['o']],'ssrcs':[x['ssrc']+1 for x in S['o']]}}))
except (OSError,ssl.SSLError) as e:print(e)
fim=True;time.sleep(.6)
for x in S['o']:
    pt=x['rtpPayloadType'];v=rt[pt];print(x['codecName'],'quadros',len(v))
    if len(v)<1:continue
    dt=v[-1][0]-v[0][0];r=int(x['timeBase'][2:]);ts=[a[1] for a in v]
    print('  tempo real %.2fs, tempo RTP %.2fs, crescente %s, maior salto %.0f ms'%(dt,(ts[-1]-ts[0])/r,all(a<b for a,b in zip(ts,ts[1:])),max([b-a for a,b in zip(ts,ts[1:])] or [0])*1000/r))
    out=b''
    for n,t in enumerate(ts):
        q=pk[(pt,t)];fr=b''.join(q[i] for i in sorted(q))
        iv=bytearray(bytes.fromhex(x['aesIvMask']));
        for i,b in enumerate(struct.pack('>I',n)):iv[8+i]^=b
        e=Cipher(algorithms.AES(bytes.fromhex(x['aesKey'])),modes.CTR(bytes(iv))).decryptor();out+=e.update(fr) 
        if n<3 and x['codecName']=='opus':print('  opus',len(fr))
    if x['codecName']=='h264':open(D+'/v.h264','wb').write(out)
