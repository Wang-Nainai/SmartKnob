"""Bundle offline assets at build time. The ESP serves the bytes from flash."""
import gzip
import re
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent


def bundle():
    html = (HERE / "index.html").read_text(encoding="utf-8-sig")
    for name in ("style.css", "app.js", "export.js", "glass.js"):
        html = html.replace("/* " + name + " */", (HERE / name).read_text(encoding="utf-8-sig"))
    html = html.replace("<!-- blueprint -->", (HERE / "smartknob.yaml").read_text(encoding="utf-8-sig"))
    # Use the exact subset compiled into the panel. The ASCII range is handled in JS.
    font = (HERE.parent / "ui/fonts/lv_font_msyh_16.c").read_text(encoding="utf-8")
    table = re.search(r"unicode_list\[\]\s*=\s*\{(.*?)\};", font, re.S).group(1)
    base = int(re.search(r"\.range_start\s*=\s*(0x[\da-fA-F]+)", font).group(1), 16)
    codes = [base + int(v, 16) for v in re.findall(r"0x([\da-fA-F]{4})", table)]
    chars = "".join(chr(c) for c in codes if c >= 128)
    return html.replace("/* panel glyphs */", chars).encode("utf-8")


if __name__ == "__main__":
    html = bundle()
    data = gzip.compress(html, compresslevel=9, mtime=0)
    header = Path(sys.argv[1])
    header.write_text("static const unsigned char page_gz[] = {\n" +
                      "".join(",".join(map(str, data[i:i+32])) + ",\n" for i in range(0, len(data), 32)) +
                      "};\n", encoding="ascii")
    print(f"SmartKnob Web: {len(html)} bytes -> {len(data)} bytes (gzip)")
