#!/bin/sh
set -e

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

cp bin/powerd-x86_64 "$STAGE/powerd"
cp scripts/powerctl scripts/powerd-prompt scripts/install.sh "$STAGE/"
cp polkit/49-powerd.rules "$STAGE/"
cp -r gnome-extension/powerd-toggle@local "$STAGE/"
chmod 0755 "$STAGE/powerd" "$STAGE/powerctl" "$STAGE/powerd-prompt" "$STAGE/install.sh"

tar -czf "$STAGE/payload.tar.gz" -C "$STAGE" \
    powerd powerctl powerd-prompt install.sh 49-powerd.rules powerd-toggle@local

cat > powerd-installer-x86_64.run <<'STUB_EOF'
#!/bin/sh
set -e
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
ARCHIVE_LINE=$(awk '/^__ARCHIVE_BELOW__$/{print NR + 1; exit 0;}' "$0")
tail -n +"$ARCHIVE_LINE" "$0" | tar -xz -C "$TMP"
exec sh "$TMP/install.sh"
__ARCHIVE_BELOW__
STUB_EOF

cat "$STAGE/payload.tar.gz" >> powerd-installer-x86_64.run
chmod +x powerd-installer-x86_64.run
echo "[OK] Built powerd-installer-x86_64.run"
