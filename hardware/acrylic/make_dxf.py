# -*- coding: utf-8 -*-
"""亚克力底板 DXF (R12 / AC1009, 单位 mm) —— 微雪 ESP32-P4-WIFI6-Touch-LCD-7B
外形 175 x 110, 四角 R3, 4 x phi3.0 过孔, 孔距 156 x 89 (左下角原点)
图层: OUTLINE(外切割) / HOLES(钻孔)
"""
W, H, R = 175.0, 110.0, 3.0
CX, CY = W / 2, H / 2          # 87.5, 55.0
DX, DY = 156.0 / 2, 89.0 / 2   # 78.0, 44.5
HOLE_R = 3.0 / 2               # phi3.0

def line(layer, x1, y1, x2, y2):
    return '0\nLINE\n8\n%s\n10\n%.4f\n20\n%.4f\n30\n0.0\n11\n%.4f\n21\n%.4f\n31\n0.0\n' % (layer, x1, y1, x2, y2)

def arc(layer, cx, cy, r, a1, a2):
    return '0\nARC\n8\n%s\n10\n%.4f\n20\n%.4f\n30\n0.0\n40\n%.4f\n50\n%.1f\n51\n%.1f\n' % (layer, cx, cy, r, a1, a2)

def circ(layer, cx, cy, r):
    return '0\nCIRCLE\n8\n%s\n10\n%.4f\n20\n%.4f\n30\n0.0\n40\n%.4f\n' % (layer, cx, cy, r)

ent = ''
ent += line('OUTLINE', R, 0, W - R, 0)
ent += arc('OUTLINE', W - R, R, R, 270, 360)
ent += line('OUTLINE', W, R, W, H - R)
ent += arc('OUTLINE', W - R, H - R, R, 0, 90)
ent += line('OUTLINE', W - R, H, R, H)
ent += arc('OUTLINE', R, H - R, R, 90, 180)
ent += line('OUTLINE', 0, H - R, 0, R)
ent += arc('OUTLINE', R, R, R, 180, 270)
for sx in (-1, 1):
    for sy in (-1, 1):
        ent += circ('HOLES', CX + sx * DX, CY + sy * DY, HOLE_R)

header = (
    '0\nSECTION\n2\nHEADER\n'
    '9\n$ACADVER\n1\nAC1009\n'
    '9\n$INSUNITS\n70\n4\n'
    '9\n$EXTMIN\n10\n0.0\n20\n0.0\n30\n0.0\n'
    '9\n$EXTMAX\n10\n%.4f\n20\n%.4f\n30\n0.0\n'
    '0\nENDSEC\n' % (W, H)
)

tables = (
    '0\nSECTION\n2\nTABLES\n'
    '0\nTABLE\n2\nLAYER\n70\n3\n'
    '0\nLAYER\n2\n0\n70\n0\n62\n7\n6\nCONTINUOUS\n'
    '0\nLAYER\n2\nOUTLINE\n70\n0\n62\n7\n6\nCONTINUOUS\n'
    '0\nLAYER\n2\nHOLES\n70\n0\n62\n1\n6\nCONTINUOUS\n'
    '0\nENDTAB\n0\nENDSEC\n'
)

body = '0\nSECTION\n2\nENTITIES\n' + ent + '0\nENDSEC\n0\nEOF\n'
out = header + tables + body
import os
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'acrylic_base_175x110.dxf'),
     'w', encoding='ascii').write(out)
print('DXF written: %d bytes' % len(out))
print('LAYERS: OUTLINE(切割) / HOLES(钻孔)')
