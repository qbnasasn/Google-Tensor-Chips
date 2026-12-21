# DarWINN NPU — Tensor G6 (Pixel 11)

**Device**: Pixel 11 Pro XL · Tensor **G6** (`santafe_a0`) · Android 17

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** All numbers are the contributor's measurements
> on one Pixel 11 Pro XL, taken from the public runtime repository below, where the method of every table is described.

The G6 work moved past access into running whole models on the NPU, from C, with no LiteRT / NNAPI / AICore on the inference
path. Code: **https://github.com/xThr45hx-npu/pixel-tensor-npu** (C runtime `libnpu_g6` + a llama.cpp backend + apps). It talks
to the NPU through the userspace library that ships on the device (`libedgetpu_util.so`, its DarwinnApi2 C API), and has a
second transport through Google's Tachyon compute service that needs **no root, no allowlist, SELinux enforcing**.
Models and NPU programs: Hugging Face collection **"Tensor_G6 NPU models"** (user `xThr45hx`).

## What's here

| page | what |
|---|---|
| [`ACCESS.md`](ACCESS.md) | every way into the G6 NPU and who may use it under SELinux enforcing: the direct path, Tachyon, LiteRT, NNAPI; the SELinux policy; the EdgeTPU allowlist (format, who can write it, what adb cannot do); camera / NNAPI coexistence |
| [`TACHYON.md`](TACHYON.md) | running our own programs through Google's Tachyon service: no root, no allowlist; the container format, per-call cost, gotchas |
| [`ON_DEVICE_JIT.md`](ON_DEVICE_JIT.md) | on-device compilation works on the G6: the stock LiteRT JIT under enforcing (A/B logs) and a whole Gemma3-1B with every prefill / decode node on the NPU |
| [`PROGRAM_FORMAT.md`](PROGRAM_FORMAT.md) | DGC0 v7: descriptor + DIVE control image + weights + instruction stream; sub-byte programs |
| [`POWER_AND_CLOCKS.md`](POWER_AND_CLOCKS.md) | memory power state and wake lock, power state → clock, the 16 clock steps, proving it ran (`tpu_usage`), energy without root, benchmark hygiene |
| [`NUMERICS_AND_ERRORS.md`](NUMERICS_AND_ERRORS.md) | "error code N" = absl status codes; fp16 flush-to-zero / overflow / mask / cache write-back traps |
| [`IOCTL_TABLE.md`](IOCTL_TABLE.md) | the `/dev/edgetpu-soc` ioctls the vendor library really sends on the G6 (live capture + static scan) |
| [`ccf-compiler/`](ccf-compiler/) | `.tflite` → DGC0 with the phone's own compiler, no root, no patching; [`V2_STACK.md`](ccf-compiler/V2_STACK.md): packed int4 / int2 and 4096-wide attention from the same compiler (write-up) |
| [`tools/`](tools/) | allowlist entry generator, `tpu_usage` validator, SELinux policy query |

## LLMs
**LFM2.5-8B-A1B through llama.cpp, every weight matmul on the NPU** (MoE experts fused, head included; attention on the NPU from
1,024 cached tokens). Needle-in-a-haystack, inference server **without root, SELinux enforcing**, vs stock CPU llama.cpp (Q4_0):

| prompt | engine | time to first token | prompt t/s | generation t/s |
|---|---|---|---|---|
| 628 tokens | stock CPU | 17.0 s | 37.4 | 25.4 |
| 628 tokens | **NPU** | **3.1 s** | **211.1** | 17.7 |
| 4,136 tokens | stock CPU | 49.6 s | 83.8 | 0.6 * |
| 4,136 tokens | **NPU** | **19.6 s** | **211.5** | **13.7** |
| 32,110 tokens | stock CPU | 1306.9 s | 24.6 | 0.8 * |
| 32,110 tokens | **NPU** | **793.7 s** | **40.5** | **5.5** |

\* the CPU throttles after 1–2 minutes flat out; a cool CPU burst decodes faster than the NPU (tg32 35.1 t/s), so short
generation still favors the CPU — the NPU wins prompts, long runs, CPU load and energy.

**LFM2.5-8B-A1B one-call engine** (2026-12, standalone C engine + OpenAI server, `models/lfm2_onecall` in the runtime repo;
programs in the Hugging Face repo `LFM2.5-8B-A1B-Tensor_G6`, folder `onecall/`): the whole token runs as one chain of 47 NPU
calls with no CPU work between them, prompts are prefilled in batches, and context past 4,096 tokens is attention segments
merged on the NPU, up to 131,072 tokens. Same GGUF as the llama.cpp path, both run as root here:

| | one-call engine | llama.cpp + NPU backend |
|---|---|---|
| decode, short context | **30.8–33.6 t/s** | 11.5–11.6 t/s |
| 897-token prompt | **739 t/s** | 268 t/s |
| first 33.9k-token prompt | **88.9 s** | 232 s |
| decode at 34k / 66k / 104k tokens of context | **21.8 / 17.3 / 13.8 t/s** | 7–9 / 6.2 / 4.3 t/s |

That closes most of the gap to a cool CPU decode burst (35.1 t/s) without the CPU's throttling. Attention matches float
attention to cosine ≥ 0.99986 out to 122k tokens; scores on a 22-prompt behaviour suite and on agent tool-call tests are the
same as the llama.cpp path's.

**Any GGUF through int4 tiles** (one NPU call per matmul; packed on the phone, no compiler per model), Llama-3.2-3B vs stock CPU
Q4_0, 822-token prompt + 1,536 generated tokens, alternating runs, energy from the phone's power-rail counters:

| | NPU (one call per layer, "chained") | CPU Q4_0 |
|---|---|---|
| prompt | **212–229 t/s** | 96–100 t/s |
| generation, average | **9.7–12.1 t/s** | 6.7–7.3 t/s |
| energy per generated token, whole phone | **0.54–0.59 J** | 0.78–0.89 J |
| peak SoC temperature | **54–57 °C** | 59–60 °C |

Llama-3.2-1B chained: 27.5–32.0 t/s. Attention on the NPU: a 16k-token prompt prefills in 87 s vs 232 s with CPU attention.

**Bonsai-27B (1-bit) end to end on the NPU:** 3.76 GB of weights at ~1.17 bits/weight, logits match llama.cpp (cos ≥ 0.99997,
identical greedy text), 4.88 tok/s decode.

## Image generation
- Stable Diffusion 1.5 + Hyper-SD 4-step: **~3.8 s per 512×512 image** (2.7 s with TAESD); the UNet went from 2,217 to 638 ms per
  pass once the export's all-zero 4096×4096 attention mask (which falls off chip) was removed and attention was chunked.
- An int8 build of the 7B Qwen-Image-2.1-Turbo diffusion transformer: **~40 s per 512×512 image** on a cool phone (all 32
  blocks + VAE on the NPU, the 8B text encoder on the CPU for that figure). The text encoder also runs on the NPU (int8 tiles,
  same accuracy as the CPU Q4_0 encoder, cos 0.998 between them); in a blind prompt-adherence test (sign text, object counts) the
  Q4_0 encoder matched the float one.
- Runners: `apps/imggen` in the runtime repo.

## Compile on the phone
[`ccf-compiler/`](ccf-compiler/): a driver for the compiler that ships on the phone (`libedgetpu_tflite_compiler.so`) that needs
**no root and no patching** (it only calls the library's exported functions and redirects its cache directory). f32 / int8
programs run; for packed int4 / int2 the compiler has to be switched to its `V_2_0` stack ([`ccf-compiler/V2_STACK.md`](ccf-compiler/V2_STACK.md)). How the G6 differs from the G3 / G4 (program
format, transports, the EdgeTPU allowlist): [`../g4-pixel/PORTING_TENSOR_GENS.md`](../g4-pixel/PORTING_TENSOR_GENS.md).

## What this adds to the picture
The G2/G3 measurements in this repository (NPU ≈ CPU for one FFN block, bandwidth-bound) hold for that setup. On the G6 the NPU
streams int4 weights fast enough, and avoids the CPU's thermal throttling, so prompt processing was 1.6–5.6× faster in the tests above, long generations
are faster, and the CPU is mostly idle — while a short, cool decode burst can still be faster on the CPU. The NPU also kept
working alongside Google Camera (photo + video during generation, NNAPI still functional, no NPU errors).
