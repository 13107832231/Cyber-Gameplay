# Cyber-Gameplay · 赛博鱼缸（四键振动 / 表演 / 六场景改版）

基于 ESP32-S3 + ST7789 240×240 方屏的桌面像素生态鱼缸。插电即运行，不依赖外网。

本仓库是 [FlashCat-Jordan/cybertank](https://github.com/FlashCat-Jordan/cybertank) 的个人改版，在原有像素生态玩法之上，适配了自定义接线，加入四键遥控器、SW-420 振动投喂、4 套按键表演与 6 大可切换场景。

> 原作者与协议见文末「致谢与许可证」。

## 原版能力（保留）

- 8 种像素生物：小丑鱼、小虾、水母、小蟹、海马、章鱼、小蜗牛、海星，每缸随机 4~5 只，配色随机
- 连续成长（约 24 小时从幼体到完全体）、饥饿与恢复（饿久了趴底、眼睛变 ✕，投喂即可救回，不会真死）
- 真实投喂：撒食、下落、鱼群游过去吃
- 水草 / 石头 / 贝壳 / 珊瑚随时间生长，状态存 NVS 断电不丢
- 手机控制台：连热点 `CyberTank`（无密码）→ `http://192.168.4.1`，查看每条鱼的心情 / 生命值 / 成长进度，远程投喂、重置

## 本改版新增

### 四键 + 振动输入

| 输入 | 短按 | 长按 3 秒 |
|---|---|---|
| K1 · GPIO14 | 投喂 | 重置鱼缸 |
| K2 · GPIO15 | ① 蹦迪舞 | 打开场景菜单 |
| K3 · GPIO16 | ② 白爱心告白 | ③ 转圈巡游 |
| K4 · GPIO17 | ④ 泡泡烟花秀 | 状态面板 开/关 |
| SW-420 · GPIO18 | 敲击投喂（1000ms 防连撒） | — |

场景菜单中：K1 上一个 / K3 下一个 / K2 确认保存 / K4 取消，30 秒无操作自动还原。菜单内屏蔽长按，场景选择存入 NVS 断电不丢。

### 4 套表演

每套约 9 秒，淡入淡出自动结束；只临时改写鱼的姿态并叠加像素特效，**不影响成长、饥饿与存档**，表演中照样能投喂。

1. **蹦迪舞** — 错拍跳跃 + 左右摇摆 + 扭身，上升音符与底部节奏灯带
2. **白爱心告白** — 鱼群沿心形曲线排布旋转，白色像素爱心雨 + 顶部大心跳
3. **转圈巡游** — 椭圆跑道同步环游，朝向跟随切线，环绕彩带与旋转星环
4. **泡泡烟花秀** — 鱼群上浮列队，底部金/粉烟花 + 青色气泡喷泉

### 6 大场景

| # | 场景 | 画面 |
|---:|---|---|
| 1 | 水草溪流 `STREAM` | 深青水体渐变 + 水草 / 石头 / 贝壳（默认） |
| 2 | 珊瑚礁 `REEF` | 深蓝海水 + 三色分枝珊瑚 + 远景礁丘 + 暖沙 |
| 3 | 沉船遗迹 `WRECK` | 墨绿浑水 + 倾斜船体 / 桅杆 / 呼吸舷窗 |
| 4 | 海底火山 `VOLCANO` | 暗红水体 + 火山锥熔岩口 + 上升火星 |
| 5 | 冰晶洞穴 `ICE CAVE` | 冰蓝水体 + 顶部冰柱 / 冰壁 + 飘雪 |
| 6 | 失落神殿 `TEMPLE` | 靛紫水体 + 石柱 / 拱门台阶 + 呼吸符文 |

每套场景的水体 12 段渐变、沙砾、气泡配色、背景造景与动态粒子均不同。

## 接线

| 模块 | 引脚 | GPIO |
|---|---|---|
| ST7789 | SCL / SDA / RST / DC / CS | 12 / 11 / 8 / 9 / 10 |
| ST7789 | BL | 3V3 |
| 按键 K1~K4 | — | 14 / 15 / 16 / 17（按下为低） |
| SW-420 | VCC / GND / DO | 3V3 / GND / 18 |

> 各厂家模块丝印排列不同，按板上的丝印字接线，不要照抄物理位置。若敲击投喂无反应，把源码中的 `VIB_ACTIVE` 由 `HIGH` 改为 `LOW` 再重新编译。

## 编译与烧录

主源码：`CyberTank/CyberTank.ino` + `CyberTank/sprites.h`（草图目录名必须与 `.ino` 同名）。
`firmware/` 保留的是上游原版源码与预编译固件，供对照参考。

### 最快：直接烧合并固件

`赛博鱼缸-四键振动版-合并固件.bin` 已包含 bootloader / 分区表 / 主程序，一条命令烧录：

```bash
esptool --chip esp32s3 --port COM3 -b 460800 write_flash 0x0 赛博鱼缸-四键振动版-合并固件.bin
```

### 从源码编译

依赖：Arduino IDE 2.x 或 arduino-cli，ESP32 核心 2.0.17（已验证），Adafruit GFX Library、Adafruit ST7735 and ST7789 Library、Adafruit BusIO。

板型 `ESP32S3 Dev Module`，**Flash Size = 16MB**、**PSRAM = OPI**、**USB CDC On Boot = Enabled**。

串口命令：`FEED` / `DANCE` / `HEART` / `PARADE` / `FIREWORK` / `STOP` / `SAVE` / `SCENE` / `SCENE 1`~`SCENE 6`。

## 预览

`preview/` 下是按源码真实精灵与算法离线渲染的效果图：

- `四套表演效果汇总.png` / `表演效果预览.html`
- `六大场景效果汇总.png` / `六大场景预览.html`
- `render_shows.py` / `render_scenes.py`（改代码后可重新渲染对比）

完整接线、烧录与排障说明见 [改造说明与烧录指南.md](改造说明与烧录指南.md)，DIY 教程见 [赛博鱼缸DIY教程.html](赛博鱼缸DIY教程.html)。

## 致谢与许可证

- 上游项目：[FlashCat-Jordan/cybertank](https://github.com/FlashCat-Jordan/cybertank)，原作者 FlashCat-Jordan
- 场景灵感：[POWER-PILL/ASCII-Aquarium](https://github.com/POWER-PILL/ASCII-Aquarium)、[mediacutlet/pocket-tank](https://github.com/mediacutlet/pocket-tank)、[hanbyn9844/cyber-fish-tank](https://github.com/hanbyn9844/cyber-fish-tank)
- 许可证：**CC BY-NC-SA 4.0**（署名-非商业性使用-相同方式共享），与上游一致，见 [LICENSE](LICENSE)。保留原作者署名，衍生作品沿用同一协议，不可商用。
