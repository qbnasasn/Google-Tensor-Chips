# DarWINN NPU — Tensor G4 (Pixel)

**Device**: Google Pixel · Tensor **G4** SoC · DarWINN NPU · Android, Magisk root

> **Status: community-contributed, not verified by the maintainer.** The maintainer has no Tensor G4
> device and has not reproduced any result in this folder. Numbers below (e.g. the 99 s → 4.8 s
> compile time, the 64/64 packer validation) are the contributor's own measurements.
> How to re-check them:
> - **Compile-cache timing:** see [`NNAPI_60S_WALL.md`](NNAPI_60S_WALL.md) — time a cold compile
>   with `/data/vendor/edgetpu/cache` cleared, then a warm one.
> - **Packer 64/64:** run [`ternary-packer/zout_emitter.py`](ternary-packer/) per its README.
> - **Target build:** see [`ccf-compiler/README.md`](ccf-compiler/README.md#target-build--read-before-running).

Where [`../g2-pixel7/`](../g2-pixel7/) and [`../g3-pixel8/`](../g3-pixel8/) reverse-engineered
*read/write access* to the NPU while Google Camera drove it, this folder goes further: **driving the
NPU directly, compiling custom graphs to it ahead-of-time, and dispatching sub-byte-quantized graphs
on it** — the parts the top-level README calls a dead end for anything but vision.

> ## ⚠️ Read this first — what is and isn't claimed
> This folder is about getting graphs to **compile and dispatch on the NPU**: the compiler path, the VII ioctl/dispatch
> mechanism, sub-byte weight packing, and the compile cache that beats the ~60 s wall. "Compiles + dispatches on the NPU" and
> "generates coherent text" are separate claims. Status of each (corrected 2026-12; an earlier version of this note said
> coherence was unsolved across the board, which over-generalized one experiment):
>
> - **int4 on the G4 NPU: coherent.** Gemma3-1B-it with int4 + Hadamard rotation, AOT-compiled with Google's Tensor SDK (beta),
>   is verified on a Pixel 9 Pro XL, and the same program on a Pixel 8 Pro (G3) by a third party
>   ([litert-community/Gemma3-1B-IT-Tensor-NPU](https://huggingface.co/litert-community/Gemma3-1B-IT-Tensor-NPU), with the
>   recipe, the rank-2 FC surgery and the scripts). LFM2.5-8B-A1B with int4 experts is coherent through a raw runtime (below).
>   EmbeddingGemma-300M on the G4 NPU: cosine 0.9946 vs the CPU reference.
> - **A whole genai model compiled on the phone, no PC and no beta SDK: compiles and dispatches; coherence not verified yet.**
>   A custom LiteRT-LM CLI built for Termux on the G4, with the JIT compiler plugin, compiled Gemma3-1B in layer islands behind two NPU dispatch custom ops
>   (op 0 prefill, op 1 decode); the programs were captured from the compile cache as DGC0s and wrapped back into a
>   `.litertlm`, which loaded and ran on the NPU. Its output was word salad, later traced to a wrong Gemma3 export rather than
>   the compile or dispatch path. It has not been re-run on the G4 with a known-good export, and those island DGC0s were removed
>   from the Hugging Face repo (2026-12-21). On the **Tensor G6** the same kind of on-device compile, from a correct export with
>   Google's stock JIT compiler plugin, ran coherently with prefill 228/228 and decode 219/219 graph nodes on the NPU, as the shell
>   user without root (2026-12-19/21) — see [`PORTING_TENSOR_GENS.md`](PORTING_TENSOR_GENS.md).
> - **int2 / ternary** (`ternary-packer/` output): compiles and dispatches; not coherent yet (the Bonsai int2 DGC0s were removed
>   from the Hugging Face repo on 2026-12-21).
> - The on-device compiler driver (`ccf-compiler/`) emits unpacked (no sub-byte packing), single-subgraph programs;
>   multi-subgraph models came from the island + dispatch-op chain above.

> ## Update 2026-12 (contributor): a coherent LLM now runs on the G4 NPU
> LFM2.5-8B-A1B runs with every weight matmul and attention on the G4 NPU and generates coherent text (output cosine vs the CPU
> path ≥ 0.998; KL divergence below stock CPU Q4_0), with int4 weights, through a raw runtime that uses no vendor libraries — see
> [`LLM_ON_NPU.md`](LLM_ON_NPU.md).

## What's here

| Path | What it is |
|------|-----------|
| [`LLM_ON_NPU.md`](LLM_ON_NPU.md) | **2026-12:** LFM2.5-8B-A1B fully on the G4 NPU — coherent, 97.5 tok/s prompts, 2.5× the CPU over a sustained 4,000-token run; raw runtime, no vendor libraries |
| [`PORTING_TENSOR_GENS.md`](PORTING_TENSOR_GENS.md) | **2026-12:** porting the compile + dispatch path across G3 → G4 → G5 → G6: what stays the same, what changes per chip, which tool covers which step |
| [`VII_AND_IOCTL.md`](VII_AND_IOCTL.md) | The raw DarWINN work-submit ioctl ("VII"), the `0xED` command set decoded — and where it actually fires |
| [`DOORS.md`](DOORS.md) | Every way into the G4 NPU: NNAPI `google-edgetpu`, the Tachyon HAL, raw VII ioctl, Frida-into-Camera |
| [`NNAPI_60S_WALL.md`](NNAPI_60S_WALL.md) | Beating the ~60s on-device compile deadline by warming the compile cache (99s → 4.8s) |
| [`ccf-compiler/`](ccf-compiler/) | On-device AOT compiler driver: turns a tflite into a DarWINN graph container (DGC0). Vendor compiler blob **not included** — see [`ccf-compiler/BLOB_INSTRUCTIONS.md`](ccf-compiler/BLOB_INSTRUCTIONS.md) |
| [`ternary-packer/`](ternary-packer/) | The sub-byte weight-tile packer (int4 / int2 / ternary), closed-form, validated 64/64 |
| [`aot-models/`](aot-models/) | Example AOT-compiled DGC0 graph containers produced by the above |
| [`scripts/`](scripts/) | `nnapi_maxpart.c` — drive the NNAPI delegate with full options (accelerator, partitions, cache) from C, no JVM |
| [`CLOUD_TPU_REFERENCE.md`](CLOUD_TPU_REFERENCE.md) | XLA on a real Cloud TPU (v6e) as a reference oracle — how it tiles+packs int4, and the exact `+8`/bit-swap bridge to the DGC0 weight format |

## The short version

- The G4 NPU is reachable **four different ways** (`DOORS.md`). NNAPI `google-edgetpu` is the
  sanctioned one, but it caps at **int8 / fp16**. The raw VII ioctl path and the AOT/DGC0 path do
  not.
- Custom graphs **compile to the NPU ahead-of-time** (`ccf-compiler/`) into DGC0 containers that the
  dispatch stack loads and runs — no per-run compile, and no int8 ceiling.
- Sub-byte weights (int4 / int2 / ternary) pack into the hardware MMA tile layout with a
  **closed-form permutation** (`ternary-packer/`) recovered from the compiler's own output and
  validated exhaustively on 8×8 blocks.
- The on-device JIT compile deadline (~60s) is beaten by **caching the compiled result and warming
  it** (`NNAPI_60S_WALL.md`): first compile 99s, every reload 4.8s.

Everything here is **device-owner research on your own hardware.** No Google proprietary binaries are
redistributed — where the vendor compiler blob is needed, instructions tell you how to copy it off
your own device.
