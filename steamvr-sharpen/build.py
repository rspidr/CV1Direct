# Compiles distort_ps_layered.hlsl and installs it into SteamVR. "python build.py restore" puts Valve's files back.
import ctypes as c, glob, os, shutil, sys
here = os.path.dirname(os.path.abspath(__file__))
S = "C:/Program Files (x86)/Steam/steamapps/common/SteamVR/resources/shaders/d3d11"
B = here + "/../steamvr-shader-backup"
for f in glob.glob(B + '/*.fxo'): shutil.copy2(f, S + '/' + os.path.basename(f))
if sys.argv[1:] == ['restore']: sys.exit(print('restored'))
d = c.WinDLL('d3dcompiler_47'); # grid and start angle from the driver's settings, view size from its lens table
import json, math
cfg = json.load(open("C:/Program Files (x86)/Steam/config/steamvr.vrsettings", encoding='utf-8-sig')).get('driver_cv1-bindings', {})
up, down, out, inn = open(here + '/../cv1direct/driver/cv1-bindings/resources/distortion_table.txt').readlines()[1].split()[2:6]
defs = "#define GRID %d\n#define START %f\n#define TAN_UP %s\n#define TAN_DOWN %s\n#define TAN_OUT %s\n#define TAN_IN %s\n" % (
    cfg.get('edge_mask_grid', 512), math.tan(math.radians(cfg.get('edge_mask_deg', 42))), up, down, out, inn)
src = defs.encode() + open(here + '/distort_ps_layered.hlsl', 'rb').read()
code, err = c.c_void_p(), c.c_void_p()
hr = d.D3DCompile(src, len(src), None, None, None, b'main', b'ps_5_0', 1 << 15, 0, c.byref(code), c.byref(err))
def call(blob, i, res): return c.WINFUNCTYPE(res, c.c_void_p)(c.cast(c.cast(blob, c.POINTER(c.c_void_p))[0], c.POINTER(c.c_void_p))[i])(blob)
if hr: sys.exit(c.string_at(call(err, 3, c.c_void_p)).decode())
open(S + '/distort_ps_layered.fxo', 'wb').write(c.string_at(call(code, 3, c.c_void_p), call(code, 4, c.c_size_t)))
print('installed')
