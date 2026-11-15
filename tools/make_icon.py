"""ScreenRelay 아이콘(src/app.ico)을 만든다: 초록 바탕에 화면 → 화면.

실행: python tools/make_icon.py   (Pillow 필요)
"""
import os
from PIL import Image, ImageDraw

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]
BG, WHITE, MINT = (15, 110, 86, 255), (255, 255, 255, 255), (159, 225, 203, 255)
OUT = os.path.join(os.path.dirname(__file__), "..", "src", "app.ico")


def draw(size):
    k = 8  # 크게 그린 뒤 줄여서 가장자리를 부드럽게 한다
    s = size * k / 64  # 64칸 격자 기준 좌표를 실제 픽셀로
    small = size <= 24  # 작은 크기는 화살표를 빼고 선을 굵게 해 뭉개지지 않게 한다
    img = Image.new("RGBA", (size * k, size * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    box = lambda x0, y0, x1, y1: [round(x0 * s), round(y0 * s), round(x1 * s), round(y1 * s)]
    d.rounded_rectangle(box(2, 2, 62, 62), radius=14 * s, fill=BG)
    line = (5 if small else 3) * s
    d.rounded_rectangle(box(9, 17, 29, 32), radius=2 * s, outline=WHITE, width=round(line))
    d.rounded_rectangle(box(35, 32, 55, 47), radius=2 * s, fill=MINT)
    if not small:
        w = round(3 * s)
        d.line(box(27, 40, 34, 40), fill=WHITE, width=w)
        d.line([round(31 * s), round(36 * s), round(35 * s), round(40 * s), round(31 * s), round(44 * s)], fill=WHITE, width=w, joint="curve")
    return img.resize((size, size), Image.LANCZOS)


if __name__ == "__main__":
    images = [draw(n) for n in SIZES]
    images[-1].save(OUT, format="ICO", sizes=[(n, n) for n in SIZES], append_images=images[:-1])
    check = Image.open(OUT)
    assert sorted(check.info["sizes"]) == sorted((n, n) for n in SIZES), check.info["sizes"]
    print("saved", os.path.normpath(OUT), sorted(check.info["sizes"]))
