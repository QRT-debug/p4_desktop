"""裁出环区、放大、并排拼图（无 Pillow）"""
import zlib,struct,sys
exec(open('tools/png_measure.py').read().split('for name in sys.argv')[0])

def write_png(path,w,h,rgb):
    raw=b''.join(b'\x00'+rgb[y*w*3:(y+1)*w*3] for y in range(h))
    def chunk(t,d):
        c=struct.pack('>I',len(d))+t+d
        return c+struct.pack('>I',zlib.crc32(t+d)&0xFFFFFFFF)
    open(path,'wb').write(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))
        +chunk(b'IDAT',zlib.compress(raw,6))+chunk(b'IEND',b''))

def crop_zoom(path,cx,cy,half,scale):
    img=read_png(path); w,h,ch,_=img
    out=bytearray()
    for y in range(-half,half):
        for x in range(-half,half):
            R,G,B=px(img,w,ch,min(max(cx+x,0),w-1),min(max(cy+y,0),h-1))
            out+=bytes([R,G,B])*scale
        for _ in range(scale-1):
            out+=out[-half*2*scale*3:]
    return half*2*scale,half*2*scale,bytes(out)

def combine(paths,cx,cy,half=150,scale=2,gap=8):
    imgs=[crop_zoom(p,cx,cy,half,scale) for p in paths]
    W=sum(i[0] for i in imgs)+gap*(len(imgs)-1); H=imgs[0][1]
    buf=bytearray([255])*(W*H*3)
    xo=0
    for w,h,d in imgs:
        for y in range(h):
            src=d[y*w*3:(y+1)*w*3]
            buf[(y*W+xo)*3:(y*W+xo)*3+w*3]=src
        xo+=w+gap
    return W,H,bytes(buf)

W,H,d=combine(['design/REF_t2.png','design/mine_theme.png'],514,487,half=110,scale=4)
write_png('design/ring_zoom.png',W,H,d)
print('design/ring_zoom.png',W,'x',H,'(左=出厂, 右=修正后)')
