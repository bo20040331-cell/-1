# 假大脑

用来测试 AURORA「身体」接口的小程序（Python 3，只用标准库，只连 `127.0.0.1`）。先打开 AURORA，再运行：

```
python examples/fake_brain/fake_brain.py
```

它从 AURORA 写的连接文件读端口和密码（Windows 在 `%APPDATA%\AURORA\body-link.json`），然后：

- 每半秒送一次心跳。
- 印出麦克风的音量。
- AURORA 播放时，每两拍提前排一个和弦（C、Am、F、G），由 AURORA 试听出来，不会写进专案。

`--connection-file 路径` 指定别的连接文件，`--seconds 10` 跑十秒就停。消息格式见 [docs/BODY_LINK.md](../../docs/BODY_LINK.md)。
