# Tensor G6 NPU: error codes and numeric traps

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Observations on specific programs and models
> (Pixel 11 Pro XL, programs from Google's Tensor SDK beta v2.1 unless noted), not general limits of the chip.

## "error code N" is an absl status code

Every "error code N" / "code N" from the Tensor NPU stack (LiteRT compiler plugin, `libedgetpu_client`, the on-device compiler,
the SDK, dispatch) is an **`absl::StatusCode`**, the standard gRPC numbering, not an EdgeTPU-specific enum.
`/vendor/lib64/libedgetpu_client.google.so` carries the absl status names, and its message format is
`Compile failed, error code %d, message: %s` with the raw status code.

| code | name | what it meant for us |
|---|---|---|
| 16 | UNAUTHENTICATED | the app is not on the EdgeTPU allowlist ("Current application should not be allowed to access EdgeTPU"). A gate, see [`ACCESS.md`](ACCESS.md) |
| 10 | ABORTED | the NPU run was aborted: a firmware watchdog hang (one huge prefill program), or a sub-byte program from the phone's own compiler ([`PROGRAM_FORMAT.md`](PROGRAM_FORMAT.md)) |
| 13 | INTERNAL | opaque compiler failure (the SDK often gives no message: compile the same `.tflite` with the on-device compiler, [`ccf-compiler/`](ccf-compiler/), which prints the real reason); also "CreateVirtualDevice: code 13 … Failed to open device fd from EdgeTPU service" = no allowlist entry |
| 3 | INVALID_ARGUMENT | bad graph or shape for the compiler |
| 8 | RESOURCE_EXHAUSTED | "Whole model doesn't fit" |
| 12 | UNIMPLEMENTED | "… not yet supported" from the compiler |
| 14 | UNAVAILABLE | a service is down |

Firmware power-state error: per-request device power states 31 and 33 return firmware error 3 ([`POWER_AND_CLOCKS.md`](POWER_AND_CLOCKS.md)).

## Numeric traps

- **fp16 with flush-to-zero.** Float programs compute in fp16 and values below 2^-14 are flushed. Examples:
  - an attention row sum came out 1.072 instead of 1.178 (a CPU run with fp16 flush-to-zero gave 1.073). Fix that worked: shift
    the exponent (`exp(s - m + 8)`) and scale the matmul output back by 2^-14 through the quantization scale;
  - RMSNorm on real Llama-3.2-1B hidden states: every `x²/2048` term underflowed (|x| max ~0.1) and `eps = 1e-5` is below 2^-14
    too. It looked fine on random inputs and was wrong on real ones (cos 0.20). Fix: pre-scale by `4/max|x|` and fold the scale
    back into the `rsqrt` term (cos 0.9999999 vs CPU). **Test NPU graphs on real activations, not random data.**
- **fp16 overflow.** On "massive activation" tokens (Qwen3-VL-8B, layer 6 FFN down, token 0, true value 12,890) the accumulation
  overflowed before the int4 row scale, and the NaN spread to every token through attention. Fix: a power-of-two per-token
  pre-scale plus a re-run of non-finite rows. Expect it on Qwen-family models run through float NPU programs.
- **Attention masks.** A mask fill of −30000 gave NaN when every cell was masked (position 0 of a fresh KV mirror); −1000 stays
  finite and still suppresses masked cells. One NaN at the first token poisons every later token.
- **Never write CPU results into a buffer the NPU writes.** Dirty cache lines get written back over the next NPU output (seen as
  outputs drifting from call to call). Keep CPU-written inputs and NPU outputs in separate buffers, and flush after a CPU
  `memset`. After that change, runs were bit-identical. `libnpu_g6` has `G6_GUARD=1` (NPU output buffers read-only for the CPU;
  a stray write faults) for tests.
