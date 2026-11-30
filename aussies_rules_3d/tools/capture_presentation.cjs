// Rendering/DOM mutation and compositor presentation are separate operations.
// In manual mode RAF never advances simulation or re-renders the 3D scene.
async function advancePresentedState(webContents, ticks) {
  if (!Number.isInteger(ticks) || ticks < 1 || ticks > 600) throw new Error('Invalid capture ticks');
  const state = await webContents.executeJavaScript(`window.__advanceCapture ? window.__advanceCapture(${ticks}) : null`);
  if (!state) throw new Error('Scripted match did not become ready');
  // A second RAF crosses a paint opportunity after the first callback. Do not
  // capturePage immediately after synchronous WebGL/DOM updates: it can return
  // the previously composited frame, especially at startup on software WebGL.
  await webContents.executeJavaScript('new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(() => resolve(true))))');
  return state;
}
module.exports = { advancePresentedState };
