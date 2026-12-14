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
}
