"""Run the real renderers and verify the grayscale PNG stream."""
import struct
import subprocess
import zlib


def check_png(data, dpi):
    assert data.startswith(b'\x89PNG\r\n\x1a\n')
    chunks = {}
    pos = 8
    while pos < len(data):
        size, kind = struct.unpack_from('>I4s', data, pos)
        chunks.setdefault(kind, bytearray()).extend(data[pos + 8:pos + 8 + size])
        pos += size + 12
    width, height, depth, color, _, _, interlace = struct.unpack('>IIBBBBB', chunks[b'IHDR'])
    assert (depth, color, interlace) == (4, 0, 0)
    assert b'PLTE' not in chunks and b'tRNS' not in chunks
    ppm = round(dpi / 0.0254)
    assert struct.unpack('>IIB', chunks[b'pHYs']) == (ppm, ppm, 1)
    raw = zlib.decompress(chunks[b'IDAT'])
    stride = 1 + (width + 1) // 2
    assert len(raw) == stride * height
    # libpng defaults to unfiltered rows for sub-byte samples.
    assert not any(raw[::stride])
    shades = {(raw[y * stride + 1 + x // 2] >> (4 if x % 2 == 0 else 0)) & 15
              for y in range(height) for x in range(width)}
    assert shades == set(range(16)), shades
    return width, height


formula = r'\int_0^\infty e^{-x^2}\,dx = \frac{\sqrt{\pi}}{2}'
cmd = ['./latex2png', '-d']
w, h = check_png(subprocess.check_output(cmd + ['200', formula]), 200)
w2, h2 = check_png(subprocess.check_output(cmd + ['300'], input=formula.encode()), 300)
assert w2 > w and h2 > h
for args in [[], ['0'], ['300dpi'], ['300', r'\invalidCommand']]:
    result = subprocess.run(cmd + args, input=b'', capture_output=True)
    assert result.returncode != 0 and not result.stdout
print('4-bit grayscale PNG and DPI checks passed')
