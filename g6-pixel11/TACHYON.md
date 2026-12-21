# The Tachyon transport: the G6 NPU with no root and no allowlist

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Pixel 11 Pro XL, Android 17, 2026-12-11.
> Code: `core/src/npu_g6_tachyon.inc` in https://github.com/xThr45hx-npu/pixel-tensor-npu (MIT).

Apps that run models on the NPU today (Google's Edge Gallery, LLM Hub, Box) never open `/dev/edgetpu-soc`. They load the public vendor library
`/vendor/lib64/libedgetpu_litert.so`, which talks to the **Tachyon compute service**
(`com.google.edgetpu.tachyon.IComputeService/default`, a vendor process that may open the device). The same door takes our own
programs, so a plain app (or `adb shell`) can run arbitrary compiled programs on the NPU with SELinux enforcing, no root and no
allowlist entry.

## The gate

- **Apps:** on Android 17 the service asks the NPU manager (APEX `com.android.npumanager`, service `npu`; `dumpsys npu` lists the
  registered apps) for a scheduling entry. Apps that declare `<uses-feature android:name="android.hardware.npu"/>` get one.
  An app targeting SDK 37 or higher without it is refused ("deny because NPU config not found, client is not privileged, and
  target SDK version is 37 or higher"); below SDK 37 there is no check. Edge Gallery, LLM Hub and Box target 37 and declare it.
- **Non-app uids** (the shell, so adb and Shizuku) skip the check ("UID does not belong to an app, returning without authority
  check").
- Apps also list the vendor libraries they load with `<uses-native-library>` (`libedgetpu_litert.so`, and
  `libedgetpu_util.so` for the direct path).

## Getting our programs in [measured]

- A compiled G6 program is `desc.bin` + `p0` (DIVE control image) + `p1` (weights) + `p2` (instruction stream)
  ([`PROGRAM_FORMAT.md`](PROGRAM_FORMAT.md)). The runtime wraps them in C into the container the service loads: a TFLite
  flatbuffer with one custom op `edgetpu-custom-op-2` (custom options = a fixed 64-byte header + `desc`) and the program parts
  as `darwinn_external_parameter_K` uint8 tensors (a fixed 248-byte header + a u64 length + the payload, padded to 256 bytes).
  I/O tensors are named after the descriptor's ports.
- Weights travel **inside** the container and the vendor library registers them itself, so weights are swapped per container,
  not per call. Several programs that share one weight buffer go into one container (one subgraph + signature each): the
  service keeps a single copy of the weights.
- Checks: a real Llama tile in place of `p1` gave output byte-identical to the direct path; a patched `p0` (custom DIVE control
  code) also runs; for all 62 shipped programs the I/O sizes parsed from `desc` match the direct API's.

## Speed [measured]

| | per call |
|---|---|
| direct path, root, with wake lock + memory power state 6 | ~0.19 ms |
| Tachyon, app uid, small int4 tile (~0.05 ms of NPU work), 300 warm calls | median 0.62–0.76 ms without LiteRT, 0.79 ms through LiteRT |
| NPU hardware time reported by the service for that call | 0.14 ms |

So ~0.5 ms per call is the software round trip inside the service. It did not move with performance-mode or power-state
annotations, a CPU-frequency floor on the calling thread or on all of the service's threads, or `cpu_dma_latency`. The lever is
**fewer, bigger calls**.

End to end, Termux app uid, same binary, greedy text byte-identical to the direct path:

| model (llama.cpp, Q8_0, one NPU call per layer) | Tachyon, enforcing | Tachyon, permissive | direct (root) |
|---|---|---|---|
| Llama-3.2-1B | 17.0–18.8 t/s | 14.8–15.3 | 23–24 |
| Llama-3.2-3B | 8.4 t/s | 8.0 | 14.6 |
| LFM2.5-8B-A1B (~90 NPU calls per token) | 7.6 t/s | 7.4 | 17.2 |

Enforcing was ~15 % faster than permissive in alternating runs; the cause is not solved yet.

## Gotchas

- Put `/system/lib64` **before** `/vendor/lib64` in `LD_LIBRARY_PATH` for native executables, or the client aborts with
  "Check failed: compute_service != nullptr".
- The service parses a container lazily, at the first invocation-context request: keep the container bytes alive until then.
- Loading copies the weights (a 256 MB `p1` costs ~256 MB of RAM in the service).
- Per call the client syncs **every** attached dma-buf (~0.1 ms per MB). Allocate buffers the CPU only writes (KV mirror, masks)
  from `/dev/dma_heap/system-uncached` (readable by apps): attention submits went from 0.59 to 0.21 ms.
- Privileged power options (`google_tensor_privileged_options`) make the run fail for an app uid.
