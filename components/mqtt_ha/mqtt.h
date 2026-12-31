#pragma once

#include <stdint.h>
#include <stdbool.h>

/* Starts the MQTT client (only if CONFIG_MQTT_HA_ENABLE). Call after WiFi is up. */
void mqtt_ha_init(void);
/* Restart the MQTT client with config from NVS (used after web config save) */
void mqtt_ha_reinit(void);
/* Publish latest CO2/temp/humidity to Home Assistant (no-op if disabled/disconnected) */
void mqtt_ha_publish(void);
void mqtt_ha_discovery_step(void);
/* True if MQTT enabled and currently connected to broker */
bool mqtt_ha_is_connected(void);
/* True if MQTT client was created (broker configured,连接尝试中/失败也算) */
bool mqtt_ha_is_configured(void);
/* Publish a HASS control command (X-Knob style): <topic>/HOME/<device> with payload cmd */
void mqtt_ha_publish_cmd(const char *device, const char *cmd);
/* HA 设备自动化动作: dev_idx 为持久设备标识减一，不随显示顺序变化,
 * act 为小写动作名("on"/"off"); 发布 smartknob/action, HA 触发器绑定实体 */
bool mqtt_ha_home_command(int index, const char *cmd);
bool mqtt_ha_publish_action(int dev_idx, const char *act);
/* 绝对量值通道: 发布 smartknob/level/<key>, payload = 整数值
 * (旋转类调节结算后的终值, 如 dev4_temp=26) */
bool mqtt_ha_publish_level(const char *key, int value);