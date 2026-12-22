# What a compiled Tensor G6 program looks like

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Measured on programs from Google's Tensor SDK
> (beta, v2.1) and from the phone's own compiler. Deeper notes: `docs/CROSSGEN.md`, `docs/re/DGC0_CROSSGEN.md` and
> `docs/re/g6-dgc0-walker-structure.md` in https://github.com/xThr45hx-npu/pixel-tensor-npu.

## The container

Every Tensor generation runs a **DGC0** container with a DWS0 graph inside (an offload op plus a barrier). On the G6 the chip tag
is `santafe_a0` and the DGC0 version is **7** (G3/G4: `rio_a0`, version 5; G5: `buenos_b0`, version 6).

The G4 puts weights and instructions inline in one blob. The G6 **externalizes** them. The same 3-op model, compiled with the
same SDK [measured]:

| target | pieces |
|---|---|
| Tensor_G4 | one DGC0, 128,832 bytes |
| Tensor_G6 | `desc.bin` 8,192 (descriptor) + `p0` 217,600 (**DIVE control image**) + `p1` 114,944 (**weights + scales**) + `p2` 14,080 (**instruction stream**) |

In a compiled `.tflite` the pieces are the `darwinn_external_parameter_0/1/2` tensors of one custom op; `split_dgc0.py`
(runtime repo, `tools/aot/`) splits them out. The runtime registers them with `RegisterGraphWithExternalParameter` and can swap
`p1` (`Graph_SetExternalParameter`), which is how one compiled shape serves many weight sets.

## DIVE

New on G5/G6: every program carries `dive_model_info` and a `dive_scratch_N` buffer, and blocks with control logic (drafters,
vision/audio adapters) carry VM IR plus an interpreter group. DIVE is the NPU's RISC-V control side: `p0` is its image. We have
patched `p0` (control code) and the patched programs run, through both the direct path and Tachyon; the control core has
single-precision float and 512-bit vectors and traps on double precision.

## Weights in `p1`

- The layout is per MXU generation, so weight packers are per target. On G6 the DIVE side does not touch the weights; they
  stream to the MXU. Our packers write `p1` byte-identically to the compiler's own layout (runtime repo, `core/`).
- **Sub-byte:** the SDK's packed int4 / int2 programs carry 16 per-tile records and run. With its default stack the phone's own
  compiler emits int4 / int2 programs with none of those records; they are packed fixed-width (a 95 %-constant weight matrix gives
  the same size as a random one) and failed on the NPU with firmware error 10 (`ABORTED`) in our November tests. Forced onto its
  `V_2_0` stack, the same compiler emits the 16 records and the programs run (cos 0.99999998):
  [`ccf-compiler/V2_STACK.md`](ccf-compiler/V2_STACK.md).
- Weights can be compressed: the Bonsai-27B programs hold 1-bit weights with Huffman-compressed parameters (~1.17 bits per
  weight including fp16 scales), output bit-identical to the uncompressed program.

## Tools (runtime repo)

- `tools/aot/split_dgc0.py`: compiled `.tflite` → `desc.bin` + `p0..pN` + `io.txt` (I/O in op order).
- `tools/dgc0/`: DGC0 walker, header survey across generations, sub-byte weight packer.
- [`ccf-compiler/`](ccf-compiler/) in this folder: `.tflite` → raw DGC0 on the phone.
