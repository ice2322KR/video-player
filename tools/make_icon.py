"""필름 스트립 + 재생 삼각형 아이콘(.ico) 생성. 사용: python tools/make_icon.py [출력경로]"""
import sys
from PIL import Image, ImageDraw

S = 1024  # 슈퍼샘플링 캔버스

def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))

def draw_icon(size):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # 필름 본체: 둥근 사각형, 세로 그라데이션 (딥 네이비 -> 인디고)
    top, bottom = (23, 24, 48), (38, 32, 92)
    body = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    bd = ImageDraw.Draw(body)
    for y in range(S):
        bd.line([(0, y), (S, y)], fill=lerp(top, bottom, y / S) + (255,))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([28, 28, S - 28, S - 28], radius=190, fill=255)
    img.paste(body, (0, 0), mask)
    d = ImageDraw.Draw(img)
    # 양쪽 퍼포레이션 구멍
    hole_w, hole_h, gap = 74, 104, 52
    x_left, x_right = 78, S - 78 - hole_w
    y = 92
    while y + hole_h <= S - 80:
        for x in (x_left, x_right):
            d.rounded_rectangle([x, y, x + hole_w, y + hole_h], radius=26,
                                fill=(235, 238, 255, 255))
        y += hole_h + gap
    # 가운데 프레임: 시안 -> 블루 -> 퍼플 대각 그라데이션
    fx0, fy0, fx1, fy1 = 218, 150, S - 218, S - 150
    frame = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    fd = ImageDraw.Draw(frame)
    c1, c2, c3 = (0, 199, 255), (0, 110, 255), (124, 58, 237)
    for yy in range(fy0, fy1):
        for xx in range(fx0, fx1, 4):
            t = ((xx - fx0) / (fx1 - fx0) + (yy - fy0) / (fy1 - fy0)) / 2
            col = lerp(c1, c2, t * 2) if t < 0.5 else lerp(c2, c3, (t - 0.5) * 2)
            fd.rectangle([xx, yy, xx + 4, yy + 1], fill=col + (255,))
    fmask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(fmask).rounded_rectangle([fx0, fy0, fx1, fy1], radius=72, fill=255)
    img.paste(frame, (0, 0), fmask)
    d = ImageDraw.Draw(img)
    # 재생 삼각형 (흰색, 살짝 그림자)
    cx, cy = S // 2 + 26, S // 2
    tw, th = 300, 360
    tri = [(cx - tw // 2, cy - th // 2), (cx - tw // 2, cy + th // 2), (cx + tw // 2, cy)]
    shadow = [(x + 14, y + 18) for x, y in tri]
    d.polygon(shadow, fill=(10, 20, 70, 110))
    d.polygon(tri, fill=(255, 255, 255, 255))
    return img.resize((size, size), Image.LANCZOS)

def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "assets/icon.ico"
    sizes = [16, 24, 32, 48, 64, 128, 256]
    base = draw_icon(256)
    base.save(out, format="ICO", sizes=[(s, s) for s in sizes])
    print(f"wrote {out}")

if __name__ == "__main__":
    main()
