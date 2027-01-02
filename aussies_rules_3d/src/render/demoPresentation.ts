/**
 * Which camera the AI-vs-AI menu demo uses (#1032).
 *
 * The default is the live-match spectator camera. The stadium fly-around is
 * only the explicit attract/intro path: `?attract=1`, or the locked manual
 * attract capture (`?ab=1&drive=manual` without `scenario=match`).
 */
export type DemoPresentation = 'spectator' | 'attract';

export function demoPresentationMode(opts: {
  attractQuery: boolean;
  abManualAttractCapture: boolean;
}): DemoPresentation {
  if (opts.attractQuery || opts.abManualAttractCapture) return 'attract';
  return 'spectator';
}
