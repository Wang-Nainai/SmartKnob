"""Run the project's 11 actual pages with LVGL, virtual time and mock peripherals."""
from pathlib import Path
import subprocess
import ziglang
from concurrent.futures import ThreadPoolExecutor

root = Path(__file__).resolve().parents[1]
out = root / "build" / "host-ui"
out.mkdir(parents=True, exist_ok=True)
lv = root / "managed_components/lvgl__lvgl"
ui = root / "components/ui"
zig = [str(Path(ziglang.__file__).with_name("zig.exe"))]
flags = ["-std=gnu11", "-DLV_CONF_SKIP", "-DLV_USE_QRCODE=1", "-DLV_MEM_SIZE=2097152",
         "-DLV_DEF_REFR_PERIOD=16", "-DLV_DPI_DEF=130", "-DLV_COLOR_DEPTH=16", "-DLV_USE_ASSERT_MALLOC=1", "-I", lv.as_posix()]
flags += [f"-DLV_FONT_MONTSERRAT_{n}=1" for n in (8, 10, 12, 14, 16, 26, 32, 48)]

def run(args):
    rsp = out / "args.rsp"
    rsp.write_text("\n".join(f'"{arg}"' for arg in args), encoding="utf-8")
    subprocess.run(zig + ["cc", "@args.rsp"], cwd=out, check=True)

src = sorted((lv / "src").rglob("*.c"))
assert src and len(src) == len({f.stem for f in src})
lib = out / "lvgl.a"
if not lib.exists() or Path(__file__).stat().st_mtime > lib.stat().st_mtime or any(
    f.stat().st_mtime > lib.stat().st_mtime for f in (lv / "src").rglob("*.[ch]")):
    def compile_one(f):
        obj = f.stem + ".obj"
        subprocess.run(zig + ["cc", *flags, "-c", f.as_posix(), "-o", obj], cwd=out, check=True)
        return out / obj
    with ThreadPoolExecutor(6) as pool:
        objs = list(pool.map(compile_one, src))
    subprocess.run(zig + ["ar", "rcs", "lvgl-new.a", *[o.name for o in objs]], cwd=out, check=True)
    (out / "lvgl-new.a").replace(lib)

for header in ("freertos/FreeRTOS.h", "freertos/task.h", "esp_log.h", "esp_timer.h",
               "esp_err.h", "esp_system.h", "esp_app_desc.h", "nvs.h", "nvs_flash.h"):
    path = out / header
    path.parent.mkdir(exist_ok=True)
    path.touch()
flags += ["-I.", "-I", (lv/"src").as_posix(), "-include", (root / "tests/ui_mock.h").as_posix(), "-DCONFIG_MOTOR_ENABLE=1"]
for folder in list((root / "components").glob("*/include")) + [
    root / "components" / name for name in ("wifi", "mqtt_ha", "led")]:
    flags += ["-I", folder.as_posix()]
run(flags + [p.as_posix() for p in sorted(ui.rglob("*.c"))] +
    [(root / "tests/ui_test.c").as_posix(), "lvgl.a", "-o", "ui_test.exe"])
subprocess.run([str(out / "ui_test.exe")], cwd=out, check=True, timeout=60)
