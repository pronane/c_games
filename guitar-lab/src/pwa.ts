/** Register the offline shell. Safe to call twice. */
export function registerPwa() {
  if (typeof window === "undefined" || !("serviceWorker" in navigator)) return;
  const ready = () => {
    navigator.serviceWorker.register("/sw.js").catch(() => {});
  };
  if (document.readyState === "complete") ready();
  else window.addEventListener("load", ready, { once: true });
}
