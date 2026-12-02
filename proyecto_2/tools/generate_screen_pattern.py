#!/usr/bin/env python3
"""Genera patrones RAW y una vista PPM para comprobar colores y bordes."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
config = (root / 'include/common/screen_image.h').read_text()

def dimension(name):
    match = re.search(r'#define\s+' + name + r'\s+(\d+)u', config)
    if not match:
        raise SystemExit(f'No se encontro {name} en screen_image.h')
    return int(match.group(1))

width = dimension('SCREEN_IMAGE_WIDTH')
height = dimension('SCREEN_IMAGE_HEIGHT')
rgb = bytearray()
bgr = bytearray()
gray = bytearray()
colors = ((255, 0, 0), (0, 255, 0), (0, 0, 255))
for y in range(height):
    for x in range(width):
        border = x in (0, width - 1) or y in (0, height - 1)
        value = x * 255 // (width - 1)
        if border:
            pixel = (255, 255, 255)
        elif x < 7 and y < 7:
            pixel = (255, 255, 0)
        elif y < height // 2:
            pixel = colors[min(2, x * 3 // width)]
        else:
            pixel = (value, value, value)
        rgb.extend(pixel)
        bgr.extend(reversed(pixel))
        gray.append(255 if border else value)
output = root / 'output'
output.mkdir(exist_ok=True)
for name, data in [('screen-color-test.raw', bgr), ('screen-gray-test.raw', gray)]:
    path = output / name
    path.write_bytes(data)
    print(f'{path}: {len(data)} bytes')
preview = output / 'screen-color-test.ppm'
preview.write_bytes(f'P6\n{width} {height}\n255\n'.encode('ascii') + rgb)
print(f'{preview}: vista previa; no enviar el PPM como RAW')
