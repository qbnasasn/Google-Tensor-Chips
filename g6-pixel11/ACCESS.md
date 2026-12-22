# Every way into the Tensor G6 NPU, and who may use it

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Pixel 11 Pro XL (kodiak), Android 17 user builds
> CD1A.261005.003 (2026-11) and CP4A.261205.008.B2 (2026-12), stock sepolicy. "Enforcing" below means a real `setenforce 1` run.

## The doors

| door | what you hand it | how it reaches the hardware | who can use it under SELinux enforcing |
|---|---|---|---|
| **Direct (DarwinnApi2)** | compiled programs (`desc` + `p0/p1/p2`) | `/vendor/lib64/libedgetpu_util.so` in your process; the device fd comes from `/dev/edgetpu-soc` directly (root) or from Google's `edgetpu_app_service` | root; or an **app** uid on the EdgeTPU allowlist ([`#allowlist`](#the-edgetpu-allowlist-direct-path)). The shell uid is refused |
| **Tachyon compute service** | a compiled-model container | `libedgetpu_litert.so` (a public vendor library) → `com.google.edgetpu.tachyon.IComputeService/default` | any app uid and the shell uid, **no root, no allowlist**; apps targeting SDK 37+ need `<uses-feature android:name="android.hardware.npu"/>` ([`TACHYON.md`](TACHYON.md)) |
| **LiteRT dispatch** (`libLiteRtDispatch_GoogleTensor.so`) | an AOT- or JIT-compiled `.tflite` | Tachyon, through the SouthBound `thr*` API of `libedgetpu_litert.so` | same as Tachyon |
| **LiteRT on-device JIT** (Google Tensor compiler plugin) | a plain `.tflite` | compile via `edgetpu_app_service` → `edgetpu_vendor_service`, then dispatch | **apps on the allowlist only** (others get error code 16); the shell uid compiled and ran a whole model with SELinux permissive (enforcing not tested yet) ([`ON_DEVICE_JIT.md`](ON_DEVICE_JIT.md)) |
| **NNAPI** `google-edgetpu` | a `.tflite` through NNAPI | vendor NNAPI HAL | any app; kept working alongside the direct path in our tests (below) |
| **Raw `/dev/edgetpu-soc` ioctls** | your own descriptors | kernel driver (`0xED` ioctl family, as on G4) | root only. The confirmed G6 ioctl set is in [`IOCTL_TABLE.md`](IOCTL_TABLE.md); our G6 runtime does **not** drive it directly (the G4 runtime does, see [`../g4-pixel/`](../g4-pixel/)); a raw G6 path is not solved yet |

The direct path is the fastest per call (~0.2 ms software round trip with the power settings in
[`POWER_AND_CLOCKS.md`](POWER_AND_CLOCKS.md)); Tachyon adds ~0.5–0.9 ms per call. Both are implemented in `libnpu_g6`
(`core/` in https://github.com/xThr45hx-npu/pixel-tensor-npu): it tries the direct path first and falls back to Tachyon when the
device cannot be opened (`G6_TRANSPORT=tachyon|direct` forces one).

## SELinux, stock policy [measured]

Read from the kernel's policy (`/sys/fs/selinux/access`; [`tools/seaccess.py`](tools/seaccess.py) asks it one question at a time):

| object | apps (`untrusted_app*`, `priv_app`, `platform_app`) | shell | others |
|---|---|---|---|
| `/dev/edgetpu-soc` (`edgetpu_device`, mode 0660) | read / write / ioctl / map, **not open** (they get an fd from the service) | getattr only | `edgetpu_app_server`, `hal_camera_default`: open + rw + ioctl + map |
| `/dev/dma_heap/system` (0444) | open, read, ioctl (no write) → open it read-only; that is enough to allocate | same | |
| `libedgetpu_util.so` (`same_process_hal_file`) | open / read / map / execute | | |
| the on-device compiler `libedgetpu_tflite_compiler.so` (`vendor_file`) | **no open** | **no open** | an app must load its own copy ([`ccf-compiler/`](ccf-compiler/)) |
| Tachyon service | find + call | find + call | also `system_app` |

No `avc` denials appeared for our processes on the NPU paths under enforcing.

## The EdgeTPU allowlist (direct path)

`edgetpu_app_service` hands the device fd only to apps it recognizes [measured, 2026-11-07 and 2026-12-21]:

- **Entries:** `persist.device_config.edgetpu_native.allowlist_app1` … `allowlist_app20`, each
  `/e<md5 hex of the package name>,<flags>,<base64 of SHA-256(signing certificate DER)>`.
  - `/e` marks the key as an MD5; without it the service prepends `com.google.android.` to the name.
  - Shared-UID apps are looked up as `shared:<sharedUserId>`. Values are limited to 92 bytes.
  - [`tools/edgetpu_allowlist_entry.sh`](tools/edgetpu_allowlist_entry.sh) `<package> <apk|cert>` prints an entry.
  - Tested with the stock service: an app with no entry gets "`<package>` is not in the EdgeTPU allowed list or signature
    mismatched"; with its entry, "`<package>` is allowed to access EdgeTPU" and the fd.
- **Built-in list:** the service also carries Google's own apps (MD5 of the package name + certificate fingerprint).
- **Flags:** empty works on a user build. `u` moves the entry to a second list that the service only checks when
  `ro.build.tags` is `dev-keys` (read from the service binary; on a release-keys build a `u` entry is refused). `h` selects a
  different signature encoding (not worked out yet; a hex SHA-256 does not fit in 92 bytes).
- **System uids** (below 10000) are only served on `userdebug` / `eng` builds (read from the service binary).
- **Who can write the entries on a stock phone:** only `init` and `system_server` (policy query). `system_server` copies them from
  the DeviceConfig namespace `edgetpu_native`, so a server flag sync can overwrite a ROM's value and a reboot re-copies it.
  From adb or Shizuku (uid 2000), `device_config put edgetpu_native allowlist_app1 …`, `device_config override …` and the
  `staged` namespace are all refused: *"Permission denial for flag 'edgetpu_native/allowlist_app1'; allowlist permission granted,
  but must add flag to the allowlist"* (shell has `WRITE_ALLOWLISTED_DEVICE_CONFIG`, but these flags are not on its per-flag list).
- **Bypass for every app:** `vendor.edgetpu.service.allow_unlisted_app=true`; only `init` may set it. (An older name,
  `debug.edgetpu.allow_unlisted_app`, does nothing on these builds.)

So on a stock phone the direct path needs root, a ROM that ships the entry, or Google listing the app. Everything else goes
through Tachyon, which needs none of that.

## Living with the rest of the phone [measured, enforcing]

Our LFM2.5 server (an app uid, direct path) kept generating while Google Camera took a photo and ~5 s of video: 39,082 of our
NPU ioctls ran while the camera was open, 0 camera crashes. NNAPI `google-edgetpu` (MobileNet v1 quant) still ran during our load
(2.0 ms) and after (18.4 ms). 0 edgetpu error lines in dmesg before and after.
