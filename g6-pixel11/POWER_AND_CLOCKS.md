# Tensor G6 NPU: power, clocks and proving it ran

> **Status: community-contributed (Thr45hx), not verified by the maintainer.** Pixel 11 Pro XL, Android 17. Paths read live on
> build CP4A.261205.008.B2.

## Set the power state per request [measured]

Through `libedgetpu_util.so` (DarwinnApi2):

- **Memory power state:** `DarwinnApi2_InferenceRequest_SetMemoryPowerState(request, state)`. Without it the memory/fabric clocks
  stay low during NPU work and timing depends on whatever else the phone is doing (the same program measured 3.2 ms and 12 ms
  in runs 27 s apart). State 0 is rejected; 5 or 6 were fastest; 7/8 slower on the program tested. At state 6: Gemma4-E2B decode
  103.8 → 25.9 ms, prefill_128 85.2 → 30.2 ms. ~1–2 W more on the whole system while running, but less energy per call
  (Gemma decode 278 → 126 mJ).
- **Wake lock:** `VirtualDevice_CreateTpuAndMemoryWakeLock(vdev, tpu, mem)`. With (6, 6) the ~1.3–1.5 ms clock ramp at the start
  of each dependent batch disappears (expert matmul 2.42 → 1.13 ms serial). Clocks stay up while the lock is held.
- **Device power state per request** picks the NPU clock: 6 → 1113.6 MHz, 7 → 1190.4 MHz, 24/25 → 1286.4 MHz (the top step;
  nothing on the phone used it, Google's Gemma included), 31/33 → firmware error 3. At the top step, a Bonsai MLP ran ~8 % faster for
  ~12 % more energy per call; memory-streaming shapes gained 0–4 % for ~20 % more NPU power. Opt-in, not a default.
- On battery saver at 15 %, leaving these unset made looped Llama decoders ~7× slower (1B 9–10 vs 69.8 tok/s).
- Through Tachyon, per-graph annotations `edgetpu_device_power_state=6` / `edgetpu_memory_power_state=6` gave ~10 % faster calls;
  the privileged options make an app's run fail ([`TACHYON.md`](TACHYON.md)).

## Clock steps

`/sys/class/devfreq/36558000.santafe/available_frequencies` (16 steps, MHz): 38.4, 134.4, 192, 288, 403.2, 480, 595.2, 691.2,
768, 825.6, 883.2, 960, 1036.8, 1113.6, 1190.4, 1286.4. They match Google's public power model for the G6 NPU in Perfetto
(`src/trace_processor/plugins/wattson/data/Tensor_G6/tpu.csv`): two clusters (0 and 2), power linear in the number of concurrent
requests, ~3.4 W at the top step with 16 requests on both clusters, ~446 mW for one request on cluster 0.

## Did it really run on the NPU?

- **Use `tpu_usage`:** `/sys/devices/platform/sswrp_tpu@36000000/36558000.santafe/tpu_usage` (world-readable). A header row of
  the 16 clock steps in kHz, then one row per uid of time spent at each step. A growing count at the ≥ 1 GHz steps for your uid
  means your work ran on the NPU. [`tools/santafe_tpu_usage.sh`](tools/santafe_tpu_usage.sh) measures the delta around a command
  or watches a uid.
- **Don't use** `tpu_active_cycle_count` / `tpu_op_count` on the G6: they stay at 0 on firmware 1.1 whatever the NPU does (on the G4
  they were the reliable counter).
- An app's "NPU" label is not proof: some apps show it after silently falling back to the CPU.
- logcat shows `edgetpu santafe: Powering up` and `loaded prod firmware` when work arrives; a CPU fallback never does.

## Energy without root

`/sys/bus/iio/devices/iio:device0/energy_value` (ODPM, mode 0444): `CHn(T=<ms>)[RAIL], <cumulative µW·s>`. ΔE / Δt = power.
Rails include `S7M_VDD_TPU` (NPU), the CPU clusters, `S4S_VDD2H_MEM` + `S5S_VDDQ_MEM` (DRAM) and `VSYS_ALL` (whole phone).
Idle, screen on, charging: whole phone ~2.5 W, CPU ~0.4 W, NPU 0.

## Benchmark hygiene

- Low battery (~12 %, unplugged) triggers the PMIC current-limit mitigation, which caps the big core and slowed every
  configuration by up to 2.5×. Charging vs discharging changed the same NPU run by ~40 % (12.1 vs 8.6 tok/s). Compare only runs
  taken in the same power state.
- Long NPU jobs while charging can reach thermal status 4 (critical) and stay slow for the next run. Log the thermal status with
  each timing.
