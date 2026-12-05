import { it, expect } from 'vitest';
import { mkdtempSync, writeFileSync, readFileSync, rmSync, existsSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { spawnSync } from 'node:child_process';

function run(fail: boolean) {
  const dir = mkdtempSync(join(tmpdir(),'live-status-'));
  try {
    const preload = join(dir,'mock.cjs');
    writeFileSync(preload, `
const Module=require('module'), original=Module._load;
const sample={update:1,pose:2,renderSubmit:3,frameWork:7,rafInterval:8};
const report={schema:'afl-live-timing-v1',players:36,warmup:60,gpuMs:null,settings:{seed:0x5eed5eed},samples:Array.from({length:180},()=>({...sample})),ms:Object.fromEntries(Object.keys(sample).map(k=>[k,{median:2,p95:3}]))};
Module._load=function(name,...rest){if(name!=='electron')return original.call(this,name,...rest);
return {app:{commandLine:{appendSwitch(){}},disableHardwareAcceleration(){},whenReady:()=>Promise.resolve(),exit:code=>process.exit(code)},
BrowserWindow:class {webContents={on(){},executeJavaScript:async()=>({progress:{frames:120,samples:60},report:${fail ? 'null' : 'report'},error:${fail ? "'test boot failure'" : 'null'}})}; async loadURL(){} }};};
`);
    const status = join(dir,'nested','status.json'), output=join(dir,'report.json');
    const r = spawnSync(process.execPath, ['--require',preload,resolve('tools/live_timing.cjs'),'unused.json'], {
      env:{...process.env,LIVE_TIMING_OUTPUT:output,LIVE_TIMING_STATUS:status}, encoding:'utf8',timeout:10000,
    });
    return { code:r.status, status:JSON.parse(readFileSync(status,'utf8')), report:existsSync(output) };
  } finally { rmSync(dir,{recursive:true,force:true}); }
}
it('writes verified complete status at configured absolute path',()=>{
  const r=run(false);expect(r.code).toBe(0);expect(r.status.outcome).toBe('complete');expect(r.report).toBe(true);
});
it('persists partial progress and failure without fabricating a report',()=>{
  const r=run(true);expect(r.code).toBe(1);expect(r.status.outcome).toBe('failed');
  expect(r.status.progress).toEqual({frames:120,samples:60});expect(r.status.error).toContain('test boot failure');expect(r.report).toBe(false);
});
