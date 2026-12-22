#!/bin/sh
# edgetpu_allowlist_entry.sh <package name> <signed APK | DER cert | PEM cert>
# Prints the Google EdgeTPU allowlist entry that lets <package> get the NPU device fd from edgetpu_app_service
# (verified 2026-11-07 on Pixel 11 / CD1A.261005.003 with the stock service):
#   persist.device_config.edgetpu_native.allowlist_app<N> = /e<md5hex(package)>,<flags>,<base64(SHA-256(signing cert DER))>
#   N = 1..20. '/e' = the key is an MD5 (otherwise the service prepends "com.google.android." to the name).
#   flags empty works on a user build ('u'/'h' change list/encoding; not needed). Shared-UID apps are named
#   "shared:<sharedUserId>". Value max 92 bytes (this format is 80). Needs: openssl, md5sum, base64; apksigner for APKs.
set -e
PKG=${1:?package}; SRC=${2:?apk or cert}
T=$(mktemp -d)
case "$SRC" in
  *.apk) apksigner verify --print-certs-pem "$SRC" 2>/dev/null | awk '/BEGIN CERT/{n++} n==1' | awk '/BEGIN CERT/,/END CERT/' > "$T/c.pem"
         openssl x509 -in "$T/c.pem" -outform DER -out "$T/c.der" ;;
  *.pem) openssl x509 -in "$SRC" -outform DER -out "$T/c.der" ;;
  *)     cp "$SRC" "$T/c.der" ;;
esac
SIG=$(openssl dgst -sha256 -binary "$T/c.der" | base64 | tr -d '\n')
KEY=$(printf %s "$PKG" | md5sum | cut -c1-32)
rm -rf "$T"
echo "/e$KEY,,$SIG"
