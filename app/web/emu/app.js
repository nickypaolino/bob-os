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

  // Ergonomics: hold V = EDIT, hold B = SEQ (unmapped in fm1-base KEYMAP; uses Space keydown/keyup to avoid setPointerCapture errors)
  const findBtn = (label) => document.querySelector(`#controls [aria-label^="${label}"], #controls [aria-label*="${label}"]`);
  const holdState = { v: false, b: false };
  const fireHold = (key, label, down) => {
    const btn = findBtn(label);
    if (!btn) return;
    holdState[key] = down;
    btn.dispatchEvent(new KeyboardEvent(down ? "keydown" : "keyup", { key: " ", code: "Space", bubbles: true }));
  };
  const isTypingTarget = (el) => el && (el.tagName === "INPUT" || el.tagName === "TEXTAREA" || el.tagName === "SELECT" || el.isContentEditable);
  window.addEventListener("keydown", (e) => {
    if (e.repeat || e.metaKey || e.ctrlKey || e.altKey || isTypingTarget(e.target)) return;
    const k = e.key.toLowerCase();
    if (k === "v" && !holdState.v) fireHold("v", "EDIT", true);
    else if (k === "b" && !holdState.b) fireHold("b", "SEQ", true);
  });
  const releaseAll = () => {
    if (holdState.v) fireHold("v", "EDIT", false);
    if (holdState.b) fireHold("b", "SEQ", false);
  };
  window.addEventListener("keyup", (e) => {
    const k = e.key.toLowerCase();
    if (k === "v" && holdState.v) fireHold("v", "EDIT", false);
    else if (k === "b" && holdState.b) fireHold("b", "SEQ", false);
  });
  window.addEventListener("blur", releaseAll);
  // Prevent clicked panel buttons from keeping browser focus (which causes Space/keyboard to re-stick ARP/SEQ/FX/EDIT)
  document.addEventListener("pointerup", () => {
    const el = document.activeElement;
    if (el && el.closest && el.closest("#controls")) el.blur();
  }, true);

  if (document.body && !document.getElementById("bob-emu-hint")) {
    const bar = document.createElement("div");
    bar.id = "bob-emu-hint";
    bar.textContent = "EDIT: Track Mix P1/P2  |  GLO: Global/Mixer  |  SEQ: Grid/Euclid/Song  |  SAVE: Bay";
    bar.style.cssText = "position:fixed;left:50%;transform:translateX(-50%);bottom:8px;text-align:center;font:600 11px/1.3 ui-monospace,SFMono-Regular,Menlo,monospace;color:#e6edf3;background:rgba(12,16,20,0.86);border:1px solid rgba(255,255,255,0.16);border-radius:6px;pointer-events:none;z-index:9999;padding:4px 10px;white-space:nowrap;";
    document.body.appendChild(bar);
  }

  // Build/version badge (fetched uncached from ./version.json so exact build & URL are always visible)
  if (document.body && !document.getElementById("bob-emu-ver")) {
    fetch("./version.json", { cache: "no-store" })
      .then((r) => (r.ok ? r.json() : null))
      .then((v) => {
        if (!v || !v.tag) return;
        document.title = `bob-os ${v.tag} (${v.sha || ""})`;
        const badge = document.createElement("a");
        badge.id = "bob-emu-ver";
        const onPinned = location.pathname.includes("/" + v.tag + "/");
        badge.href = onPinned ? location.href : `./${v.tag}/`;
        badge.textContent = `BOB-OS ${v.tag}${v.sha ? " · " + v.sha : ""}${onPinned ? " (pinned)" : ""}`;
        badge.title = v.deployedAt ? `Deployed ${v.deployedAt}` : "Open versioned build URL";
        badge.style.cssText = "position:fixed;top:8px;right:10px;z-index:9999;font:600 11px/1.2 ui-monospace,SFMono-Regular,Menlo,monospace;color:#8ef5c8;background:rgba(12,16,20,0.82);border:1px solid rgba(142,245,200,0.35);border-radius:6px;padding:4px 8px;text-decoration:none;letter-spacing:0.02em;";
        document.body.appendChild(badge);
      })
      .catch(() => {});
  }
}
