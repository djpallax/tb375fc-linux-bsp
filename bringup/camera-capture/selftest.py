import sys;sys.path.insert(0,sys.argv[1]);import numpy as np,raw10 as r
rng=np.random.default_rng(1);v=rng.integers(0,1024,(r.H,r.W)).astype(np.uint16);p=v.reshape(r.H,-1,4).astype(np.uint64)
n=p[...,0]|p[...,1]<<np.uint64(10)|p[...,2]<<np.uint64(20)|p[...,3]<<np.uint64(30)
b=np.zeros((r.H,r.STRIDE),np.uint8);b[:,:5260]=np.stack([(n>>np.uint64(8*i))&np.uint64(255) for i in range(5)],-1).reshape(r.H,-1)
assert (r.unpack(b.tobytes(),'lsb')==v).all()
m=np.concatenate([(p>>np.uint64(2)),sum((p[...,i:i+1]&np.uint64(3))<<np.uint64(2*i) for i in range(4))],-1).astype(np.uint8)
b[:,:5260]=m.reshape(r.H,-1);assert (r.unpack(b.tobytes(),'mipi')==v).all();print('unpack ok')
