import sys, zlib, base64
d = open(sys.argv[1], "rb").read(); h, rest = d.split(b"\n255\n", 1); w, hh = map(int, h.split()[1:3])
g = bytes(rest[(y*w+x)*3+1] for y in range(0, hh, 2) for x in range(0, w, 2))
b = base64.b64encode(zlib.compress(g, 9)).decode(); print("SHOT", w//2, hh//2)
for i in range(0, len(b), 2000): print("SHOT", b[i:i+2000])
