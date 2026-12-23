import { describe, it } from "node:test";
import assert from "node:assert/strict";
import {
  asState,
  command,
  concatChunks,
  micBlockedReason,
  normalizeCode,
  pairingUrl,
  parseCompanionMessage,
  validCode,
  wsUrl,
} from "./companion";
import QRCode from "qrcode";
import {
  currentState,
  deliverTake,
  dispatchCommand,
  markLesson,
  registerAdapter,
} from "./companionBus";

describe("companion protocol", () => {
  it("normalizes pairing codes and builds same-origin URLs", () => {
    assert.equal(normalizeCode(" ab-23k "), "AB23K");
    assert.equal(validCode("AB23KM"), true);
    assert.equal(validCode("O0O0O0"), false);
    const url = pairingUrl("http://192.168.1.20:8000/", "ab23km");
    assert.match(url, /phone=1/);
    assert.match(url, /code=AB23KM/);
    assert.equal(wsUrl("https://192.168.1.20:8000", "AB23KM", "phone"), "wss://192.168.1.20:8000/api/companion/ws?code=AB23KM&role=phone");
  });

  it("parses state and commands", () => {
    const msg = parseCompanionMessage('{"type":"state","title":"Etude","speed":0.8,"playing":true,"canPlay":true}');
    assert.ok(msg);
    const state = asState(msg!);
    assert.equal(state.title, "Etude");
    assert.equal(state.speed, 0.8);
    assert.equal(state.playing, true);
    assert.equal(asState({ smartLoopOn: true }).smartLoopOn, true);
    assert.equal(parseCompanionMessage("nope"), null);
    assert.deepEqual(command("setSpeed", { speed: 0.7 }), { type: "command", op: "setSpeed", speed: 0.7 });
  });

  it("explains why a phone microphone is blocked on HTTP LAN", () => {
    assert.match(micBlockedReason(false, true), /HTTPS/);
    assert.equal(micBlockedReason(true, true), "");
  });

  it("joins take chunks in order", () => {
    const a = new Uint8Array([1, 2]).buffer;
    const b = new Uint8Array([3]).buffer;
    assert.deepEqual([...new Uint8Array(concatChunks([a, b]))], [1, 2, 3]);
  });
});

describe("pairing QR", () => {
  it("encodes the pairing URL as SVG", async () => {
    const svg = await QRCode.toString("http://192.168.0.12:8000/?phone=1&code=AB23KM", {
      type: "svg",
      margin: 1,
      width: 168,
    });
    assert.match(svg, /<svg /);
    assert.match(svg, /192\.168\.0\.12|path|rect/);
  });
});

describe("companion host bus", () => {
  it("sends commands to the highway when it is open, otherwise the active lesson", async () => {
    const seen: string[] = [];
    const stopSong = registerAdapter({
      id: "song",
      priority: 1,
      getState: () => ({
        surface: "song",
        title: "Song",
        playing: false,
        recording: false,
        speed: 1,
        loopOn: false,
        fromBar: 1,
        toBar: 2,
        barCount: 2,
        sections: [],
        canPlay: true,
        canRecord: true,
        smartLoopOn: false,
        phoneHint: "",
      }),
      command: (cmd) => {
        seen.push("song:" + cmd.op);
      },
      receiveTake: async () => {
        seen.push("song:take");
      },
    });
    const stopTab = registerAdapter({
      id: "tab",
      priority: 1,
      getState: () => ({
        surface: "tab",
        title: "Tab",
        playing: false,
        recording: false,
        speed: 1,
        loopOn: false,
        fromBar: 1,
        toBar: 2,
        barCount: 2,
        sections: [],
        canPlay: true,
        canRecord: true,
        smartLoopOn: false,
        phoneHint: "",
      }),
      command: (cmd) => {
        seen.push("tab:" + cmd.op);
      },
    });
    markLesson("tab");
    await dispatchCommand(command("play"));
    const stopHighway = registerAdapter({
      id: "playalong",
      priority: 2,
      getState: () => ({
        surface: "playalong",
        title: "Highway",
        playing: true,
        recording: false,
        speed: 0.8,
        loopOn: true,
        fromBar: 1,
        toBar: 4,
        barCount: 8,
        sections: [],
        canPlay: true,
        canRecord: false,
        smartLoopOn: true,
        phoneHint: "",
      }),
      command: (cmd) => {
        seen.push("highway:" + cmd.op);
      },
    });
    await dispatchCommand(command("pause"));
    assert.equal(currentState().surface, "playalong");
    await deliverTake({ mime: "audio/wav", size: 1, bytes: new ArrayBuffer(1) });
    stopHighway();
    stopTab();
    stopSong();
    assert.deepEqual(seen, ["tab:play", "highway:pause", "song:take"]);
  });
});
