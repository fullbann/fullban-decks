import os,sys,struct,subprocess,time,numpy as np
from scipy.io import wavfile
S='/tmp/dsim'; os.makedirs(S,exist_ok=True)
for f in os.listdir(S):
    if os.path.isfile(S+'/'+f) or not os.path.isdir(S+'/'+f): os.remove(S+'/'+f)
for f in ('/run/fullban-decks/addin.log','/run/fullban-decks/split/ready'):
    if os.path.exists(f): os.remove(f)
T='/media/MPC SSD/Fullban/Decks'; os.makedirs(T+'/Stems',exist_ok=True); os.makedirs('/media/MPC SSD/My Samples',exist_ok=True)
sr=44100; n=sr*60; t=np.arange(n)/sr; b=60/130
dr=.5*np.sin(2*np.pi*55*(t%b))*np.exp(-9*(t%b)); ba=.15*np.sin(2*np.pi*82*t); ot=.08*np.sin(2*np.pi*660*t); vo=.1*np.sin(2*np.pi*1500*t)*(np.sin(2*np.pi*.5*t)>0)
w=lambda f,x:wavfile.write(f,sr,(np.stack([x,x],1)*32000).astype('<i2'))
w(T+'/Test Song.wav',dr+ba+ot+vo); w(T+'/Other Song.wav',dr+ba)
for k,x in dict(Drums=dr,Bass=ba,Other=ot,Vocals=vo).items(): w(f'{T}/Stems/Test Song - {k}.wav',x)
os.makedirs(S+'/bl',exist_ok=True); open(S+'/bl/brightness','w').write('200'); open(S+'/bl/bl_power','w').write('0'); os.mkfifo(S+'/touch'); os.mkfifo(S+'/midi')
H=os.getcwd(); mpc=subprocess.Popen([H+'/host/MPC'],env=dict(os.environ,**({'LD_PRELOAD':H+'/addin-x86.so'} if len(sys.argv)<2 else {'LATE':H+'/addin-x86.so',**({'LD_PRELOAD':H+'/other.so'} if sys.argv[1]=='other' else {})}))); mf=os.fdopen(os.open(S+'/midi',os.O_RDWR),'wb',0); time.sleep(1)
m=lambda *b:(mf.write(bytes(b)),time.sleep(.12)); now=lambda:next(v for v in iter(lambda:open(S+'/now').read().split(),0) if len(v)==2)
m(0xF0,0x47,0x7F,0x5A,0x53,0,5,1,2,3,4,5,0xF7); m(0x90,0x31,127); m(0x80,0x31,0); m(0xF0,0x47,0x7F,0x5A,0x53,0,5,1,2,3,4,5,0xF7); m(0x90,0x31,127)   # keepalive, then SHIFT held before Decks opens
time.sleep(1); print('before: MPC shows its own picture',now()[0]==now()[1])
p=subprocess.Popen([H+'/t','decks'],env=dict(os.environ,DECKS_SIM=S,DECKS_DIR=S)); tf=os.fdopen(os.open(S+'/touch',os.O_RDWR),'wb',0)
ev=lambda *l:tf.write(b''.join(struct.pack('<qqHHi',0,0,a,c,v) for a,c,v in l)+struct.pack('<qqHHi',0,0,0,0,0))
def raw(X,Y): return (3,0x35,round((799-Y)*2047/799)),(3,0x36,round(X*2047/1279))
def tap(X,Y,s=0): ev((3,0x2f,s),(3,0x39,1),*raw(X,Y)); time.sleep(.08); ev((3,0x2f,s),(3,0x39,-1)); time.sleep(.25)
time.sleep(1.5); print('open: Decks on the panel',now()[0]!=now()[1]); m(0x80,0x31,0)

M='/media/MPC SSD/My Samples/Old Skool'; os.makedirs(M+'/Piano House',exist_ok=True); os.makedirs('/media/MPC SSD/My Samples/Breaks',exist_ok=True)
for nm in ('Landlord - I Like It','Bizarre Inc - Playing With Knives','Rhythm Is A Mystery'): w(M+'/Piano House/'+nm+'.wav',dr+ba)
import subprocess as sp
def shot(k): open(S+'/grab','w').close(); time.sleep(.5); [time.sleep(.1) for _ in range(60) if not os.path.exists(S+'/screen.ppm')]; time.sleep(.1); os.rename(S+'/screen.ppm',S+f'/m{k}.ppm')
b_=lambda n:(m(0x90,n,127),m(0x80,n,0),time.sleep(.3))
b_=lambda n:(m(0x90,n,127),m(0x80,n,0),time.sleep(.25))
def load(k): b_(k); b_(0x6F); time.sleep(.3); b_(0x6F); time.sleep(3)
load(0x23); load(0x24)
U=[37, 36, 42, 82, 40, 38, 46, 44, 48, 47, 45, 43, 49, 55, 51, 53]
pad=lambda i:(m(0x99,U[i],127),m(0x89,U[i],0),time.sleep(.3))

def lights(tag):
    d=open(S+'/midi.out','rb').read(); k=0; L={}; B={}
    while k<len(d):
        l=struct.unpack('<II',d[k:k+8])[1]; x=d[k+8:k+8+l]; k+=8+l
        if x[0]==0xF0:
            for q in x[:-1].split(b'\xf7'):
                if len(q)>10 and q[4]==0x65: L[q[7]]=tuple(q[8:11])
        else:
            for z in range(0,l,3):
                if x[z]==0xB0: B[x[z+1]]=x[z+2]
    print(tag); print(' pads A bottom',[L.get(p*4) for p in range(8)]); print(' pads A top   ',[L.get(p*4+3) for p in range(8)]); print(' strip  ',[L.get(0x40+p) for p in range(16)]); print(' buttons',{hex(c):v for c,v in sorted(B.items()) if v})
time.sleep(3); lights('stopped')
def say(tag): time.sleep(.6); print(tag,[l[14:] if 'say' in l else l for l in open(S+'/decks.log').read().split('\n') if 'say:' in l][-1:])
pad(4); time.sleep(3); lights('A playing'); b_(0x51); time.sleep(3); lights('A stopped again');
b_(0x23); pad(12); say('B pad 5 PLAY'); pad(6); say('A pad 7 SYNC'); time.sleep(3); lights('A synced'); time.sleep(.5); pad(6); say('A SYNC again'); pad(7); time.sleep(3); lights('A KEY'); b_(0x51); say('STOP')
m(0x90,0x31,127); time.sleep(1); shot(3); m(0x80,0x31,0); time.sleep(.3); b_(0x33); m(0x90,0x31,127); time.sleep(1); shot(5); m(0x80,0x31,0); pad(4); time.sleep(1); shot(6)
print([l for l in open(S+'/decks.log').read().split('\n') if 'stopped' in l or 'cue' in l or '90 52' in l or '90 51' in l or 'deck ' in l])
p.kill(); mpc.kill()
