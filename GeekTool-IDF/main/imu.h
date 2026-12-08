#pragma once
// QMI8658 六轴 IMU(I2C 0x6b / 0x6a)—— 只用加速度计。给水平仪、重力迷宫小球用。
#include <stdbool.h>

bool imu_init(void);                              // 探测 + 配加速度计(幂等);成功 true
bool imu_read_accel(float *x, float *y, float *z); // 读原始加速度(单位 g);失败/无芯片返回 false
bool imu_read_gyro(float *x, float *y, float *z);  // 读角速度(单位 °/s);失败/无芯片返回 false(数字孪生用)
// 单次 17 字节 I2C 连读同时取加速度与角速度，避免重复总线事务。
bool imu_read_accel_gyro(float *ax, float *ay, float *az, float *gx, float *gy, float *gz);
bool imu_read_tilt(float *tx, float *ty);          // 屏幕平面倾斜(右为 +tx,下为 +ty),平放≈0
                                                   // 映射在 imu.c 顶部的 MAP_TX/MAP_TY,方向不对改那里

bool imu_read_tilt_z(float *tx, float *ty, float *z); // 同一帧取得屏幕两轴与垂直分量
void imu_set_sleep(bool sleep);                       // 熄屏/待机时暂停采样省电，读取或亮屏自动恢复
