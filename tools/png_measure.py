"""最小 PNG 解码 + 环形频谱测量（无 Pillow 依赖）"""
import zlib, struct, sys, math

def read_png(path):
    d = open(path,'rb').read()
    assert d[:8] == b'\x89PNG\r\n\x1a\n'
    i = 8; w=h=bd=ct=0; idat=b''
    while i < len(d):
        ln = struct.unpack('>I', d[i:i+4])[0]; typ = d[i+4:i+8]; data = d[i+8:i+8+ln]
        if typ==b'IHDR':
            w,h,bd,ct = struct.unpack('>IIBB', data[:10])
        elif typ==b'IDAT': idat += data
        elif typ==b'IEND': break
        i += 12+ln
    raw = zlib.decompress(idat)
    ch = {0:1,2:3,3:1,4:2,6:4}[ct]
    stride = w*ch
    out = bytearray(h*stride); prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]; p += 1
        line = bytearray(raw[p:p+stride]); p += stride
        if f==1:
            for x in range(ch, stride): line[x] = (line[x] + line[x-ch]) & 0xFF
        elif f==2:
            for x in range(stride): line[x] = (line[x] + prev[x]) & 0xFF
        elif f==3:
            for x in range(stride):
                a = line[x-ch] if x>=ch else 0
                line[x] = (line[x] + ((a + prev[x])>>1)) & 0xFF
        elif f==4:
            for x in range(stride):
                a = line[x-ch] if x>=ch else 0
                b = prev[x]; c = prev[x-ch] if x>=ch else 0
                pp = a+b-c
                pa,pb,pc = abs(pp-a),abs(pp-b),abs(pp-c)
                pr = a if (pa<=pb and pa<=pc) else (b if pb<=pc else c)
                line[x] = (line[x] + pr) & 0xFF
        out[y*stride:(y+1)*stride] = line
        prev = line
    return w,h,ch,bytes(out)

def px(img, w, ch, x, y):
    _,_,_, buf = img
    o = y*w*ch + x*ch
    return buf[o], buf[o+1], buf[o+2]

def ring_profile(path, cx=None, cy=None):
    img = read_png(path); w,h,ch,_ = img
    if cx is None: cx, cy = w//2, int(h*0.46)
    # 沿 360° 找"有柱子"的最大半径（非白/非卡片色）
    best = {}
    for deg in range(0,360,2):
        a = math.radians(deg)
        maxr = 0
        for r in range(60, 200):
            x = int(cx + r*math.cos(a)); y = int(cy + r*math.sin(a))
            if not (0 <= x < w and 0 <= y < h): break
            R,G,B = px(img,w,ch,x,y)
            # 柱子颜色偏蓝紫：B 明显大于 R，且不是纯白
            if B > R + 12 and B > 120:
                maxr = r
        best[deg] = maxr
    vals = [v for v in best.values()]
    return best, max(vals), min(vals), sum(vals)/len(vals)

for name in sys.argv[1:]:
    prof, mx, mn, mean = ring_profile(name)
    print('%-26s 外半径 max=%d min=%d mean=%.1f' % (name.split('/')[-1], mx, mn, mean))
    # 打印 8 个方向
    dirs = [(d, prof.get(d,0)) for d in range(0,360,45)]
    print('   ', ' '.join('%d°:%d'%(d,v) for d,v in dirs))
