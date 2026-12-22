# 假大脑

用来测试 AURORA「身体」接口的小程序（Python 3，只用标准库，只连 `127.0.0.1`）。先打开 AURORA，再运行：

```
python examples/fake_brain/fake_brain.py
```

它从 AURORA 写的连接文件读端口和密码（Windows 在 `%APPDATA%\AURORA\body-link.json`），然后：

- 每半秒送一次心跳。
- 印出麦克风的音量。
- AURORA 播放时，每两拍提前排一个和弦（C、Am、F、G），由 AURORA 试听出来，不会写进专案。

## 带鼓试用

```
python examples/fake_brain/fake_brain.py --drums --bpm 100
```

然后在 AURORA 的 AI Studio 打开「跟着我打鼓」，来源选「外部大脑」。它假装听到很稳的音乐，只报拍子，鼓由 AURORA 打。它不是真的在听你弹。

故意出错，看鼓会不会停：

| 选项 | 作用 |
|---|---|
| `--delay-ms 300` | 每一拍晚 300 毫秒才报 |
| `--silent-from 20 --silent-for 5` | 第 20 秒起停 5 秒不报 |
| `--duplicate` | 每一拍报两次 |
| `--stale` | 夹杂 3 秒前的旧拍子 |
| `--garbage` | 夹杂乱七八糟的数字 |

直接按 Ctrl+C 关掉它，鼓会自动换成内建假大脑，不会停。

## 其他

`--connection-file 路径` 指定别的连接文件，`--seconds 10` 跑十秒就停。消息格式见 [docs/BODY_LINK.md](../../docs/BODY_LINK.md)。
