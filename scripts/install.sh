#!/bin/sh
set -e

if [ "$(id -u)" -ne 0 ]; then
    if command -v pkexec >/dev/null 2>&1 && [ -n "${DISPLAY}${WAYLAND_DISPLAY}" ]; then
        exec pkexec env "SUDO_USER=${USER}" sh "$0" "$@"
    else
        exec sudo sh "$0" "$@"
    fi
fi

REPO="kushagra112007/powerd"
BIN_DIR="/usr/local/bin"
STATE_DIR="/run/powerd"
SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"

CURL_OPTS="-fL --connect-timeout 15 --retry 3"
if ! curl -6 -sI --connect-timeout 2 https://github.com >/dev/null 2>&1; then
    CURL_OPTS="$CURL_OPTS -4"
fi

echo "==> Stopping existing powerd (if running)..."
if command -v systemctl >/dev/null 2>&1 && systemctl is-active --quiet powerd 2>/dev/null; then
    systemctl stop powerd || true
fi
pkill -x powerd 2>/dev/null || killall powerd 2>/dev/null || true

echo "==> Installing powerd binary, CLI & battery prompt..."
if [ -f "$SCRIPT_DIR/powerd" ]; then
    cp "$SCRIPT_DIR/powerd" "$BIN_DIR/powerd"
    cp "$SCRIPT_DIR/powerctl" "$BIN_DIR/powerctl"
    cp "$SCRIPT_DIR/powerd-prompt" "$BIN_DIR/powerd-prompt"
else
    if ! curl $CURL_OPTS "https://github.com/$REPO/releases/latest/download/powerd" -o "$BIN_DIR/powerd" 2>/dev/null; then
        curl $CURL_OPTS "https://raw.githubusercontent.com/$REPO/main/bin/powerd-x86_64" -o "$BIN_DIR/powerd"
    fi
    curl $CURL_OPTS "https://raw.githubusercontent.com/$REPO/main/scripts/powerctl" -o "$BIN_DIR/powerctl"
    curl $CURL_OPTS "https://raw.githubusercontent.com/$REPO/main/scripts/powerd-prompt" -o "$BIN_DIR/powerd-prompt"
fi
chmod 0755 "$BIN_DIR/powerd" "$BIN_DIR/powerctl" "$BIN_DIR/powerd-prompt"

echo "==> Installing Polkit rule for passwordless powerctl..."
mkdir -p /etc/polkit-1/rules.d
if [ -f "$SCRIPT_DIR/49-powerd.rules" ]; then
    cp "$SCRIPT_DIR/49-powerd.rules" /etc/polkit-1/rules.d/49-powerd.rules
else
    curl $CURL_OPTS "https://raw.githubusercontent.com/$REPO/main/polkit/49-powerd.rules" -o /etc/polkit-1/rules.d/49-powerd.rules
fi
chmod 0644 /etc/polkit-1/rules.d/49-powerd.rules
if command -v systemctl >/dev/null 2>&1; then
    systemctl restart polkit 2>/dev/null || true
fi

TARGET_USER="${SUDO_USER:-$USER}"
if [ -n "$TARGET_USER" ] && [ "$TARGET_USER" != "root" ] && command -v gnome-shell >/dev/null 2>&1; then
    USER_HOME=$(eval echo "~$TARGET_USER")
    EXT_UUID="powerd-toggle@local"
    EXT_DIR="$USER_HOME/.local/share/gnome-shell/extensions/$EXT_UUID"
    echo "==> Installing 5-mode GNOME Shell extension for $TARGET_USER..."
    mkdir -p "$EXT_DIR"
    if [ -d "$SCRIPT_DIR/$EXT_UUID" ]; then
        cp "$SCRIPT_DIR/$EXT_UUID/extension.js" "$EXT_DIR/extension.js"
        cp "$SCRIPT_DIR/$EXT_UUID/metadata.json" "$EXT_DIR/metadata.json"
    else
        curl $CURL_OPTS "https://raw.githubusercontent.com/$REPO/main/gnome-extension/$EXT_UUID/extension.js" -o "$EXT_DIR/extension.js"
        curl $CURL_OPTS "https://raw.githubusercontent.com/$REPO/main/gnome-extension/$EXT_UUID/metadata.json" -o "$EXT_DIR/metadata.json"
    fi
    chown -R "$TARGET_USER:$TARGET_USER" "$EXT_DIR"
    if command -v gnome-extensions >/dev/null 2>&1; then
        su - "$TARGET_USER" -c "gnome-extensions enable $EXT_UUID" 2>/dev/null || true
    fi
fi

mkdir -p "$STATE_DIR"
chmod 0755 "$STATE_DIR"

if [ -d /sys/devices/system/cpu ] && command -v modprobe >/dev/null 2>&1; then
    modprobe intel_rapl_msr 2>/dev/null || true
    modprobe ryzen_smu 2>/dev/null || true
fi

if command -v systemctl >/dev/null 2>&1 && [ -d /run/systemd/system ]; then
    cat > /etc/systemd/system/powerd.service <<'UNIT_EOF'
[Unit]
Description=Zero-Dependency Static C Power Daemon
After=multi-user.target
Conflicts=power-profiles-daemon.service tlp.service

[Service]
Type=simple
ExecStartPre=-/sbin/modprobe intel_rapl_msr
ExecStartPre=-/sbin/modprobe ryzen_smu
ExecStart=/usr/local/bin/powerd
Restart=on-failure
RestartSec=2

[Install]
WantedBy=multi-user.target
UNIT_EOF
    systemctl daemon-reload
    systemctl enable --now powerd
else
    if [ -d /etc/init.d ]; then
        cat > /etc/init.d/powerd <<'INIT_EOF'
#!/bin/sh
case "$1" in
    start)
        modprobe intel_rapl_msr 2>/dev/null || true
        modprobe ryzen_smu 2>/dev/null || true
        /usr/local/bin/powerd >/var/log/powerd.log 2>&1 &
        ;;
    stop)
        pkill -x powerd 2>/dev/null || killall powerd 2>/dev/null || true
        ;;
    restart)
        "$0" stop
        sleep 1
        "$0" start
        ;;
esac
INIT_EOF
        chmod 0755 /etc/init.d/powerd
    fi
    /usr/local/bin/powerd >/var/log/powerd.log 2>&1 &
fi

echo "==> powerd installed and running. Check status with: powerctl status"
