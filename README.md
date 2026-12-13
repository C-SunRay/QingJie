# 轻截 · QingJie

Windows 上的轻量截图和短录屏工具。单个 EXE，免安装，启动后常驻系统托盘。按 **Alt + A** 框选屏幕，双击选区复制，再到聊天框按 **Ctrl + V** 粘贴。

[下载 QingJie.exe（Windows x64）](https://github.com/C-SunRay/QingJie/releases/latest/download/QingJie.exe) · [版本记录](https://github.com/C-SunRay/QingJie/releases)

## 快速使用

1. 在 Windows 10 或 11 的 64 位电脑上运行 `QingJie.exe`。右键托盘图标可勾选「开机启动」。
2. 按 **Alt + A** 拖动框选。标注前，可以拖动选区或边缘调整范围。
3. 选画笔圈画，点色块切换 8 种颜色和 3 档粗细，或用马赛克涂抹需要遮挡的区域。
4. 双击选区或点 ✓ 复制图片。需要保留文件时，点保存按钮选择 PNG 的保存位置。

如果快捷键被占用，轻截会尝试 **Ctrl + Alt + A**。也可单击托盘图标截图，或在托盘菜单里重试注册原快捷键。

## 录制短视频

框选后点击摄像机图标开始录屏。画笔和马赛克会固定在选区内的原位置。录屏包含鼠标指针，采用 H.264 编码，目标帧率为 20 FPS，仅录画面。

- 双击计时条、点击 ✓ 或再按一次截图快捷键，结束录制并复制 MP4 文件。
- 点击计时条上的保存按钮结束录制，选择 MP4 的保存位置。
- **59 秒**后自动结束并复制。聊天软件需支持从剪贴板粘贴文件。

截图直接复制为位图。复制视频时，轻截会在 `%TEMP%\QingJie` 中暂存 MP4。程序启动或开始新录屏时会清理超过 24 小时的临时视频。

## 快捷键

| 按键 | 操作 |
| --- | --- |
| Alt + A | 框选截图，录制时结束并复制 |
| B / M | 切换画笔 / 马赛克 |
| Ctrl + Z | 撤销上一次标注 |
| Ctrl + S | 另存为 |
| Enter / Ctrl + C | 复制选区 |
| Esc / 鼠标右键 | 取消截图 |

## 从源码构建

使用 Visual Studio 2022 或 Build Tools 2022，安装「使用 C++ 的桌面开发」工作负载和 Windows SDK。在项目目录中运行以下命令，生成的 `QingJie.exe` 位于项目根目录。

```powershell
.\build.cmd
```

界面和绘图使用 Win32 与 GDI+，录屏使用 Windows Media Foundation。
