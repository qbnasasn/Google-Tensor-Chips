# A coherent LLM on the Tensor G4 NPU (Pixel 9 Pro XL) — 2026-11-20/21

**Status: community-contributed (Thr45hx), not verified by the maintainer.** Measured by the contributor on a Pixel 9 Pro XL
(Android 17, rooted). How to reproduce: the last section.

Since the October contribution in this folder, LFM2.5-8B-A1B (Liquid AI's 8B mixture-of-experts, 1B active) runs with **every
weight matmul and attention on the G4 NPU**, producing coherent text:

| | NPU | CPU only (stock Q4_0, 4 threads) |
|---|---|---|
| decode, short run | 12.9 tok/s (77 ms/token) | 22.7 tok/s (cool burst) |
| prompt | **97.5 tok/s** (later builds 112–142) | 80 tok/s |
| sustained 4,000-token stream | **360 s, flat 11.2 tok/s, BIG cores ≤ 40 °C** | 899 s, throttles at ~11 min (last 100 tokens at 0.52 tok/s), BIG 91 °C |
| CPU work | ~1/8 of the CPU path per token | 4 cores flat out |

- **Coherence / accuracy:** output cosine vs the CPU path ≥ 0.998; KL divergence of the NPU dense path vs a BF16-dense
  reference 0.271 — lower than stock CPU Q4_0's 0.285 on the same test (wikitext, 4 × 512 tokens).
- **What runs where:** dense layers as int4 + Hadamard rotation, all MoE experts as one fused NPU program each (gate|up, SwiGLU,
  rotation, down), the 128k-vocab head in 16 slices, attention from an fp16 copy of the KV cache in NPU memory (chunk programs for
  decode and 16-token prompt blocks). The CPU runs norms, the short convolutions, the router and glue on one pinned thread.
- **So, about "the NPU doesn't help with LLMs":** for a short cool burst the CPU still wins decode. But prompts are faster on the
  NPU, and anything long-running is 2.5× faster because the CPU throttles and the NPU does not. Bandwidth was not the limit it
  looked like: with its clock floors raised (NPU devfreq + DRAM, plus a firmware wake lock) the G4 NPU streams weights at
  ~23 GB/s (a 6144×2048 bf16 matmul in 0.99 ms; the same shape in int4 0.44 ms); at the default governor settings it ran
  2.5–6× slower, which is what an unpinned measurement sees.

## How it is driven: no vendor libraries at all
`libnpu_g4` talks to `/dev/edgetpu` with raw ioctls and firmware "VII" commands, building the descriptor FlatBuffers itself (see
[`VII_AND_IOCTL.md`](VII_AND_IOCTL.md) for the command set). Checked against the vendor library: 10 compiled programs give
byte-identical outputs, 30/30 descriptors byte-identical to captures. Runtime facts that mattered: ~158 loaded graphs per client
(an unload command frees slots), zero-copy parameter swaps (one loaded program, many weight buffers: how 2,112 expert matrices
run), queued submission (~14 commands deep), and pinning the driver thread to the big core.

The NPU programs are compiled **on the phone**: Google's beta Tensor SDK (x86-64) runs under FEX-Emu in Termux; parameter
layouts were measured on the NPU with one-hot sweeps rather than assumed.

## Code, models, reproduce
- Runtime + llama.cpp backend (`ggml-g4npu`): https://github.com/xThr45hx-npu/pixel-tensor-npu (`g4/`).
- GGUF (Hugging Face): [`xThr45hx/LFM2.5-8B-A1B-Tensor_G4`](https://huggingface.co/xThr45hx/LFM2.5-8B-A1B-Tensor_G4) — the card
  states, per file, when it was last verified on a Pixel 9. The G4 NPU program set (`Tensor_G4-NPU-kernels`) is to be published
  next to it.
- Run (root): llama.cpp built with the backend, `G4NPU_KERNELS=<kernel set> G4NPU_EXPERTS=rot llama-server -m <gguf> -t 1 -tb 4
  --no-repack -ctk q8_0 -ctv q8_0` (details on the model card).
