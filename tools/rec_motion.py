"""录模拟器窗口（按区域），用于对比运动。用法: python tools/rec_motion.py 0|1 out.mp4"""
import subprocess, sys, time, os, re
import imageio_ffmpeg

mode, out = sys.argv[1], sys.argv[2]
exe = r"C:/Users/Admin/Desktop/p4_desktop/sim/build/p4_sim_compare.exe"
p = subprocess.Popen([exe, mode], cwd=os.path.dirname(exe),
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(8)   # 过掉开场动画

# 用 shot.py 找窗口（它的枚举方式在本机可用），顺便拿到坐标
probe = subprocess.run([sys.executable, r"C://Users//Admin//Desktop//p4_desktop//sim//shot.py",
                        '--window', 'p4 compare', '-o', r"C://Users//Admin//Desktop//p4_desktop//design//_probe.png"],
                       capture_output=True, text=True)
m = re.search(r'@ \((\d+),(\d+)\) size (\d+)x(\d+)', probe.stdout + probe.stderr)
if not m:
    print('找不到窗口:', (probe.stdout + probe.stderr)[-300:]); p.kill(); sys.exit(2)
x, y, w, h = map(int, m.groups())
w -= w % 2; h -= h % 2

ff = imageio_ffmpeg.get_ffmpeg_exe()
cmd = [ff, '-y', '-f', 'gdigrab', '-framerate', '10',
       '-offset_x', str(x), '-offset_y', str(y), '-video_size', f'{w}x{h}',
       '-i', 'desktop', '-t', '6', '-pix_fmt', 'yuv420p', out]
r = subprocess.run(cmd, capture_output=True, text=True)
p.kill()
print('rect', x, y, w, h, '->', 'OK' if os.path.exists(out) else 'FAIL')
if r.returncode != 0:
    print(r.stderr[-400:])
