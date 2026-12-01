import { it, expect } from 'vitest';
import { createRequire } from 'node:module';
const { captureWindowOptions, assertCaptureViewport }=createRequire(import.meta.url)('../tools/capture_viewport.cjs');
it('requests exact content dimensions independently of window decorations',()=>{
  expect(captureWindowOptions()).toEqual({width:1440,height:810,useContentSize:true,frame:false});
});
it('rejects title-bar-sized viewport drift rather than normalizing projections',async()=>{
  const web=(value:unknown)=>({executeJavaScript:async()=>value});
  await expect(assertCaptureViewport(web({width:1440,height:810}))).resolves.toEqual({width:1440,height:810});
  for(const value of [{width:1440,height:782},{width:1440,height:838},{width:0,height:0},null])
    await expect(assertCaptureViewport(web(value))).rejects.toThrow('viewport mismatch');
});
