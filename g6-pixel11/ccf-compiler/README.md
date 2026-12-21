# On-device AOT compile on Tensor G6 — no root, no patching

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Measured on one Pixel 11 Pro XL (Tensor G6),
> Android 17 build CP4A.261205.008.B2.

`ccf_compile_nr` turns a `.tflite` into a **DGC0** (the compiled program the NPU runs) with the compiler that already ships on
the phone, `libedgetpu_tflite_compiler.so`. It is the G6 counterpart of [`../../g4-pixel/ccf-compiler/`](../../g4-pixel/ccf-compiler/),
with two differences:

- **No in-memory patching and no offsets.** It only calls the compiler's exported C functions (`CompileTfliteFlatbuffer`,
  `LibEdgetpuTfliteCompilerFree`), so it is not tied to one build of the library.
- **No root.** The compiler writes its output into `/data/vendor/edgetpu/cache/` (owned by `system`, mode 0770); that was the only
  reason a compile needed root. This driver exports its own `open`/`fopen`/`stat`/`statfs`/`access`/`mkdir`/`mkstemp`/
  `opendir`/`unlink`/`rename` (the compiler binds to them because the executable is linked with `--export-dynamic`) and
  redirects that directory to a fresh work directory per compile, removed at exit.

The compiler library itself is **not in this repo** (it is Google's). Load it from your own device or from your device's
factory image.

## Build and run

```sh
clang -O2 -Wall -Wl,--export-dynamic -o ccf_compile_nr ccf_compile_nr.c -ldl
LD_LIBRARY_PATH=/vendor/lib64:/system/lib64 ./ccf_compile_nr model.tflite model.dgc0 [workdir]
```

- `CCF_LIB=<path>` loads the compiler from another path (a private copy; see SELinux below).
- `CCF_PROP_<name, dots as underscores>=value` overrides a system property the compiler reads; `CCF_PROP_LOG=1` lists them.
- A fresh work directory per compile also avoids a trap in the stock compiler: it names its cache file
  `<model id>_<uid>`, and with an empty model id every compile by one user maps to the same file, so a second model can
  silently get the first model's program.

## Verified (2026-11-07, re-checked 2026-12-21)

- Same output as a root compile: the same models compiled by root, by the shell user (uid 2000) and by an app uid give
  byte-identical DGC0s, also when the compiler is loaded from a private copy.
- 2026-12-21 on build CP4A.261205.008.B2: a selfie-segmentation model (1,396,992-byte DGC0) and a 512×512 fully-connected model
  (1,182,912 bytes) compile byte-identically with this file and with the build used for the 2026-11-07 measurements.

## What it does not do (yet)

- **Sub-byte weights:** with the compiler's default stack, int4 / int2 programs compile but did not run on the G6 NPU in our
  November tests (firmware error 10). f32 and int8 programs run. Forcing the compiler's newer `V_2_0` stack in memory makes packed
  int4 / int2 programs that run: see [`V2_STACK.md`](V2_STACK.md) (write-up only; this driver does not do it).
- **Running the program:** this only compiles. To run a DGC0 see the runtime linked from [`../README.md`](../README.md)
  (`split_dgc0.py` turns a compiled program into the pieces the G6 loader takes).

## SELinux

With SELinux enforcing (stock policy), apps and the shell user cannot open files labelled `vendor_file`, which is the label of
the compiler library. So an app has to load its own copy (for example from its APK's native library directory, via `CCF_LIB`).
The compiler needs only libc, libm, libdl and liblog, and compiling needs no NPU device, no service and no allowlist entry.
