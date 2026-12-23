import { test } from "node:test";
import assert from "node:assert/strict";
import * as alphaTab from "@coderline/alphatab";
import { scoreToPiece } from "./tabScore";
import { buildLessonView, lessonsFor } from "./lessonView";
import { loadGuitarPro, readGpif } from "./guitarPro";

const TEX = `\\title "View study" \\tempo 100 .
\\section "Verse"
0.6.4 2.6.4 3.6.4 5.6.4 |
\\section "Chorus"
(0.6 2.5 2.4).2 (3.6 5.5 5.4).2 |
\\section "Solo"
7.3.8 9.3.8 7.2.8 8.2.8 |`;

test("a beginner lesson rebuilds a Guitar Pro score that still opens as tab", async () => {
  const piece = scoreToPiece(alphaTab.importer.ScoreLoader.loadAlphaTex(TEX, new alphaTab.Settings()), 0);
  const lessons = lessonsFor(piece);
  const chorus = lessons.find((l) => l.kind === "chorus")!;
  const view = buildLessonView(piece, "beginner", chorus.id);
  assert.ok(view.piece.notes.length > 0);
  assert.ok(view.piece.notes.every((n) => n.time >= 0));
  const back = loadGuitarPro(view.bytes);
  assert.equal(back.masterBars[0].section?.text, "Chorus");
  const gpif = await readGpif(view.bytes);
  assert.match(gpif, /Chorus/);
  assert.match(gpif, /<Fret>/);
});
