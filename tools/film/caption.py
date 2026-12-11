import sys, os, glob
from PIL import Image, ImageDraw, ImageFont
src, out = sys.argv[1], sys.argv[2]
frames = sorted(glob.glob(os.path.join(src, "f*.png")))
# film time of each fault: the faults script starts ~5.5 s after the film (see film-log.txt)
caps = [(0.0,  "Running: openMHA A is played; openMHA B processes the same blocks as a hot standby"),
        (13.5, "kill -9 of the openMHA being played: the standby's block plays instead, and SLM restarts it"),
        (27.5, "The played openMHA hangs (SIGSTOP): the standby plays; the guard sees it is hung, not starved, and stops it"),
        (41.5, "Both killed, and the car sends a seat-belt chime: the guard plays the microphone, limited, and the chime, whole")]
font = None
for f in ("C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
    if os.path.exists(f): font = ImageFont.truetype(f, 22); break
bold = ImageFont.truetype("C:/Windows/Fonts/segoeuib.ttf", 22) if os.path.exists("C:/Windows/Fonts/segoeuib.ttf") else font
os.makedirs(out, exist_ok=True)
for n, f in enumerate(frames):
    t = n * 0.25
    cap = [c for c in caps if c[0] <= t][-1][1]
    im = Image.open(f).convert("RGB").crop((0, 0, 1280, 412))
    W, H = im.size
    canvas = Image.new("RGB", (W, H + 64), (255, 255, 255))
    canvas.paste(im, (0, 0))
    d = ImageDraw.Draw(canvas)
    d.rectangle((0, H, W, H + 64), fill=(17, 17, 17))
    d.text((44, H + 18), f"{int(t)//60}:{int(t)%60:02d}", font=bold, fill=(255, 255, 255))
    d.text((110, H + 18), cap, font=font, fill=(255, 255, 255))
    canvas.save(os.path.join(out, f"c{n:04d}.png"))
print(len(frames), "captioned")
