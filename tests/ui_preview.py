"""Render a contact sheet from run_ui.py's native LVGL frames (requires Pillow)."""
from pathlib import Path
from PIL import Image

out = Path(__file__).resolve().parents[1] / "build" / "host-ui"
names = """boot touch menu dial offline feel home light climate env settings brightness info factory wifi
light-off unsynced fan diagnostic timeout""".split()

def sheet(filename, views, columns):
    rows = (len(views) + columns - 1) // columns
    canvas = Image.new("RGB", (columns * 248 + 8, rows * 328 + 8), "#252931")
    for i, name in enumerate(views):
        pixels = (out / f"{name}.rgb565").read_bytes()
        frame = Image.frombytes("RGB", (240, 320), pixels, "raw", "BGR;16")
        frame.save(out / f"{name}.png")
        canvas.paste(frame, (8 + 248 * (i % columns), 8 + 328 * (i // columns)))
    canvas.save(out / f"{filename}.png")


sheet("screens", names, 5)
sheet("media", ["dial", "dial-hold", "offline"], 3)
sheet("haptics", ["return","free","minpos","limit"],4)
sheet("edge", ["long-devices","fallback","settings-changed","ap-address"],4)
sheet("audit", ["empty-history","first-sample","gap","factory-env","rejected","unconfirmed"], 3)
sheet("sections", ["menu", "selected", "system-focus", "dial", "climate", "brightness"], 3)
# Feature comparison and scenarios use the same unscaled native 240 x 320 frames.
for filename, views in {
    "families": ["menu", "selected", "system-focus", "brightness"],
    "palette": ["selected", "dial", "light", "climate"],
    "environment": ["env", "caution", "alert", "no-data"],
    "controls": ["selected", "light", "climate", "fan"],
    "states": ["devices", "light-off", "unsynced", "climate"],
}.items():
    sheet(filename, views, 4)
