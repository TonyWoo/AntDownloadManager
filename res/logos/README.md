# AntDownloadManager Logo Variants Archive

本目录保存所有 512×512 RGBA 透明主图版本，便于随时切换应用图标与启动画面 Logo。

## 已归档方案

| 文件 | 风格说明 | 当前状态 |
| :--- | :--- | :--- |
| `bright_cyan_emblem.png` | 亮色 3 · 天青极简徽标（明亮天青蓝底 + 红白高对比对称蚂蚁/速度箭头） | **当前启用** |
| `bright_sky_cube.png` | 亮色 1 · 晴空天蓝 3D 晶体（3D 红蚂蚁背负高亮磨砂下载晶体） | 备选 |
| `bright_glacier_fluent.png` | 亮色 2 · 冰川浅蓝极清版（冰川浅蓝亮底 + 红蚂蚁 + 分段加速箭头） | 备选 |
| `dark_fluent_3d.png` | 深色 A · 现代 Fluent 3D 科技风（深海蓝底 + 3D 珊瑚蚂蚁 + 分段箭头） | 备选 |
| `dark_glass_cube.png` | 深色 B · 3D 精雕玻璃拟态（深黑曜蓝底 + 陶瓷红蚂蚁背负发光晶体） | 备选 |
| `dark_geo_emblem.png` | 深色 C · 极简几何徽标（深炭蓝底 + 对称红橙/青绿几何符号） | 备选 |
| `legacy_dark_ant.png` | 历史原版 Logo 备份（深靛蓝底经典构图） | 归档 |

## 一键切换方法

在项目根目录执行：

```bat
python tools\make_ico.py res\logos\<目标文件名>.png
cmd /c build.bat
```
