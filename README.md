# ps4-stream

`ps4-stream` is a C11 payload for jailbroken PlayStation 4 consoles running firmware 9.00 or newer. It captures hardware-encoded H.264 video and audio on the console and broadcasts the stream directly over RTMP or HTTP.

The repository currently contains the engineering scaffold and a host-testable stream-target validation core. Console capture, audio capture, packaging, and broadcaster integration are the next implementation slices.

## Requirements

- Jailbroken PlayStation 4, firmware 9.00+
- PBS-Payload-compatible payload loader
- C11 toolchain for host tests
- `mise` for the repository gate

## Validate

```sh
mise run gate
```

## Intended operation

```text
ps4-stream rtmp://<ingest-host>/live/<STREAM_KEY>
ps4-stream http://<PS4_IP>:<port>/stream
```

Use only stream keys and console addresses for systems you own or are authorized to test.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).
