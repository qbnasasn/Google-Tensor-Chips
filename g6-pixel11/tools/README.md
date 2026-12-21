# G6 helper tools (MIT, by Thr45hx)

| file | what | needs |
|---|---|---|
| `edgetpu_allowlist_entry.sh <package> <apk\|cert>` | prints the EdgeTPU allowlist entry for an app ([`../ACCESS.md`](../ACCESS.md)) | openssl, md5sum, base64; apksigner for APKs |
| `santafe_tpu_usage.sh [--uid N] <cmd...>` / `--watch` / `--raw` | proves work ran on the NPU from the per-uid `tpu_usage` counters ([`../POWER_AND_CLOCKS.md`](../POWER_AND_CLOCKS.md)) | nothing (the counter file is world-readable) |
| `seaccess.py <scon> <tcon> <class> <perm>...` | asks the live SELinux policy whether a domain may do something | root, python3 |
