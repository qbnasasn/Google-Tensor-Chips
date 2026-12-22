# Packed int4 / int2 and 4096-wide attention from the phone's own compiler (V_2_0 stack)

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Write-up only: no patched binary or patching tool is
> included. Everything below was confirmed on one Pixel 11 Pro XL, build CP4A.261205.008.B2, 2026-12-19; anything that did not
> work is left out.

## Why

The phone's compiler (`libedgetpu_tflite_compiler.so`, driven as in [`README.md`](README.md)) takes its settings as a small
serialized options message. Read from the library:

- Field 3 of that message picks the chip config; the value used on device (26) also **forces the compiler stack to `V_1_0`**.
- No field of the message can carry a full `CompilerOptions`, so nothing can be passed in to change that.
- The library embeds 9 default `CompilerOptions` (a table of contents at library offset `0x536a3e0`). The stack picks the base set;
  only under `V_2_0` is an extra per-optimization-level overlay applied.

On `V_1_0`:
- **int4 / int2 programs** carry none of the 16 per-tile records that the runnable packed programs from Google's Tensor SDK carry
  (in our November tests they failed on the NPU with firmware error 10).
- **Attention at a 4096-token cache** does not compile ("Sharding failed: Invalid shards"); 512 does.

`V_2_0` is the newer stack (LISA) that is already present in the same library. Selecting it fixes both.

## How (build CP4A.261205.008.B2 only)

| | |
|---|---|
| Android build | CP4A.261205.008.B2 (Pixel 11 Pro XL, kodiak) |
| `libedgetpu_tflite_compiler.so` size | 89,837,384 bytes |
| SHA-256 | `b76368d10fce6485f24198615f1da957cd55244cd1cc7ae09f7364d6e3e3b647` |

All changes are made **in memory** after `dlopen`, in the process that calls the compiler; the file on `/vendor` is never
touched. Offsets are from the library's load address. Check the original 32-bit word before writing and refuse on any mismatch;
for code, make the page writable (`mprotect`), write, clear the instruction cache (`__builtin___clear_cache`), restore the
protection.

1. **Select `V_2_0`:** at `+0xb79e7c` replace `0x52800029` (`mov w9, #1`) with `0x52800069` (`mov w9, #3`). This is where the chip
   config sets the stack.
2. **Let LISA use its defaults:** the on-device entry never fills in LISA's compiler options, so step 1 alone aborts
   (`file.cc:47 ValueOrDie`). Either
   - patch the options check at `+0x263f438`: `0x36000048` (`tbz`) → `0xd503201f` (`nop`), or
   - call the LISA context getter at `+0x263f3c8` (first word `0xa9bf4ffe`) and set byte `+0x400` of the returned context to 1
     ("options present").

   The two give byte-identical programs (checked on the int2 layer below).
3. **Redirect `/tmp/`:** on `V_2_0` the compiler writes scratch files under `/tmp/`, which apps cannot write on Android. Redirect it
   to a private directory, the same way the driver here redirects `/data/vendor/edgetpu/`.
4. **Only for the 4096 attention:** turn off LISA's spill/fill optimization. Replace the embedded, empty optimization-level-1
   overlay (id `1743823475` in the table of contents) with the 6-byte `CompilerOptions` `ea 10 03 90 04 00`
   (= field 269 `{ field 66 enable_spill_fill_optimization: false }`). Without it this block ends with `_exit(1)` (a pure-virtual
   stub reached from the spill/fill pass).

## Confirmed results

| test | stock (`V_1_0`) | `V_2_0` | on the G6 NPU |
|---|---|---|---|
| int4 FC 256×256 (steps 1–3) | 0 per-tile records | weights packed 4-bit (32,768 bytes), **16 per-tile records** | **runs, cos 0.99999998 vs CPU** |
| int2 FC 256×256 (steps 1–3) | 0 per-tile records | weights packed 2-bit (16,384 bytes), **16 per-tile records** | **runs, cos 0.99999998 vs CPU** |
| Gemma3-1B prefill attention block, cache 4096, fp32 (steps 1–4, getter variant of step 2) | "Invalid shards" | compiles, 2,548,416 bytes | **runs, 14.1 ms per call**; layer output cos 0.99999996; attention term cos 0.998894, the same error level as the stock compiler's 512-wide block (0.998869) |

Controls that the int4 / int2 results are real: int2 weights all set to one code give exactly `y = −Σx`; an int4 program with half its
weight bytes corrupted drops to cos 0.019. The records are the 4-byte pattern `10 9f cf 09`, 352 bytes apart, with width words
`0x9042` (int4) and `0x8812` (int2). The programs were run with the direct path (`libedgetpu_util.so`), [`../ACCESS.md`](../ACCESS.md).

## Not covered here

Other offsets, other builds, other layer types and whole models were not confirmed with this method, so they are not described.
On a different build the offsets above will not match: the checks in step 1 should stop you.
