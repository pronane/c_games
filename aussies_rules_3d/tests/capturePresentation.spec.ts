import { it, expect } from 'vitest';
import { createRequire } from 'node:module';
const { advancePresentedState } = createRequire(import.meta.url)('../tools/capture_presentation.cjs');
it('does not release telemetry for screenshot capture until presentation barrier resolves', async () => {
  const calls: string[] = [];
  let present!: (value: boolean) => void;
  const barrier = new Promise<boolean>(resolve => { present = resolve; });
  const state = { tick: 2, clock: { secondsRemaining: 300 } };
  let released = false;
  const work = advancePresentedState({executeJavaScript: async (script: string) => {
    calls.push(script);
    return calls.length === 1 ? state : barrier;
  }},2).then((result: unknown) => {released=true;return result;});
  await Promise.resolve(); await Promise.resolve();
  expect(calls).toHaveLength(2); expect(calls[0]).toContain('__advanceCapture(2)');
  expect(calls[1].match(/requestAnimationFrame/g)).toHaveLength(2);
  expect(released).toBe(false);
  present(true); expect(await work).toBe(state);
});
it('fails explicitly on absent state, presentation failure and invalid tick requests', async () => {
  await expect(advancePresentedState({executeJavaScript: async()=>null},2)).rejects.toThrow('ready');
  let calls=0;
  await expect(advancePresentedState({executeJavaScript: async()=>{
    if(++calls===1)return {tick:2};throw new Error('renderer gone');
  }},2)).rejects.toThrow('renderer gone');
  for(const ticks of [0,-1,1.5,601,Infinity])
    await expect(advancePresentedState({executeJavaScript: async()=>{throw new Error('must not execute');}},ticks)).rejects.toThrow('ticks');
});
