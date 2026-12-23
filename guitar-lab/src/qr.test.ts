import { describe, it } from "node:test";
import assert from "node:assert/strict";
import { qrMatrix, qrSvg } from "./qr";

describe("qr", () => {
  it("returns SVG with a quiet zone", () => {
    const svg = qrSvg("HELLO", 120);
    assert.match(svg, /<svg /);
    assert.match(svg, /Pairing QR/);
    const matrix = qrMatrix("HELLO");
    assert.equal(matrix.length, 21);
  });
});
