import St from "gi://St";
import Gio from "gi://Gio";
import GLib from "gi://GLib";
import * as Main from "resource:///org/gnome/shell/ui/main.js";
import * as PanelMenu from "resource:///org/gnome/shell/ui/panelMenu.js";
import * as PopupMenu from "resource:///org/gnome/shell/ui/popupMenu.js";
import { Extension } from "resource:///org/gnome/shell/extensions/extension.js";

const MODES = [
    { label: "Auto", arg: "auto", icon: "emblem-synchronizing-symbolic" },
    { label: "Ultra Low Power Mode", arg: "ultra-low-power", icon: "battery-level-20-symbolic" },
    { label: "Low Power Mode", arg: "low-power", icon: "power-profile-power-saver-symbolic" },
    { label: "Balanced Mode", arg: "balanced", icon: "power-profile-balanced-symbolic" },
    { label: "Performance Mode", arg: "performance", icon: "power-profile-performance-symbolic" },
    { label: "Ultra Performance Mode", arg: "ultra-performance", icon: "speedometer-symbolic" },
];

export default class PowerdToggleExtension extends Extension {
    _getCurrentMode() {
        try {
            let [ok, contents] = GLib.file_get_contents("/run/powerd/mode");
            if (ok) {
                let mode = new TextDecoder().decode(contents).trim();
                if (mode === "ultra" || mode === "ultralow" || mode === "ubs") return "ultra-low-power";
                if (mode === "low" || mode === "bs") return "low-power";
                if (mode === "perf") return "performance";
                if (mode === "max" || mode === "turbo" || mode === "unlocked" || mode === "up") return "ultra-performance";
                if (mode) return mode;
            }
        } catch (_e) {}
        return "auto";
    }

    _syncActiveUI(activeArg) {
        for (let entry of this._items) {
            let isCurrent = entry.arg === activeArg;
            entry.item.setOrnament(
                isCurrent ? PopupMenu.Ornament.DOT : PopupMenu.Ornament.NONE
            );
            if (isCurrent && this._icon) {
                this._icon.icon_name = entry.icon;
            }
        }
    }

    _runPowerctl(modeArg) {
        try {
            let proc = new Gio.Subprocess({
                argv: ["pkexec", "/usr/local/bin/powerctl", modeArg],
                flags: Gio.SubprocessFlags.NONE,
            });
            proc.init(null);
            this._syncActiveUI(modeArg);
        } catch (e) {
            console.error("[powerd-extension] Failed to run powerctl:", e);
        }
    }

    enable() {
        this._indicator = new PanelMenu.Button(0.0, "Powerd Control", false);

        this._icon = new St.Icon({
            icon_name: "emblem-synchronizing-symbolic",
            style_class: "system-status-icon",
        });
        this._indicator.add_child(this._icon);

        this._items = [];

        MODES.forEach((m, index) => {
            let menuItem = new PopupMenu.PopupMenuItem(m.label);
            menuItem.connect("activate", () => this._runPowerctl(m.arg));
            this._indicator.menu.addMenuItem(menuItem);
            this._items.push({ arg: m.arg, icon: m.icon, item: menuItem });

            if (index === 0) {
                this._indicator.menu.addMenuItem(new PopupMenu.PopupSeparatorMenuItem());
            }
        });

        this._menuOpenId = this._indicator.menu.connect("open-state-changed", (_menu, isOpen) => {
            if (isOpen) {
                this._syncActiveUI(this._getCurrentMode());
            }
        });

        this._syncActiveUI(this._getCurrentMode());
        Main.panel.addToStatusArea("powerd-toggle", this._indicator);
    }

    disable() {
        if (this._indicator) {
            if (this._menuOpenId) {
                this._indicator.menu.disconnect(this._menuOpenId);
                this._menuOpenId = null;
            }
            this._indicator.destroy();
            this._indicator = null;
        }
        this._icon = null;
        this._items = [];
    }
}
