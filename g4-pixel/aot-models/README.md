# AOT-compiled DGC0 graph containers

**DGC0** = DarWINN Graph Container — the ahead-of-time compiled artifact the NPU actually runs,
produced by the on-device compiler in [`../ccf-compiler/`](../ccf-compiler/) and packed sub-byte with
[`../ternary-packer/`](../ternary-packer/). The dispatch stack (Tachyon / `VII_COMMAND`, see
[`../VII_AND_IOCTL.md`](../VII_AND_IOCTL.md)) just loads and submits it — no per-run compile.

## Sub-byte on the NPU — the point

The top-level README treats the NPU as useful for vision/CNN only. These DGC0s show the **compile +
dispatch** path for something else entirely: transformer graphs quantized to **int4 / int2 /
ternary**, AOT-compiled to DGC0 and dispatched via `VII_COMMAND`. NNAPI can't even express a weight
below int8 (it's an API-level operand-type limit); this path compiles sub-byte **straight to
silicon**, no int8 ceiling.

> **Scope:** this folder and the collection below are about the **compile + dispatch capability** — getting sub-byte graphs
> onto the NPU and running. Output quality is a separate claim, per model: int4 is coherent on the G4 NPU (Gemma3-1B int4 +
> Hadamard, verified; see [`../README_DEMO.md`](../README_DEMO.md)); int2 / ternary is not coherent yet. The int2 Bonsai DGC0s
> and the Gemma3 layer-island DGC0s (built from a wrong export) were removed from the contributor's Hugging Face repo on
> 2026-12-21 as misleading; a whole Gemma3-1B compiled on the phone from a correct export has since run coherently with every
> graph node of prefill and decode on the NPU, on the Tensor G6 (see [`../PORTING_TENSOR_GENS.md`](../PORTING_TENSOR_GENS.md)).

## The collection — toy models of every op × quant

The useful, systematic version of this is a **micro-benchmark suite**: one isolated single-op DGC0
per `(op, dtype, shape)` — Conv / DepthwiseConv / FullyConnected / MatMul / Softmax / Add / … across
int8 / int4 / int2 / fp16, per-tensor vs per-channel, shapes swept by stride — each AOT-compiled and
profiled on-device. That turns the compiler + hardware from a black box into an **empirical
micro-architectural map** (op-coverage, fusion patterns, tiling/alignment rules, a real roofline).

Compiled G4 DGC0 artifacts are not hosted in this repo.

> **Third-party, unverified:** the contributor has published DGC0 artifacts at
> https://huggingface.co/xThr45hx/G4_DGCO (since 2026-12-21: EmbeddingGemma-300M and the toy-op set only). They are not hosted, built or checked by the
> maintainer of this repo, and the source models and device build that produced them are not
> documented here. Treat them as untrusted binaries; prefer compiling your own with the steps
> below.

## Reproduce

1. Quantize + pack sub-byte with [`../ternary-packer/`](../ternary-packer/).
2. AOT-compile each subgraph to a DGC0 with [`../ccf-compiler/`](../ccf-compiler/).
3. Bundle + dispatch via the DarWINN stack (`VII_COMMAND`).
