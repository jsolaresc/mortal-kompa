"""Prepara para la Raspberry Pi los archivos pesados de web/ (se corre en la PC,
no en la Pi). Deja el resultado en retropie/overlay/, con las mismas rutas que en
web/: el programa busca primero ahí.
  - videos (intro y escenarios) -> MPEG-1, que la Pi decodifica sola
  - fondos de más de 1280x720 e íconos enormes -> achicados
Uso, desde la raíz del repo:  python retropie/preparar_medios.py
"""
import subprocess, sys
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
WEB, OUT = ROOT / "web", ROOT / "retropie" / "overlay"
INTRO = ROOT / "android_app/app/src/tv/assets/web/assets/video/intro.mp4"


def ff(*a):
    subprocess.run(["ffmpeg", "-y", "-v", "error", *map(str, a)], check=True)


def shrink(src, max_w, max_h):
    im = Image.open(src)
    k = min(1, max_w / im.width, max_h / im.height)
    if k == 1:
        return
    dst = OUT / src.relative_to(WEB)
    dst.parent.mkdir(parents=True, exist_ok=True)
    im = im.convert("RGB" if src.suffix == ".jpg" else "RGBA").resize((round(im.width * k), round(im.height * k)), Image.LANCZOS)
    im.save(dst, **({"quality": 90} if src.suffix == ".jpg" else {"optimize": True}))
    print(dst.relative_to(ROOT), im.size)


def main():
    vid = OUT / "assets/video"
    vid.mkdir(parents=True, exist_ok=True)
    ff("-i", INTRO, "-an", "-vf", "scale=960:540", "-r", "30", "-c:v", "mpeg1video", "-q:v", "5", "-bf", "0", "-f", "mpeg", vid / "intro.mpg")
    ff("-i", INTRO, "-vn", "-c:a", "libmp3lame", "-b:a", "160k", "-ar", "48000", vid / "intro.mp3")
    (OUT / "assets/stages").mkdir(parents=True, exist_ok=True)
    for v in sorted((WEB / "assets/stages").glob("*.mp4")):
        # 8 cuadros/seg guardados como 24 (shim.js los pasa a un tercio)
        ff("-r", "24", "-i", v, "-an", "-r", "24", "-c:v", "mpeg1video", "-q:v", "4", "-bf", "0", "-f", "mpeg", OUT / "assets/stages" / (v.stem + ".mpg"))
    for f in (WEB / "assets/stages").glob("*.jpg"):
        shrink(f, 4000, 720)
    for n in ("title_background.jpg", "character_selection_background.jpg", "tower_background.jpg"):
        shrink(WEB / "assets/ui" / n, 1280, 720)
    for f in (WEB / "assets/ui/buttons").glob("*.png"):
        shrink(f, 64, 64)
    for f in (WEB / "assets/characters").glob("*/selection.png"):
        shrink(f, 320, 320)


if __name__ == "__main__":
    sys.exit(main())
