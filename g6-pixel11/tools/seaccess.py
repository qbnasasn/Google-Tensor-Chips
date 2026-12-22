"""seaccess.py — ask the running kernel's SELinux policy whether one domain may do something to one type.

usage (as root; the kernel's /sys/fs/selinux/access interface needs it):
    python3 seaccess.py <scontext> <tcontext> <class> <perm> [perm...]
examples:
    python3 seaccess.py u:r:untrusted_app:s0 u:object_r:edgetpu_device:s0 chr_file open ioctl map
    python3 seaccess.py u:r:shell:s0 u:object_r:vendor_edgetpu_service_prop:s0 property_service set

It reads the live policy, so the answer holds for the build on the phone whether SELinux is currently permissive or
enforcing. MIT, by Thr45hx (xThr45hx).
"""
import os
import sys

if len(sys.argv) < 5:
    sys.exit(__doc__)
scon, tcon, cls, perms = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:]
base = f"/sys/fs/selinux/class/{cls}"
cls_index = int(open(f"{base}/index").read())
fd = os.open("/sys/fs/selinux/access", os.O_RDWR)
os.write(fd, f"{scon} {tcon} {cls_index}".encode())
allowed = int(os.read(fd, 256).decode().split()[0], 16)
os.close(fd)
for p in perms:
    bit = int(open(f"{base}/perms/{p}").read()) - 1
    verdict = "ALLOW" if (allowed >> bit) & 1 else "deny"
    print(f"{scon.split(':')[2]} -> {tcon.split(':')[2]} {cls}:{p} = {verdict}")
