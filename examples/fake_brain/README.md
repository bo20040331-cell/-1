# Fake Brain

This Python 3 example connects only to `127.0.0.1`. It reads a JSON connection file (default: `%USERPROFILE%/.aurora/body-link.json`) containing `{"port":47800,"token":"..."}`. Start AURORA's BodyLink listener first, then run:

```powershell
python examples/fake_brain/fake_brain.py
```

Use `--connection-file PATH` to select another connection file. After hello/version negotiation it sends one heartbeat per second. For each newly observed pair of playing beats it schedules C major (C4/E4/G4) one beat ahead, and cycles the five AI states. Ctrl+C closes the local TCP socket cleanly.

Wire payloads use little-endian fields: hello is `<minimum u16, maximum u16, token byte length u16, UTF-8 token>`; successful hello reply is selected version u16. Transport is `<beat f64, bpm f64, playing u8>`. Note is `<track u8, pitch u8, velocity u8, start beat f64, length beats f64>`. State is one enum byte and heartbeat is a u64 sequence. Audio chunks are `<sample rate u32, float32 mono samples...>`.

The client intentionally has no external dependencies and opens no cloud connections.
