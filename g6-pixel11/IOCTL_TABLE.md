# `/dev/edgetpu-soc` ioctls on the Tensor G6

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Pixel 11 Pro XL, Android 17 build
> CP4A.261205.008.B2, 2026-12-21.

How this was confirmed:
- **Live capture:** an `LD_PRELOAD` shim logged every ioctl that Google's `/vendor/lib64/libedgetpu_util.so` sent on the
  `/dev/edgetpu-soc` fd while running one int4 matmul program (1024 × 2048, M 8; output checked against a CPU reference,
  cos 0.9999999).
- **Static scan:** every `0xED` ioctl number the same library can build (`mov` + `movk` pairs in its code).
- **Names** come from the Tensor G4 kernel driver's public uapi header (see [`../g4-pixel/IOCTL_PROTOCOL.md`](../g4-pixel/IOCTL_PROTOCOL.md)),
  used only where the number **and** the size match (one exception, `0x25`, is marked). Everything else is listed as unknown.

## Used in a real run, in this order [confirmed]

| # | ioctl | dir / size | name (G4 header) | what we saw |
|---|---|---|---|---|
| 1 | `0x8008ed27` | R, 8 | unknown (not in the G4 header) | returned `16, 0` (two u32) |
| 2 | `0x4014ed06` | W, 20 | `CREATE_GROUP` | `{24, 12, 48, 24, 88}` (G4 sends `{12, 6, 48, 24, 88}`) |
| 3 | `0x4008ed05` | W, 8 | `SET_EVENTFD` | `{0, eventfd}` |
| 4 | `0x0000ed08` | none | `FINALIZE_GROUP` | |
| 5 | `0x4008ed05` | W, 8 | `SET_EVENTFD` | `{1, eventfd}` |
| 6 | `0x0000ed1a` | none | `ACQUIRE_WAKE_LOCK` | |
| 7 | `0x8010ed1b` | R, 16 | `FIRMWARE_VERSION` | `{1, 1, 3, 3}` (the driver logs "loaded prod firmware (1.1 …)") |
| 8 | `0xc028ed11` | RW, 40 | `MAP_DMABUF` | 15 calls; after each call: buffer size at +0x08, a device address at +0x10, the dma-buf fd at +0x18, flags `0x0` or `0xc` at +0x1c, die `0xffffffff` or `0x101` at +0x20 |
| 9 | `0xc038ed25` | RW, **56** | `VII_LITEBUF_COMMAND` (the G4 header has it at 40 bytes) | the submit: +0x00 a user pointer, +0x08 its size (32), +0x0c `4`, the rest zero in this run |
| 10 | `0xc018ed26` | RW, 24 | `VII_LITEBUF_RESPONSE` | the response: a sequence number at +0x08 counting 0, 1, 2 …; `ENOENT` when no response is queued yet |

The G6 submits through the **litebuf** pair (`0x25` / `0x26`). It never used the G4's `VII_COMMAND` / `VII_RESPONSE`
(`0x23` / `0x24`) in this run, though the library still contains them.

## Present in the library, not exercised [static only]

| ioctl | dir / size | name if the G4 header agrees |
|---|---|---|
| `0xc020ed00` | RW, 32 | `MAP_BUFFER` |
| `0x4020ed04` | W, 32 | `UNMAP_BUFFER` |
| `0x4004ed07` | W, 4 | `JOIN_GROUP` |
| `0x4004ed0e` | W, 4 | `UNSET_EVENT` |
| `0x4020ed10` | W, 32 | unknown (the G4 header's `SYNC_BUFFER` is 24 bytes) |
| `0x4028ed12` | W, 40 | `UNMAP_DMABUF` |
| `0xc088ed14` | RW, 136 | unknown (the G4 header's `CREATE_SYNC_FENCE` is 32 bytes) |
| `0x4008ed15` | W, 8 | unknown (the G4 header's `SIGNAL_SYNC_FENCE` is 16 bytes) |
| `0xc008ed18` | RW, 8 | unknown (the G4 header's `SYNC_FENCE_STATUS` is 24 bytes) |
| `0x0000ed19` | none | `RELEASE_WAKE_LOCK` |
| `0x8004ed20` | R, 4 | `GET_FATAL_ERRORS` |
| `0xc050ed23` | RW, 80 | `VII_COMMAND` |
| `0xc018ed24` | RW, 24 | `VII_RESPONSE` |
| `0xc008ed29` | RW, 8 | unknown |

## Notes

- Access: only `edgetpu_app_server`, `hal_camera_default` and root can open the node; apps get an fd from the service
  ([`ACCESS.md`](ACCESS.md)). The runtime in https://github.com/xThr45hx-npu/pixel-tensor-npu drives the NPU through
  `libedgetpu_util.so`, not through these ioctls directly; a fully raw G6 path (like the G4's `libnpu_g4`) is not solved yet.
- The submit struct fields past +0x0c and the meaning of `0x27` / `0x29` are not worked out yet.
