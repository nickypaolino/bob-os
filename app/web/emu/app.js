// Auto-recover browser AudioContext suspensions (tab switch, sleep, audio device change)
// so the AudioWorklet-driven FM-1 simulator never freezes silently.
export function attach({ node, ac, status }) {
  const kick = () => {
    if (ac && ac.state !== "running") {
      ac.resume().catch(() => {});
    }
  };
  if (ac) {
    ac.addEventListener("statechange", () => {
      if (ac.state === "suspended" || ac.state === "interrupted") kick();
    });
  }
  document.addEventListener("visibilitychange", () => {
    if (!document.hidden) kick();
  });
  window.addEventListener("focus", kick);
  window.addEventListener("pointerdown", kick, { passive: true });
  window.addEventListener("keydown", kick, { passive: true });
  if (node) {
    node.onprocessorerror = (e) => {
      if (status) status("Audio worklet error: " + (e && e.message ? e.message : "stopped (reload to restart)"));
    };
  }

  // Ergonomics: hold E = EDIT button + visible hint for single-mouse latching & 1-handed Track Mix swap
  const findEditBtn = () => document.querySelector('#controls [aria-label^="EDIT"], #controls [aria-label*="EDIT"]');
  let eHeld = false;
  window.addEventListener("keydown", (e) => {
    if (e.repeat || e.metaKey || e.ctrlKey || e.altKey) return;
    if (e.key === "e" || e.key === "E") {
      const btn = findEditBtn();
      if (btn && !eHeld) {
        eHeld = true;
        btn.dispatchEvent(new PointerEvent("pointerdown", { bubbles: true, button: 0, pointerId: 99 }));
      }
    }
  });
  const releaseEdit = () => {
    if (!eHeld) return;
    eHeld = false;
    const btn = findEditBtn();
    if (btn) btn.dispatchEvent(new PointerEvent("pointerup", { bubbles: true, button: 0, pointerId: 99 }));
  };
  window.addEventListener("keyup", (e) => {
    if (e.key === "e" || e.key === "E") releaseEdit();
  });
  window.addEventListener("blur", releaseEdit);

  if (document.body && !document.getElementById("bob-emu-hint")) {
    const bar = document.createElement("div");
    bar.id = "bob-emu-hint";
    bar.textContent = "Track Instrument Swap: Hold EDIT (or E) + PRESETS · or Hold EDIT (0.4s) → release → turn PRESETS (Right-click / Shift-click latches any button)";
    bar.style.cssText = "position:fixed;left:0;right:0;bottom:4px;text-align:center;font:11px/1.3 ui-monospace,SFMono-Regular,Menlo,monospace;color:rgba(255,255,255,0.58);pointer-events:none;z-index:9999;padding:0 8px;";
    document.body.appendChild(bar);
  }
}
