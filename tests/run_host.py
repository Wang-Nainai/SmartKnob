"""Host regression checks. Run with python tests/run_host.py (C11 compiler or ziglang)."""
import gzip
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def compiler():
    cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("clang")
    return [cc] if cc else [sys.executable, "-m", "ziglang", "cc"]


def extract(path, *names):
    # Isolate functions for the host without linking the ESP-IDF or LVGL runtimes.
    source = (ROOT / "components" / path).read_text(encoding="utf-8")
    functions = []
    for name in names:
        match = re.search(r"^(?:static )?\w+ " + name + r"\([^\n]*\)\n\{.*?^\}",
                          source, re.MULTILINE | re.DOTALL)
        if not match:
            raise RuntimeError(f"Cannot isolate {path} / {name}")
        functions.append(match[0])
    return "\n".join(functions) + "\n"


def main():
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        # Only the peripheral bindings are mocked. Logic comes from this checkout.
        for header in ("freertos/FreeRTOS.h", "freertos/semphr.h", "esp_timer.h", "esp_heap_caps.h",
                       "esp_log.h", "esp_err.h", "sdkconfig.h", "driver/gpio.h",
                       "freertos/task.h", "freertos/queue.h", "nvs.h", "nvs_flash.h", "esp_random.h"):
            path = tmp / header
            path.parent.mkdir(exist_ok=True)
            path.touch()
        code = extract("hass_cfg/hass_cfg.c", "parse_type", "utf8_safe_len", "parse_lines")
        hass = (ROOT / "components/hass_cfg/hass_cfg.c").read_text(encoding="utf-8")
        code = hass[hass.index("static char *find_comma"):hass.index("static size_t utf8_safe_len")] + code
        code += extract("webcfg/webcfg.c", "read_form", "handler_envhist", "json_escape", "handler_save")
        code += extract("ui/pages/pg_env.c", "env_metric_value", "env_metric_clamp",
                        "env_metric_autorange", "env_axis_label")
        code += extract("scd40/scd40.c", "scd40_crc8", "scd40_verify_crc", "scd40_data_ready")
        (tmp / "audit_logic.h").write_text(code, encoding="utf-8")
        mqtt = (ROOT / "components/mqtt_ha/mqtt.c").read_text(encoding="utf-8")
        code = mqtt[mqtt.index("static esp_mqtt_client_handle_t s_client"):mqtt.index("static void mqtt_event_handler")]
        code += extract("mqtt_ha/mqtt.c", "mqtt_ha_publish_action", "mqtt_ha_publish_level", "mqtt_ha_home_command")
        (tmp / "mqtt_logic.h").write_text(code, encoding="utf-8")
        display = (ROOT / "components/display/display.c").read_text(encoding="utf-8")
        code = display[display.index("#define LCD_BL_DEFAULT_PCT"):display.index("static bool notify_lvgl")]
        code += extract("display/display.c", "lvgl_flush_cb")
        code += extract("blehid/blehid.c", "consumer_usage_to_mask", "blehid_dial_rotate",
                        "blehid_dial_button", "blehid_consumer_send", "blehid_mouse_scroll", "blehid_mouse_move")
        code += extract("led/led.c", "led_set_color", "led_set_hsv", "led_off")
        code += extract("scd40/scd40.c", "scd40_crc8", "scd40_verify_crc", "scd40_read")
        subprocess.run([sys.executable, str(ROOT / "components/webcfg/pack.py"), str(tmp / "web_page.h")], check=True)
        code += '#include "web_page.h"\n'
        code += extract("webcfg/webcfg.c", "read_form", "handler_root", "json_escape", "handler_status",
                        "webcfg_set_i32", "webcfg_erase_all", "handler_api_set", "handler_ota",
                        "handler_restart", "handler_factory_reset")
        (tmp / "services.h").write_text(code, encoding="utf-8")
        wifi = (ROOT / "components/wifi/wifi.c").read_text(encoding="utf-8")
        code = wifi[wifi.index("#define WIFI_CONNECTED_BIT"):wifi.index("void wifi_init(")]
        code += wifi[wifi.index("void wifi_reconnect_with_config("):wifi.index("void wifi_ap_get_ip_str(")]
        (tmp / "wifi_logic.h").write_text(code, encoding="utf-8")
        for name in ("knob_press_test", "home_test", "audit_test", "mqtt_test", "services_test", "wifi_test", "input_task_test"):
            exe = tmp / (name + (".exe" if os.name == "nt" else ""))
            subprocess.run(compiler() + ["-std=c11", "-Wall", "-Werror", "-I", directory,
                           "-I", "components/env_hist/include", "-I", "components/app_state/include",
                           "-I", "components/input/include", "-I", "components/motor/include", "-I", "components/hass_cfg/include",
                           f"tests/{name}.c", "-o", str(exe)],
                           check=True, cwd=ROOT)
            subprocess.run([str(exe)], check=True, cwd=tmp)
        (tmp / "page.html").write_bytes(gzip.decompress((tmp / "page.gz").read_bytes()))
        if shutil.which("node"):
            html = (tmp / "page.html").read_text(encoding="utf-8")
            js = html.split("<script>")[1].split("</script>")[0]
            subprocess.run(["node", "--check"], input=js.encode("utf-8"), check=True)
            subprocess.run(["node", str(ROOT / "tests/web_test.js")], check=True, cwd=tmp)
        else:
            print("Node unavailable: management JavaScript tests skipped")


if __name__ == "__main__":
    main()
