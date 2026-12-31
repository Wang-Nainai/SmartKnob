"""Run current motor.cpp logic with synthetic shaft angles and a single-threaded queue."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
motor = (root / "components/motor/motor.cpp").read_text(encoding="utf-8")


def segment(start, end):
    a = motor.index(start)
    return motor[a:motor.index(end, a)]


with tempfile.TemporaryDirectory() as folder:
    out = Path(folder)
    (out / "esp_err.h").write_text("typedef int esp_err_t;\n")
    code = segment("typedef enum {", "/* ---------------- 硬件对象")
    code += segment("/* ---------------- 力反馈模式表", "/* ---------------- FOC 校准持久化")
    code += segment("static uint32_t apply_pending_stop()", "/* ---------------- 公共 API")
    code += motor[motor.index("void motor_set_mode("):]
    (out / "motor_logic.h").write_text(code.replace("std::atomic<uint32_t>", "AtomicCounter").replace("std::atomic<bool>", "bool").replace("motor_control_enabled.load()", "motor_control_enabled"), encoding="utf-8")
    exe = out / "motor.exe"
    subprocess.run([sys.executable, "-m", "ziglang", "c++", "-std=c++20", "-nostdlib++",
                    "-Wno-c99-designator", "-I", folder, "-I", "components/motor/include",
                    "tests/motor_test.cpp", "-o", str(exe)], check=True, cwd=root)
    subprocess.run([str(exe)], check=True, timeout=15)
