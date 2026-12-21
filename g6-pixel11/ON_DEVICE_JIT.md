# On-device compilation on the Tensor G6 (JIT and AOT on the phone)

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Pixel 11 Pro XL, Android 17 build
> CP4A.261205.008.B2.

Google's NPU documentation says Google Tensor has no on-device (JIT) compilation. On the G6 it works. Two routes:

## 1. LiteRT JIT: Google's stock compiler plugin [measured]

LiteRT's Google Tensor compiler plugin sends the model to the vendor's on-device compile service (`edgetpu_vendor_service`,
started on demand) through `edgetpu_app_service`, then runs the result through LiteRT dispatch.

**A/B under SELinux enforcing**, the stock `litert-samples` image-segmentation `android_jit` sample (LiteRT 2.3.0 from Maven),
rebuilt with the default accelerator set to NPU; same app in both runs, only the allowlist property differs (2026-12-20):

```
### A — stock allowlist (app not listed): compile refused -> CPU
I/litert : [compiler_plugin.cc:1069] Starting GoogleTensor Compilation for 1 subgraphs, soc_model=Unspecified
E/libedgetpu_client : Compile failed, error code 16, message: Current application should not be allowed to access EdgeTPU.
I/tflite : Replacing 172 out of 175 node(s) with delegate (TfLiteXNNPackDelegate) node, yielding 7 partitions
   (the "santafe" NPU is never powered up)

### B — vendor.edgetpu.service.allow_unlisted_app=true: compile succeeds -> NPU
W/vendor.google.edgetpu_app_service@1.0-service: ... Current application should not be allowed to access EdgeTPU.
    Proceed anyways since allow_unlisted_app is set to true.
I/init : starting service 'edgetpu_vendor_service'...           <- the on-device compiler, started for this app
   (~7.5 s compile)
I/edgetpu santafe : Powering up
I/edgetpu santafe : loaded prod firmware (1.1 962493364)
I/tflite : Replacing 1 out of 1 node(s) with delegate (DispatchDelegate) node, yielding 1 partitions
```

- Error code 16 is `absl::StatusCode::UNAUTHENTICATED`: the app is not on the EdgeTPU allowlist ([`ACCESS.md`](ACCESS.md)). It is
  a gate, not a missing capability. The app's "Accelerator: NPU" label is not proof (it shows NPU after a CPU fallback too); the
  `santafe` power-up and the DispatchDelegate line are.

**A whole LLM:** Gemma3-1B-IT (raw TFLite graphs, no pre-compiled programs) compiled on the phone by the same stock plugin,
driven by a custom LiteRT-LM command-line build for Termux, **as the shell user without root**, SELinux permissive
(2026-12-19 cold compile, 2026-12-21 warm re-run from the compile cache):

```
Replacing 228 out of 228 node(s) with delegate (DispatchDelegate) node, yielding 1 partitions for subgraph 0 (prefill_128)
Replacing 219 out of 219 node(s) with delegate (DispatchDelegate) node, yielding 1 partitions for subgraph 1 (decode)
```

The small helper graphs (embedding lookup, RoPE, masks, cache update) were kept on the CPU on purpose. Answer: "Paris is the
capital of France."; benchmark 128/128 tokens: prefill 280.9 tok/s, decode 3.05 tok/s, init 7.9 s. The warm run made 0 new
compiles. The cold compile took ~227 s; compiling and running in one process ran short of memory, so compile first, then
start a fresh process on the cache.

Gotcha: `edgetpu_vendor_service` is a lazy service (it exits when idle). A tool that only looks it up with `checkService` fails
after its first idle exit ("Failed to connect to the EdgeTPU vendor service"); `getService` / `waitForService` restart it.

## 2. Calling the on-device compiler directly [measured]

[`ccf-compiler/`](ccf-compiler/) calls the compiler library (`libedgetpu_tflite_compiler.so`) itself: no root, no service, no
allowlist, no patching. f32 and int8 programs run on the G6 NPU; with the default stack its int4 / int2 programs did not (firmware
error 10, `ABORTED`). Switching the compiler to its newer `V_2_0` stack in memory gives packed int4 / int2 programs and a 4096-wide
attention block that run: [`ccf-compiler/V2_STACK.md`](ccf-compiler/V2_STACK.md). Under enforcing an app must load its own copy of
the library (`vendor_file` is not readable for apps or shell).

How LiteRT finds the plugin, the dispatch library and the compile cache, and how to serve precompiled programs to unchanged apps:
`docs/LITERT_JIT.md` in https://github.com/xThr45hx-npu/pixel-tensor-npu.
