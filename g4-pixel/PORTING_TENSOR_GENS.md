# Porting the on-device NPU path across Tensor generations (G3 → G4 → G5 → G6)

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Hardware tested: Pixel 9 Pro XL (G4) and
> Pixel 11 Pro XL (G6). G3: one program verified on a Pixel 8 Pro by a third party. G5: compiled and inspected only, never run.
> Measurements and methods come from the public runtime repository
> **https://github.com/xThr45hx-npu/pixel-tensor-npu** (`docs/CROSSGEN.md`, `docs/re/DGC0_CROSSGEN.md`, `docs/LITERT_JIT.md`,
> `g4/README.md`); each claim below is labelled as measured or not.

This page is a map, not a binary drop: it says what stays the same between chips, what changes, and which tool covers which
step. Google's own binaries (the compiler library, the Tensor SDK, the vendor runtime libraries) are not included. Use the copies
on your own device or in your device's factory image, and get the SDK from Google.

## 1. What stays the same [measured]

- **The vendor runtime API.** `libedgetpu_util.so` from the Android 17 factory images of husky (G3), komodo (G4), mustang (G5)
  and kodiak (G6) exports the **same 230 `Darwinn*` symbols** (`nm -D` diff empty), including chip discovery
  (`DarwinnApi2_ChipFamilyFromString`, `VirtualDevice_ChipIds`, `VirtualDevice_GetViiVersion`) and both program registration
  styles. ⚠️ Same names do not prove the same ABI: struct layouts, enum values (power states, wake-lock arguments) and the
  `CreateVirtualDevice` arguments are only verified on G6.
- **The program container.** Every generation runs a DGC0 ("DarWiNN Graph Container") with the same DWS0 graph inside: an
  offload op plus a barrier. Only the version number, the chip tag and some groups differ (next section).

## 2. What changes [measured]

| gen | SoC | device codename | NPU config | DGC0 version | program shape | DIVE |
|---|---|---|---|---|---|---|
| G3 | zuma | husky | `rio_a0` | 5 | one monolithic blob (weights + instructions inline) | — |
| G4 | zumapro | komodo | `rio_a0` | 5 | one monolithic blob | — |
| G5 | laguna | mustang | `buenos_b0` | 6 | externalized (inferred: same opcodes and ports as G6) | yes |
| G6 | malibu | kodiak | `santafe_a0` | 7 | externalized: `desc.bin` + `p0` (DIVE control image) + `p1` (weights + scales) + `p2` (instruction stream) | yes |

- The same 3-op model compiled for G4 gives one 128,832-byte DGC0; compiled for G6 it gives desc + p0/p1/p2.
- **DIVE** (G5/G6) is new: every program carries `dive_model_info` and a `dive_scratch` buffer, and blocks with control logic
  (drafter, adapters) also carry VM IR plus an interpreter that runs on the NPU's RISC-V control cores.
- **Loader consequence:** branch on the DGC0 version. v5 → register one blob (`RegisterGraph*`, or raw ioctls on G4);
  v6/v7 → register desc + external parameters (`RegisterGraphWithExternalParameter`).
- **Weight layout** in `p1` is per MXU generation, so weight packers are per target. On G4 the firmware has no weight-format
  concept (sub-byte packing is done by the compiler).
- `split_dgc0.py` (runtime repo, `tools/aot/`) splits a compiled `.tflite` into the pieces for both shapes.

## 3. Compile targets: three configs cover four chips [measured]

- `rio_a0` covers G3 **and** G4. Their on-device compilers differ by 122 bytes and both stamp `rio_a0`. A Gemma3-1B program built
  for G3 is the same as the G4 one except a 19-byte device tag; the G3 build was confirmed on a Pixel 8 Pro by a third party
  (see the G3 build and the discussion in
  [litert-community/Gemma3-1B-IT-Tensor-NPU](https://huggingface.co/litert-community/Gemma3-1B-IT-Tensor-NPU)).
- `buenos_b0` = G5, `santafe_a0` = G6. These are the only hardware configs embedded in the Tensor SDK v2.1 compiler.
- **G7:** `soc_model=Tensor_G7` is rejected by the open-source LiteRT plugin wrapper of SDK v2.1 ("Invalid soc model"). Re-check
  each new SDK drop.

## 4. Three ways to compile

| route | where it runs | G4 | G6 |
|---|---|---|---|
| **On-device compiler** (`libedgetpu_tflite_compiler.so`, called directly) | the phone | [`ccf-compiler/`](ccf-compiler/): drivers patch one exact build in memory (see its target-build table) | [`../g6-pixel11/ccf-compiler/`](../g6-pixel11/ccf-compiler/): no patching, no root. f32 / int8 programs run; with the default stack its int4 / int2 programs did not (firmware error 10). In-memory switch to the `V_2_0` stack: packed int4 / int2 and 4096-wide attention that run ([`V2_STACK.md`](../g6-pixel11/ccf-compiler/V2_STACK.md)) |
| **On-device JIT through LiteRT** (Google's Tensor compiler plugin → vendor compile service) | the phone, inside an app | a whole Gemma3-1B compiled and dispatched in layer islands; coherence not verified (that test used a wrong export) | works under SELinux enforcing for apps on the EdgeTPU allowlist (others get error code 16, absl `UNAUTHENTICATED`). A whole Gemma3-1B from a correct export: prefill 228/228 and decode 219/219 graph nodes on the NPU, coherent, run as the shell user without root (2026-12-19/21) |
| **Google's Tensor SDK (beta), AOT** (`ai_edge_litert.aot`) | an x86 host | int4 + Hadamard Gemma3-1B, coherent | packed int4 and int2 programs that run on the NPU |

How LiteRT finds the plugin, the dispatch library and the JIT cache (and how to serve precompiled programs to unchanged apps)
is in the runtime repo's `docs/LITERT_JIT.md`. The SDK has its own terms of use from Google.

## 5. Running programs

**G3 / G4** (rio): the vendor library (`RegisterGraph*`), or no vendor library at all. The ioctl and VII command protocol is in
[`IOCTL_PROTOCOL.md`](IOCTL_PROTOCOL.md) and [`VII_AND_IOCTL.md`](VII_AND_IOCTL.md); `libnpu_g4` in the runtime repo (`g4/`)
implements it from scratch, with outputs byte-identical to the vendor library on 12/12 runs (10 models) and descriptors 30/30
byte-identical to the vendor capture. Needs root.

**G5 / G6**: two transports, both in `libnpu_g6` (runtime repo, `core/`):

| transport | who can use it | per-call cost (G6) |
|---|---|---|
| **Direct**: `libedgetpu_util.so` DarwinnApi2, program registered with external parameters | root, or an app uid on the EdgeTPU allowlist | lowest (~0.2 ms software round trip) |
| **Tachyon**: Google's Tachyon compute service, through the public vendor library `libedgetpu_litert.so`; the runtime wraps desc + p0/p1/p2 into the container the service loads | any app uid or the shell user: **no root, no allowlist, SELinux enforcing** | ~0.9 ms more per call than direct |

Measured over Tachyon on G6 as a plain app uid, text identical to the direct path: Llama-3.2-1B 17–18 tok/s (direct 23–24),
Llama-3.2-3B 8.4 (direct 14.6), LFM2.5-8B-A1B 7.6 (direct 17.2). Fewer NPU calls per token matter most on this route.
On Android 17, apps that target SDK 37 or higher must declare `<uses-feature android:name="android.hardware.npu"/>` or the
Tachyon service refuses them; below SDK 37 there is no check, and the shell user skips it.

**G5 has not been run on hardware.** Expect the G6 path to apply (same container family, same API names), but verify the enums
first (section 1).

## 6. The EdgeTPU allowlist (G6, direct path) [measured]

- Entries live in `persist.device_config.edgetpu_native.allowlist_app1` … `allowlist_app20`:
  `/e<md5 hex of the package name>,<flags>,<base64 SHA-256 of the signing certificate>` (empty flags work on a user build;
  shared-UID apps are named `shared:<sharedUserId>`). `tools/edgetpu_allowlist_entry.sh` in the runtime repo prints one.
- Who can set it on a stock phone: only `init` and `system_server` (copied from the DeviceConfig namespace `edgetpu_native`).
  From adb or Shizuku (uid 2000), `device_config put` and `device_config override` on these flags are refused ("must add flag to
  the allowlist"). The all-apps bypass property `vendor.edgetpu.service.allow_unlisted_app` can only be set by `init`.
- The `u` flag puts an entry in a second list that the service only checks on builds whose `ro.build.tags` is `dev-keys` (read
  from the service binary; on a release-keys build an entry with `u` is refused).
- So on a stock phone: root, a ROM that ships the entry, or Google listing the app, for the direct path; the Tachyon transport
  for everyone else.

## 7. Power [measured on G6, values unverified elsewhere]

On G6, memory power state 6 plus a TPU + memory wake lock of (6, 6), set per request, removes the clock ramp at the start of each
request. The G4 vendor library asks for a TPU + memory wake lock of (3, 1) at open (see `g4/README.md` in the runtime repo).
Check the enum meanings on each generation before reusing values.

## 8. Precision: observations, not limits

- **G4:** int4 is coherent (Gemma3-1B int4 + Hadamard; LFM2.5-8B-A1B with int4 experts, every matmul and attention on the NPU, see
  [`LLM_ON_NPU.md`](LLM_ON_NPU.md)). int2 / ternary compiles and dispatches; not coherent yet.
- **G6:** int8, packed int4 and packed int2 (from the SDK) run; Bonsai-27B runs end to end at ~1.17 bits per weight with its own
  packing ([`../g6-pixel11/`](../g6-pixel11/)). Sub-byte programs from the on-device compiler run only when it is switched to its `V_2_0` stack (section 4).

## 9. Checklist for bringing up a new generation

1. Pull `libedgetpu_util.so` from the new factory image and diff its exports against G6's (section 1).
2. Compile a 1–3-op toy model for the new target and record the DGC0 version, chip tag and program shape (section 2).
3. Load it through the vendor library first and compare against a CPU reference; only then replace pieces (raw ioctls, Tachyon).
4. Read the power and wake-lock enums from the new library before copying values (section 7).
5. Find out which weight widths the new MXU accepts with single-op programs before compiling a whole model (section 8).

## Pointers

- Runtime (C, MIT): **https://github.com/xThr45hx-npu/pixel-tensor-npu**: `core/` (G6), `g4/` (G4), `docs/` (the measurements
  behind this page).
- G6 models and NPU programs: Hugging Face collection "Tensor_G6 NPU models" (user `xThr45hx`).
- Gemma3-1B builds for G3 / G4 / G5 / G6 with the recipe: [litert-community/Gemma3-1B-IT-Tensor-NPU](https://huggingface.co/litert-community/Gemma3-1B-IT-Tensor-NPU).
- G4 toy-op programs and EmbeddingGemma: [xThr45hx/G4_DGCO](https://huggingface.co/xThr45hx/G4_DGCO) (third-party, see
  [`aot-models/README.md`](aot-models/README.md)).
