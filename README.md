# Google Tensor Chips — DarWINN NPU Access

Direct-access tooling for the **Google Tensor NPU** (DarWINN), reverse-engineered across three
generations: **Tensor G2** (Pixel 7, codename Janeiro), **Tensor G3** (Pixel 8, codename Rio) and
**Tensor G4** (Pixel 9 Pro XL, codename komodo — community-contributed).

## Why this exists

I was trying to get **LLM inference running on the phone** and wanted to use the Tensor NPU to
speed it up. To do that I had to reverse-engineer how the NPU is actually driven, since it has no
public API — only Google Camera and signed system services are allowed to use it.

Along the way I learned the NPU **doesn't help with LLMs**, on either generation:
language-model decoding is memory-bandwidth-bound, and the NPU shares the same memory bus as the
CPU, so it ends up no faster (~1.81 ms/block NPU vs ~1.57 ms CPU on G2; ~2.01 ms vs ~1.66 ms on
G3, for a real transformer FFN block). For my own use case that was a dead end on both chips — the
LLM runs better on the CPU.

The G4 work (contributed by [Thr45hx](https://github.com/Thr45hx)) goes further on access: it
compiles custom graphs to the NPU ahead of time and dispatches int4/int2/ternary weights on it. That
doesn't change the verdict — it shows sub-byte graphs *compile and run* on the NPU, not that they
produce coherent output or beat the CPU. For LLMs, the CPU is still the place to run them.

But the access tooling itself works, and the NPU **is** a strong accelerator for the workloads it
was built for (vision / CNN models, where the weights fit on-chip). It didn't serve my project, but
others doing on-device vision or NPU research might find it useful — so I'm releasing it under MITNC-1.0.

## What's here

| Folder | What's there | Root required? |
|---|---|---|
| [`on-device-llm/`](on-device-llm/) | The actual LLM serving setup (llama.cpp + Qwen2.5-1.5B) that the NPU work below was trying to accelerate. Measured tokens/sec on both phones. | **No** |
| [`g2-pixel7/`](g2-pixel7/) | Tensor G2 (Pixel 7, Janeiro) NPU access — full SDK, standalone C++ runner, custom model execution, bidirectional proof. The original reverse-engineering work. | Yes |
| [`g3-pixel8/`](g3-pixel8/) | Tensor G3 (Pixel 8, Rio) NPU access — bidirectional proof ported to G3's different (handle-based) Buffer API, plus the re-measured FFN bandwidth verdict. | Yes |
| [`g4-pixel/`](g4-pixel/) | Tensor G4 (Pixel 9 Pro XL, komodo) NPU access — on-device AOT compile to DGC0, raw VII ioctl dispatch, sub-byte weight packing, the ~60 s compile-wall workaround. Community-contributed; not verified by the maintainer. | Yes |
| [`g6-pixel11/`](g6-pixel11/) | Tensor G6 (Pixel 11 Pro XL, santafe) — whole models on the NPU from C: LFM2.5 / Llama / Bonsai-27B LLMs through llama.cpp, Stable Diffusion and Qwen-Image image generation. Community-contributed; not verified by the maintainer. | No for the Tachyon path (SELinux enforcing); root for the direct one |

If you just want a local LLM running on your phone, start with `on-device-llm/` — it's the
useful, no-root part. The `g2-pixel7/`/`g3-pixel8/`/`g4-pixel/` folders are for people curious about *why*
the NPU isn't used and how the locked hardware was accessed anyway.

The two chips' NPUs expose the **same DarWINN API v2 surface** (`AddInput`/`AddOutput`/`Submit`)
but differ in one important way: G2 hands back a raw tensor pointer, while G3 wraps tensors in an
opaque `Buffer*` handle that must be accessed through its own `SizeBytes`/`MapToHost`/`FlushCache`
API. See [`g3-pixel8/README_DEMO.md`](g3-pixel8/README_DEMO.md) for what that changes in practice.

## What I found, in short

- The NPU can be driven directly from a rooted device, at the same privilege as the Camera app —
  on G2 and G3, and (per the G4 contribution) on G4, including AOT-compiled custom graphs.
- **Custom models run on it** (demonstrated on G2): int8 weights, uint8 I/O, **per-tensor**
  quantization → loadable via the `google-edgetpu` NNAPI accelerator (per-channel weights get
  rejected).
- **It's a compute accelerator, not a memory one.** Great for vision/CNN (weights fit the on-chip
  SRAM). No help for LLM decode (bandwidth-bound, shares the LPDDR5 bus with the CPU) — measured
  on G2 and G3; nothing in the G4 work changes that. LLMs belong on the CPU.

## Update 2026-12 (contributor: [Thr45hx](https://github.com/Thr45hx)) — LLMs on the NPU, Tensor G4 and G6

Not the maintainer's measurements and not reproduced by them; methods and caveats are in the linked pages.

- **Tensor G4 (Pixel 9 Pro XL):** LFM2.5-8B-A1B (8B MoE) runs with every matmul and attention on the NPU and is coherent
  (output cos ≥ 0.998 vs the CPU path), through a raw runtime with no vendor libraries. Prompts 97.5 vs 80 tok/s for CPU Q4_0;
  a sustained 4,000-token stream takes 360 s vs 899 s (the CPU throttles, BIG cores 91 °C vs ≤ 40 °C). A short cool decode burst
  is still faster on the CPU (22.7 vs 12.9 tok/s). → [`g4-pixel/LLM_ON_NPU.md`](g4-pixel/LLM_ON_NPU.md)
- **Tensor G6 (Pixel 11 Pro XL):** LFM2.5 through llama.cpp with **no root, SELinux enforcing**: 211 vs 37–84 prompt tok/s, and
  at a 4,136-token prompt 13.7 vs 0.6 generation tok/s (CPU throttled); a standalone one-call engine (root) decodes LFM2.5 at
  30.8–33.6 tok/s (whole token = one chain of 47 NPU calls) with up to 131k tokens of context; Llama-3.2-3B 9.7–12.1 vs 6.7–7.3 tok/s average generation
  at 0.54–0.59 vs 0.78–0.89 J per token; Bonsai-27B (1-bit) end to end at 4.88 tok/s; Stable Diffusion 1.5 at ~3.8 s per image.
  → [`g6-pixel11/`](g6-pixel11/)
- **Porting across generations (G3 → G6):** what stays the same between chips (vendor API, container), what changes (program
  format, compile targets, transports, the G6 allowlist) and an on-device G6 compile without root or patching
  → [`g4-pixel/PORTING_TENSOR_GENS.md`](g4-pixel/PORTING_TENSOR_GENS.md), [`g6-pixel11/ccf-compiler/`](g6-pixel11/ccf-compiler/)

The bandwidth result above (one FFN block, G2/G3: NPU ≈ CPU) still describes a single cool block; with int4 weights, whole-model
dispatch and the CPU's thermal throttling in the picture, the G4 and G6 NPUs come out ahead on prompts, long generations and
energy, while short cool decode bursts can still favor the CPU.

## Environment

`on-device-llm/` needs nothing but Termux — no root. The NPU folders need a Magisk-rooted
Pixel 7 (Tensor G2), Pixel 8 (Tensor G3) or Pixel 9 Pro XL (Tensor G4, Android 17) · Android 14/16/17 · Frida 17.x · target process
`com.google.android.GoogleCamera` · `libedgetpu_util.so` — device-owner access to your own
hardware, for research and learning.

## License

[MITNC-1.0](LICENSE). Shared as-is, no warranty, in case it helps someone.
