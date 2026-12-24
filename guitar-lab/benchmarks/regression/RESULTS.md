# Transcription regression

Basic Pitch is the in-app default. Other backends are opt-in (`FRETWORK_TRANSCRIBER`) unless the decision below says otherwise.
Charts are not an input to any model. The Metallica intro uses the frozen alignment (tab 0 = 19.3 s), not a whole-song F1 search.

## Coverage

- guitarset: present
- idmt: present
- user_reverb_pair: present
- metallica: present
- carcassi_audio: not available
- egdb: not available

## Category means

| backend | clean_electric | full_band_intro | rendered | reverb_clear | solo_acoustic |
| --- | --- | --- | --- | --- | --- |
| basic_pitch | 0.824 | 0.083 | 0.971 | 0.703 | 0.815 |
| riley | 0.902 | 0.119 | 1.000 | 0.583 | 0.888 |
| gaps | 0.899 | 0.121 | 0.572 | 0.637 | 0.870 |

## Decision

- `riley` stays opt-in.
  - loses reverb_clear: 0.583 vs Basic Pitch 0.703 (-0.120)
  - unmeasured: amp-distorted electric (EGDB clean/amp pairs were not obtainable)
  - unmeasured: Carcassi Op.60 No.1 recording (aligned MIDI only; audio not located)
  - mean category delta vs Basic Pitch: +0.019
- `gaps` stays opt-in.
  - loses rendered: 0.572 vs Basic Pitch 0.971 (-0.399)
  - loses reverb_clear: 0.637 vs Basic Pitch 0.703 (-0.066)
  - unmeasured: amp-distorted electric (EGDB clean/amp pairs were not obtainable)
  - unmeasured: Carcassi Op.60 No.1 recording (aligned MIDI only; audio not located)
  - mean category delta vs Basic Pitch: -0.059

## YourMT3+ (YPTF.MoE+Multi, noPS), added separately

Run on another machine from the table above (then as a separate program; it now runs in the engine from `server/yourmt3` and gives identical scores). The user reverb pair and the
Metallica intro were not on that machine, so those two categories are **unmeasured** for YourMT3+.
Basic Pitch was re-run on the same machine and matched the committed numbers.

| backend | clean_electric | rendered | reverb_clear (synthetic pair only) | solo_acoustic |
| --- | --- | --- | --- | --- |
| basic_pitch | 0.824 | 0.971 | 1.000 | 0.815 |
| riley (from above) | 0.902 | 1.000 | — | 0.888 |
| yourmt3, all pitched notes | 0.880 | **0.606** | 1.000 | **0.917** |
| yourmt3, guitar-labelled only | 0.863 | 0.606 | 0.955 | 0.917 |

- Best of all backends on real acoustic guitar: rock solo 0.929, funk solo 0.889 and jazz comping 0.934, against Basic Pitch's 0.873, 0.761 and 0.810.
- On IDMT clean electric it sits between Basic Pitch and Riley. The biggest gain is on quintfall: 0.853 against Basic Pitch's 0.667.
- It fails the app's own rendered voice. On the clean scale it writes nothing for the five lowest notes (E2 to B3), scoring 0.545. On the distorted palm-mute chug it adds an octave above every note, scoring 0.667.
- Keeping only guitar-labelled notes never helps here: it drops correct notes that were labelled as another instrument.
- CPU: 70–298 s per minute of audio at fp32, about 50–100× Basic Pitch. Short clips are dominated by the fixed per-segment cost.
- Decision: **opt-in only**. It loses the rendered category by 0.365 and has two unmeasured categories. It is now built into the engine and selectable from the Note detector drop-down.

## Riley inside the engine, with the reverb fix

Riley now runs from `server/riley` (adapted from the MIT code) on the engine's own PyTorch, and is
selectable per song or practice take from the studio's **Note detector** drop-down.
Reverb tails were re-triggering Riley's onset head: on wet audio it wrote 2–9× too many notes.
The decoder now picks its onset threshold per file from how much the note count swells between
0.3 and 0.65: 0.5 when it barely changes (dry), 0.65 when it balloons (heavy reverb).

Known-note clips (3 GuitarSet + 5 IDMT) through synthetic rooms, note F1:

| | dry | room (RT60 0.8 s) | hall (2.0 s) | wash (3.5 s) |
| --- | --- | --- | --- | --- |
| Basic Pitch | 0.821 | 0.736 | 0.579 | 0.422 |
| Riley, published decoder | 0.897 | 0.851 | 0.585 | 0.259 |
| **Riley, reverb-aware** | **0.905** | **0.879** | **0.801** | **0.587** |

Library categories with the new decoder: solo acoustic 0.908 (was 0.888), clean electric 0.902,
rendered 1.000. GAPS keeps its published decoder. The real reverb pair and the Metallica intro were
not on this machine, so Basic Pitch stays the default until those are re-measured.

## Metallica intro re-timed (beat-tracked tempo)

The chart is written at 108 BPM, but the recording's intro plays at **99.4 BPM**. A beat tracker
on the audio gives 99.4 BPM over 19 s and 41 s windows, starting from either a 100 or a 108 prior.
Scored at 108, the reference drifted about 0.7 s by the end of the window, so every detector got
about 0.1. Tab 0 is now placed by lining up the chart's onset times with the audio's onset envelope,
which is pitch-blind and ignores every detector's notes. It lands 0.95 s before the old chroma anchor.
An F1 search over stretch and offset picks the same map for all three detectors (stretch 1.085–1.09,
offset −0.94 to −1.02), but it was only used as a cross-check.

| backend | intro note F1 | precision | recall |
| --- | --- | --- | --- |
| Basic Pitch | 0.458 | 0.330 | 0.750 |
| **Riley** | **0.873** | 1.000 | 0.775 |
| GAPS | 0.845 | 0.968 | 0.750 |
| YourMT3+ | 0.566 | 0.455 | 0.750 |

Riley now wins every measured category. The real reverb/clear pair still can't be scored,
because only the reverb take (take A) is on this machine. On take A, Riley's reverb check reads
heavy reverb: it finds 6.7× more onsets at threshold 0.3 than at 0.65, so it decodes at 0.65.
That is the same note explosion behind the old 0.16–0.18 result.

## Whole song: tab-named parts on One (private recording + tab)

`server/tab_align.py` lines the user's tab (5 guitar tracks, repeats played out) up with the full
recording. Over the intro the map is 0.17 s out on average against the beat-tracked reference.
Riley ran on the Demucs guitar stem, and its notes were scored against all five tab guitar parts.

| stretch | Riley note F1 | precision | recall |
| --- | --- | --- | --- |
| 0:00–3:30 (clean / acoustic) | 0.654 | 0.80 | 0.55 |
| 3:30–7:30 (heavy, distorted) | 0.027 | 0.16 | 0.01 |

The heavy half fails on transcription, not alignment. A local ±2.5 s shift search per 30 s
window never lifts F1 above 0.08. Riley writes 25–35 notes per 30 s there, where the tab has
about 400. At onset threshold 0.3, which writes ~5× more notes, it still reaches only F1 0.10
there. Basic Pitch scores 0.056 there and 0.511 in the first half.

Riley's reverb check also fires on this dry studio stem. Distortion swells the onset count
just as reverb does, so 74% of 20 s stretches decode at 0.65. A fixed 0.5 would score 0.695
in the first half. The check now decides per 20 s stretch instead of per file, which leaves the
simulated-room results unchanged. Telling reverb apart from distortion is still open.

## Tempo: double/half-time check against the mix

The breakdown takes its tempo from the drum and bass stems. On busy hi-hats that can lock onto
double time: one user song read 184.6 BPM, while its published tempo is about 97. The
drum-based estimate is now checked against the full mix. The candidates are both estimates
and their halves and doubles, scored on how strongly the mix repeats at the beat and at the
bar, with a gentle preference for 70–160 BPM.

| song (user files, full breakdown path) | listed | before | now |
| --- | --- | --- | --- |
| slow grunge ballad | ~97 | 184.6 | **94.9** |
| power ballad | 140 | 136.0 | 143.6 |
| hard-rock ballad | ~91 | 90.3 | 90.3 |
| post-grunge single | 146 (one site) | 129.2 | 129.2 (not an octave error; unresolved) |

GuitarSet, 360 clips with the tempo in each file name (mix only): correct within 4% went from
62.2% to 65.0%. Double-time errors fell from 7.5% to 2.8%, and half-time errors rose from 3.1%
to 5.3%. The rest are mostly 3:4 / 4:3 confusions in funk and jazz comping.

## Reverb vs distortion: a negative result

Note tails were measured in dB/s at each note's own pitch over the 300 ms after it ends:

- Clean clips: dry −50 to −65, simulated hall −9 to −17, very wet −3 to −5.
- One's dry studio guitar stem: −13. Distortion sustains like a hall.
- The heavy half: −7.
- The user's reverb take: −9.

So tail decay cannot separate them either, and neither can the onset swell or the tone
estimate. Riley keeps the per-20 s onset-swell rule. Its known cost is the dry first half of
One: 0.654 against 0.695 with a fixed 0.5.

## Heavy sections: not a separation leak

In One's heavy half the Demucs 'other' stem is silent (RMS 0.000 against 0.191 for guitar),
so the guitar is not leaking into 'other'. Riley's note F1 against the aligned tab:

| input | onset | 0–3:30 | 3:30–7:30 |
| --- | --- | --- | --- |
| guitar stem | 0.5 | 0.695 | 0.082 |
| guitar + other | 0.5 | 0.692 | 0.083 |
| guitar + other | 0.3 | 0.660 | 0.105 |
| full mix (no separation) | 0.5 | 0.604 | 0.027 |

Separation is doing its job: it beats the raw mix in both halves. The failure is
transcription of dense, double-tracked high-gain playing (the chart's tempo jumps to 216 BPM
there). No released transcriber here was trained on that. The realistic fix is training data:
amp-rendered guitar from tabs with known notes, which the app can already render, used to
fine-tune Riley.

## Fine-tuning Riley on amp-rendered guitar: not adopted

The model was fine-tuned for 330 steps on 1,441 ten-second segments:
- GuitarSet players 00–04, re-amped through random crunch and high-gain chains.
- Original double-tracked riffs, rendered with a plucked-string model.
- The front end was frozen; 14.1M of 24.7M parameters were trained.

Held-out loss on the same kind of data fell from 0.0445 to 0.0293. On One, it got worse:

| Checkpoint | Clean half (0.5) | Heavy half (0.5) | Heavy, best threshold |
|---|---|---|---|
| Released | .695 | .082 | .104 (0.2) |
| Step 110 | .673 | .063 | |
| Step 220 | .663 | .040 | |
| Step 330 | .662 | .054 | .101 (0.1) |

The heavy half of One (aggregate, released model, threshold 0.5):
- **Note counts:** 1,273 notes heard against 4,762 in the tab.
- **Timing:** onset F1 is .45 when pitch is ignored, so the notes are found roughly in time.
- **Pitch:** pitch-class F1 is .22 and note F1 is .08. Pitch is where it fails: the heard median is MIDI 55, the tab's is 47, so the model is hearing distortion overtones and octaves.

Fine-tuning made the model more cautious (504 notes heard) without fixing pitch. The synthetic amp chains and plucked-string riffs don't transfer to a real heavy record. At every threshold, no checkpoint beats the released model on the heavy half, and every checkpoint is worse on the clean half, so the released weights stay.

The tools (`training/`) and the `FRETWORK_RILEY_CHECKPOINT` override stay for later attempts with real multitrack recordings that come with tabs.

## Tab library: the user's tabs against the user's recordings (private)

Seven tab/recording pairs, scored like One: the tab is lined up with the full mix, its guitar
tracks become the reference, and the detector runs on the Demucs guitar stem. Files stay in
`data/private/songs` (not in the repo); only aggregates are reported. The tabs are fan charts
and are not assumed exact.

| Song | Recording | Tuning shift found | Band tempo vs chart | Tab guitar notes | Riley (0.5) | Basic Pitch | Right pitch within 300 ms | Best / worst 30 s |
|---|---|---|---|---|---|---|---|---|
| Down in a Hole | 2:00 clip | 0 | 94% | 691 | .400 | .294 | .59 | .44 / .37 |
| 18 and Life | 2:31 clip | 0 | 100% | 823 | .227 | .243 | .60 | .61 / .15 |
| Every Rose Has Its Thorn | 1:53 clip | −1 | 97% | 991 | .213 | .168 | .43 | .54 / .11 |
| November Rain | 8:57 | −1 | 101% | 4,601 | .167 | .146 | .35 | .31 / .00 |
| Home Sweet Home | 4:54 | 0 | 100% | 819 | .164 | .156 | .56 | .27 / .08 |
| One (new full-band GP3) | 7:26 | 0 | 97% | 4,468 | .300 | .268 | .31 | .91 / .00 |
| One (one-guitar arrangement) | 7:26 | 0 | 94% | 2,868 | .221 | .182 | .27 | .85 / .01 |

What the new material showed:
- **Clips:** three recordings are about two minutes of a longer song. The old line fit needed
  60% of the tab inside the recording and failed on them. It now scores every offset (FFT
  cross-correlation) and needs 60% of the shorter of the two.
- **Tuning:** two charts are written a half step above the record. The line-up now tries
  ±1 and ±2 semitones and takes a shift only when it fits clearly better (0.03).
- **One, new full-band tab:** the clean half averages .76 per 30 s (the GP4 gave .695 over the
  same half), so this chart is the closer reference there. The heavy half is still .07.
- **Full-band ballads score low** (.16–.40) for every detector. These numbers mix three things
  that this test cannot separate: detector misses, strummed parts written as full six-string
  chords on every strum, and guitar that Demucs leaves in other stems (piano-led songs).
  "Right pitch within 300 ms" (.35–.60) is the looser view: about half of the tab's notes are
  heard near where the tab puts them.
- **Tab-only references:** For Whom the Bell Tolls and the Alice in Chains collection have no
  recording yet, so nothing is scored for them.

Riley stays ahead of Basic Pitch on five of the seven pairs; 18 and Life is within .02.

## Tab check: each tab note looked up in the recording

`server/tab_check.py` reads Riley's onset map at every lined-up tab note (its pitch, ±50 ms,
probability above 0.3). A control moves the same notes 150–400 ms off their times. A stretch
is "confirmed" when at least 60% of its notes are found and that is 30 points above the control.

**Known notes** (true notes against wrong ones; no line-up involved):

| Material | Notes | Real notes confirmed | Wrong pitch passed | Wrong time passed |
|---|---|---|---|---|
| EGSet12 amp solos (real miked amp) | 1,567 | 88.7% | 1.7% | 0.7% |
| Guitar-TECHS amp excerpts (real miked amp) | 1,948 | 71.6% | 0.1% | 1.0% |
| GuitarSet clean (pickup) | 1,379 | 91% | 2% | 6% |
| GuitarSet through simulated crunch | 1,536 | 87% | 1% | 4% |
| GuitarSet through simulated high gain | 1,332 | 76% | 2% | 15% |
| Original riffs through simulated amps | 1,946 | 81% | 0% | 3% |

A wrong fret in a tab is caught about 98% of the time; a note that is really played is missed
11–28% of the time. So "not found" on a single note is weak evidence; a whole stretch that is
not found is strong evidence.

**The user's tabs and recordings** (private, aggregates only; tab notes found / control):

| Song | Found | Control | Share of notes in confirmed / partly / not confirmed stretches |
|---|---|---|---|
| One (full-band GP3) | 47.5% | 16.5% | 45% / 0% / 55% |
| Down in a Hole (clip) | 60.2% | 29.8% | 32% / 48% / 20% |
| 18 and Life (clip) | 63.7% | 45.8% | 16% / 33% / 52% |
| Home Sweet Home | 60.6% | 50.1% | 0% / 29% / 71% |
| Every Rose Has Its Thorn (clip) | 40.2% | 29.0% | 0% / 34% / 66% |
| November Rain | 40.3% | 33.9% | 0% / 11% / 89% |

- **One:** 0:20–3:40 is confirmed (84% found, control 19%). 3:40 to the end is not (18% found,
  control 15%). The heavy half is still not checkable.
- **Strummed ballads:** the control is high (30–50%) because the same chord tones are struck
  again a moment later, so the check cannot tell the tab's strumming from another pattern on
  the same chords. Most of those songs come out "not confirmed" for that reason, not because
  the tabs are shown to be wrong.

### Line-up: tempo changes between sections

In One the band moves from about 101 to 112 BPM in the heavy half. One straight line plus a
±8 s warping band cannot follow that, and the old map compensated with a false jump. A
piecewise stage (40 s stretches, each fitted from its neighbour's tempo) follows it: the last
30 s of One now lock to the audio's attacks (pitch-blind onset strength 1.23 at the tab's
onsets against 0.46 just beside them; the old map gave 0.66 against 0.64).

On two short clips the piecewise stage alone made things worse (Down in a Hole found 56% →
36%), so `line_up` makes both maps and keeps the piecewise one only when the pitched-attack
agreement improves by more than 0.005. With that rule no song is worse than before: three use
the piecewise map (One, Every Rose, Home Sweet Home; found +2 to +4 points), three keep the
straight line. The 0.005 margin was set on these six songs.

The middle of One's heavy half (about 4:30–6:30) still does not lock at any nearby offset;
the chart there appears to have fewer bars than the recording (the map stretches it 10–23%).
That is not confirmed.

## Transcription check and take comparison: planted-error tests

Both tests use recordings whose notes are known and plant errors whose place is known, so the
scores need no human labels. GuitarSet player 05 (held out of all training; CC BY 4.0): its 30
rhythm parts and 30 solos. EGSet12 and Guitar-TECHS amp recordings (24 clips) were not used to
choose any threshold.

**Check this transcription** (`server/transcription_check.py`, `benchmarks/transcription_check_eval.py`).
The part's notes are rendered with the engine's playback and compared with the recording.
Planted: four seconds of notes removed, or moved to wrong pitches. Thresholds were chosen on
both GuitarSet halves together; the amp sets are the held-out check.

| Material | Removed stretch found | Wrong-pitch stretch found | Rest of the playing marked |
|---|---|---|---|
| GuitarSet solos | 98% | 100% | 10% |
| GuitarSet rhythm parts | 92% | 67% | 2% |
| Amp solos and excerpts (held out), true notes | 21/24 | 22/24 | 7–8% |
| Amp solos and excerpts (held out), Riley's notes | 21/24 | 21/24 | 8–10% |

A relative pitch-match test alone marked a quarter of correctly transcribed solos, because
two seconds of a single-note line match noisily; it is kept only as an absolute floor (0.2).
Wrong pitches inside strummed chords are the weakest case: moved chord tones often still
share pitches with the recording.

**Take comparison** (`server/compare.py`, `benchmarks/take_compare_eval.py`). The take is the
real recording transcribed by Riley; the reference is its true notes with planted mistakes
(a note added = the player missed it, removed = played an extra note, pitch moved 1–3
semitones, a chord moved 150 ms).

| | Rhythm parts | Solos | Amp recordings (held out) |
|---|---|---|---|
| Missed notes caught | 78% | 71% | 75% |
| Extra notes caught | 81% | 70% | 57% |
| Wrong notes caught | 84% | 89% | 75% |
| Early / late caught | 86% | 87% | 68% |
| False mistakes per 100 correctly played notes, before | 14.2 | 12.1 | 35.0 |
| ... after checking the recording before saying "missed" | **8.5** | **9.8** | **21.8** |
| False note-length remarks per 100 notes | 10.3 | 5.2 | 14.3 |

Most false mistakes are the detector's own errors showing through: a note it dropped looks
like a missed note. Before reporting "missed", the comparison now looks for the note in Riley's
onset map at its pitch and time (above 0.05). The threshold was set on the solos; the rhythm
parts and amp recordings did not inform it.

## Guitar inside a band mix, with exact notes (BabySlakh sample)

`training/slakh_data.py eval` on the first 11 songs with guitar of BabySlakh (the 20-song,
16 kHz sample of Slakh2100, CC BY 4.0; rendered from MIDI with sampled instruments, so the
notes are exact). Riley's note F1 against the true guitar notes:

| Riley hears | Mean F1 | Precision | Recall |
|---|---|---|---|
| The guitar stem on its own | .555 | .68 | .48 |
| The guitar after separation (htdemucs_6s) | .243 | .32 | .21 |
| The unseparated mix | .280 | .29 | .32 |

- The band mix costs more than half of what Riley gets on the guitar alone, and separation is
  no better than the raw mix. Same picture as the NIN multitrack.
- The stem-alone score is far below GuitarSet (.94): sampled "muted" and jazz guitar patches
  score near zero on their own, and some stems sound an octave from their MIDI.
  `label_check` (CQT only, no detector) corrects the octave or skips the track.
- Small sample, and 16 kHz audio upsampled for the separator; the full set is 44.1 kHz.

**YourMT3+ straight on the mix** (it is built to read whole bands), NIN "1,000,000", against
Riley's reading of the real guitar tracks: guitar-labelled notes F1 .035, all pitched notes
.042, where separate-then-Riley gets .170. One song; not pursued.

The plan for training on this material, with its frozen real-recording test, is in
`training/FULL_BAND_PLAN.md`.

## Training Riley on real recordings (MoisesDB): not adopted (17 Nov 2026)

The real-recording version of the band-mix training (`training/moises_data.py`,
`training/runpod/moises_run.sh`): 146 MoisesDB songs with electric guitar (CC BY-NC-SA 4.0),
split 106 train / 15 validation / 25 test (the frozen MoisesDB test above). Input: the mix
separated with BS-RoFormer SW and with Demucs, plus the guitar alone; labels: Riley's reading
of each song's own guitar tracks. 6,325 segments, 6,000 steps on a rented RTX 4090. The model
and threshold were to be chosen on the validation songs; the test songs and the user's seven
tabbed songs were scored once at the end.

Mean note F1, guitar separated with BS-RoFormer SW:

| | released, app decoding | released, 0.6 | trained step 1,000, 0.4 |
| --- | --- | --- | --- |
| validation (15 songs) | **0.723** | 0.707 | 0.702 |
| MoisesDB test (17 of 24 songs scored) | 0.764 | 0.770 | 0.759 |
| user's 7 songs (tab references) | 0.261 | 0.266 | 0.272 |

Validation loss was lowest at step 1,000 and rose after it. The validation songs choose the
released model, and the tests agree there is nothing to gain: the trained model is level on
MoisesDB and 0.011 ahead on the user's songs (ahead on 3 of 7). Not adopted.

Note on the MoisesDB references: they are the released model's own reading of the true guitar,
which favours the released model at its own decoding. The user's tabbed songs carry no such
bias and show the same picture.

With the earlier Slakh runs this closes the question for now: retraining the note detector,
on synthetic or on real band material, has not improved real recordings. The separator change
(BS-RoFormer SW, above) is the gain that holds up.

## Mega 53 guitar specialist vs htdemucs_6s on BabySlakh (23 Dec 2026)

Riley unchanged. First 60 s of the first 11 BabySlakh songs (CC BY 4.0, 16 kHz, upsampled
to 44.1 kHz for the separators). Note F1: exact pitch, offsets ignored, ±50 ms and ±100 ms.
The candidate is `bs_mega_53stem_guitar_mvsep.ckpt`, the single-stem guitar model behind the
MVSEP 8.25 dB guitar score. The open 53-stem multi-model's own guitar stem is 2.57 dB on that
leaderboard, below htdemucs_6s at 5.22 dB, so it was not run.

Track00009 has no guitar notes in its first 60 s, so it is left out of the note and SDR means.
Track00002 is kept: Riley scores 0 even on the true stem (a known sampled-patch miss).

| guitar given to Riley | mean F1 ±50 ms | mean F1 ±100 ms | mean SDR | mean SI-SDR | separator time, 60 s, CPU |
| --- | --- | --- | --- | --- | --- |
| true guitar stem | 0.633 | 0.671 | — | — | — |
| Demucs htdemucs_6s | 0.243 | 0.254 | 0.72 dB | −10.26 dB | 43 s |
| **Mega 53 guitar specialist** | **0.492** | **0.517** | **5.23 dB** | **2.02 dB** | **404 s** |
| unseparated mix | 0.296 | 0.301 | −6.28 dB | −6.14 dB | — |

Mega wins SDR on all 10 songs with notes, and note F1 on 8 of 10. Track00005 goes the other
way on F1 (0.449 to 0.403) even though its SDR rises (2.33 to 8.18 dB). On processors the
specialist takes about 9 times as long as Demucs. It is not a six-stem model, so the app
keeps Demucs for the other instruments.

The Demucs F1 of 0.243 matches the earlier 11-song BabySlakh figure (0.243) on the separated
guitar. The earlier run used whole songs; this one uses the first 60 s.

Licence, checked at the source: Demucs issue #327, maintainer, 23 May 2022: "The model weights
are not covered by the MIT license, and are provided only for scientific purposes." The Mega
training repository is MIT (Copyright 2024 Roman Solovyev). The v1.0.21 release page does not
add a separate weights licence, and the Hugging Face mirror used for the checkpoint has no
licence field.

Not the default: the mean gain is large, but the model is a guitar specialist rather than a
drop-in six-stem separator, one song loses note F1, and CPU time is about 9× Demucs.
`FRETWORK_SEPARATOR=mega` turns it on. Demucs stays selectable. The #93 full-band gate and the
#84 user-recording lock were skipped: those private files are not on this machine.

## Separators compared on real recordings (17 Nov 2026)

The same released Riley model, given the guitar from different separators. Two real-recording
tests:

- **The user's seven songs** (`benchmarks/fullband`: six scored against lined-up tabs, one
  multitrack). Mean note F1.
- **24 MoisesDB songs** (CC BY-NC-SA 4.0; real multitrack recordings with separate guitar
  tracks: 13 rock, 11 other styles; 15 with distorted guitar). Reference: Riley's reading of the
  song's own guitar tracks, so this measures how much each separator costs, as the NIN item
  does. Mean note F1 at onset threshold 0.5.

| guitar given to Riley | 7 songs, app decoding | 7 songs, 0.5 | MoisesDB, 0.5 |
| --- | --- | --- | --- |
| Demucs htdemucs_6s guitar (the app today) | 0.229 | 0.247 | 0.566 |
| Demucs guitar + other | | | 0.540 |
| **BS-RoFormer SW guitar** | **0.261** | **0.271** | **0.718** |
| BS-RoFormer SW guitar + other | 0.251 | 0.253 | 0.632 |
| becruily Mel-RoFormer guitar | | | 0.590 |
| no separation (whole mix) | 0.175 | 0.208 | 0.385 |

On MoisesDB, BS-RoFormer SW beats the current separator on all 24 songs (rock 0.592 to 0.678,
other styles 0.536 to 0.765). The ranking is the same at every threshold from 0.1 to 0.6. On the
user's songs it is ahead too, by a smaller margin (the tab references are coarse).

**This is the largest real-recording gain found so far, and it needs no retraining.**
Caveats before adopting it in the app:

- Licence: the BS-RoFormer SW checkpoint is published without a stated licence (the original
  author's account was removed; mirrors list it as unknown). Fine for private use; a problem for
  distributing it with the app.
- Speed: on processors alone it took about 27 minutes for a 4-minute song in an earlier test
  (two cores), several times slower than Demucs. With a graphics card it takes seconds.
- Run with `audio-separator` 0.48 (`-m BS-Roformer-SW.ckpt`); MSST's requirements downgrade
  `rotary-embedding-torch`, `beartype` and `librosa`, which breaks it and the engine. Keep them
  in separate environments.

## Training Riley on band mixes: full run, judged on real recordings (17 Nov 2026)

The full run of `training/FULL_BAND_PLAN.md` (`training/runpod/full_run.sh`): all 1,289
Slakh2100 training songs (CC BY 4.0) separated with the app's own separation, 79,008 ten-second
segments of separated guitar, raw mix and guitar alone; 20,000 steps of the recurrent and
output layers on a rented L40S (3.5 hours of training, about 7 hours and $7.80 in all).
The checkpoint and its onset threshold were chosen on Slakh validation songs only
(`training/runpod/pick.py`), before the real-recording test was run.

**Slakh validation (38 songs; threshold chosen on half, F1 on the other half):**

| model (threshold) | guitar alone | separated guitar | band mix |
| --- | --- | --- | --- |
| released (0.4 / 0.5 / 0.5) | 0.872 | 0.335 | 0.370 |
| step 12,500 (0.3 / 0.25 / 0.25) | 0.921 | 0.433 | 0.512 |
| step 20,000 (0.25 / 0.2 / 0.25) | 0.924 | 0.439 | 0.531 |

Step 20,000 was ahead of the released model on 37 of 38 songs, separated and mix alike.

**Real recordings (the frozen test, `benchmarks/fullband`):** seven commercial recordings, six
scored against the user's tabs lined up with the recording (`tabbed.py`) and one against its
own separate guitar tracks. Same separated guitar for both models; note F1 at 50 ms.

| song | released, app decoding | released, 0.5 | step 20,000, 0.2 |
| --- | --- | --- | --- |
| 18 and Life | 0.246 | 0.227 | 0.199 |
| Down in a Hole | 0.379 | 0.401 | 0.368 |
| Every Rose | 0.190 | 0.245 | 0.219 |
| Home Sweet Home | 0.179 | 0.176 | 0.183 |
| multitrack (NIN) | 0.169 | 0.191 | 0.122 |
| November Rain | 0.126 | 0.168 | 0.098 |
| One | 0.311 | 0.333 | 0.330 |
| **mean** | **0.229** | **0.249** | **0.217** |

**Not adopted.** Training on Slakh made the model much better on Slakh and slightly worse on
real records. On real recordings it becomes cautious: precision 0.36, recall 0.17 at its
chosen threshold, and the threshold that suits Slakh (0.2) is too high for real audio (its
mean rises to 0.244 at 0.1, still below the released model, and choosing 0.1 would be tuning
on the test). The early checkpoint at step 2,500 scored 0.251 at 0.2, level with the released
model: the longer the training on sampled instruments, the further it drifted from real
recordings. Validation loss on Slakh bottomed at step 12,500 and rose after it.

This is the same pattern as the amp-render fine-tune above, now on 1,289 songs and confirmed on
a test built before training. More synthetic data for the note detector is not the way to
better full-band transcription. What the numbers point to instead:

- The released detector loses most of its accuracy in separation (0.87 on the guitar alone,
  0.34 separated, on Slakh). The separator, not the detector, is where the loss is.
- Training material has to be real recordings: real guitars through real amps in real mixes,
  with notes known (tabs lined up with recordings, or multitracks).

Cost of the whole exercise (pilot and full run): about $10.80 of rented machines.

## Training Riley on band mixes: pilot on a rented graphics card (17 Nov 2026)

The pilot of `training/FULL_BAND_PLAN.md`: 147 Slakh2100 training songs (CC BY 4.0) separated
with the app's own separation, 6,032 ten-second segments of separated guitar and raw mix with
exact notes, 3,000 training steps of the recurrent and output layers. Scored on 29 Slakh
validation songs the training never saw. Note F1 at 50 ms.

At the app's own decoding (onset threshold 0.5, or 0.65 on reverberant audio):

| model | guitar alone | separated guitar | band mix |
| --- | --- | --- | --- |
| released | 0.814 | 0.374 | 0.348 |
| pilot, step 1500 | 0.659 | 0.238 | 0.247 |
| pilot, step 3000 | 0.728 | 0.271 | 0.311 |

The pilot model is worse here, but for one reason: on separated guitar its precision rose from
0.47 to 0.63 while its recall fell from 0.33 to 0.18. It reports fewer notes at the same
threshold. With the onset threshold swept (mean F1 over all 29 songs):

| onset threshold | 0.1 | 0.15 | 0.2 | 0.25 | 0.3 | 0.4 | 0.5 | 0.6 | 0.7 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| released, separated | 0.344 | 0.358 | 0.370 | 0.378 | 0.386 | 0.396 | 0.401 | 0.368* | 0.316* |
| pilot, separated | 0.433 | 0.444 | 0.451 | 0.453 | 0.446 | 0.416 | 0.369 | | |
| released, mix | 0.310 | 0.325 | 0.337 | 0.348 | 0.357 | 0.373 | 0.383 | 0.332* | 0.270* |
| pilot, mix | 0.457 | 0.468 | 0.474 | 0.475 | 0.473 | 0.459 | 0.427 | | |
| released, guitar alone | 0.802 | 0.815 | 0.824 | 0.828 | 0.831 | 0.835 | 0.832 | 0.804* | 0.754* |
| pilot, guitar alone | 0.827 | 0.838 | 0.843 | 0.845 | 0.843 | 0.833 | 0.806 | | |

\* 22 of the 29 songs (the machine was deleted before the last seven finished); on those 22 the
released model scored 0.376 separated at 0.5, so it does not improve above 0.5.

Threshold chosen on every second song, score reported on the others:

| model (chosen threshold) | guitar alone | separated guitar | band mix |
| --- | --- | --- | --- |
| released (0.4 / 0.5 / 0.5) | 0.856 | 0.342 | 0.357 |
| pilot step 3000 (0.25 / 0.25 / 0.3) | 0.857 | 0.401 | 0.419 |

At 0.25 the pilot model beats the released one on 25 of 29 songs on separated guitar and 26 of
29 on the mix.

What this does and does not show:

- Training on separated band material helps on held-out songs of the same kind: about +0.06 on
  separated guitar and on the mix, with no loss on guitar alone, from 147 songs and 39 minutes.
- It is **not** evidence about real records. Slakh is sampled instruments; the earlier
  amp-render fine-tune also improved on its own kind of material and made a real record worse.
  The pilot checkpoint was not kept (the machine had no route to copy it out), so it was not
  run against the frozen real-recording test.
- The app's fixed onset thresholds are tuned to the released model. Any retrained model must
  have its threshold chosen on validation songs first, or it will be misjudged, as this one was
  for the first hour. The earlier "fine-tune made One worse" result was judged at the fixed
  thresholds and may be partly this effect; it has not been re-checked.
- Cost: one A40 at $0.59/hour for 5 hours, about $3. About 50 minutes of that was a slow
  single-connection download and two set-up faults (separation and scoring on processors,
  thread over-subscription), now fixed in the plan and in `training/slakh_data.py`.

## CPU time

Seconds of wall clock per minute of audio, around the transcribe call, on this CPU. The first clip of Riley and of GAPS includes the weight load.

- basic_pitch: 0.6–3.0 s per minute of audio
- riley: 9.0–30.0 s per minute of audio
- gaps: 9.8–33.9 s per minute of audio

## Where a backend is worse on a clip

Category means hide this. A drop of more than 0.005 against Basic Pitch:

- `riley` user_reverb_w0 (reverb_clear): 0.157 vs Basic Pitch 0.379 (-0.223)
- `riley` user_reverb_w1 (reverb_clear): 0.177 vs Basic Pitch 0.434 (-0.257)
- `gaps` ks_dist_chug (rendered): 0.143 vs Basic Pitch 1.000 (-0.857)
- `gaps` user_reverb_w0 (reverb_clear): 0.319 vs Basic Pitch 0.379 (-0.061)
- `gaps` user_reverb_w1 (reverb_clear): 0.229 vs Basic Pitch 0.434 (-0.205)

## Clips

### basic_pitch

| clip | category | note F1 | onset F1 | pitch recall @300ms | cross F1 | s / min audio |
| --- | --- | --- | --- | --- | --- | --- |
| gs_rock_solo | solo_acoustic | 0.873 | 0.883 | 0.899 |  | 2.980 |
| gs_funk_solo | solo_acoustic | 0.761 | 0.814 | 0.783 |  | 0.700 |
| gs_jazz_comp | solo_acoustic | 0.810 | 0.861 | 0.794 |  | 0.640 |
| ks_clean_scale | rendered | 0.941 | 0.941 | 1.000 |  | 0.800 |
| ks_dist_chug | rendered | 1.000 | 1.000 | 1.000 |  | 1.390 |
| ks_clear | reverb_clear | 1.000 | 1.000 | 1.000 |  | 0.980 |
| ks_reverb | reverb_clear | 1.000 | 1.000 | 1.000 | 1.000 | 0.960 |
| idmt_nocturneNr2 | clean_electric | 0.756 | 0.889 | 0.850 |  | 0.670 |
| idmt_pathetique_mono | clean_electric | 0.947 | 0.947 | 1.000 |  | 0.570 |
| idmt_pathetique_poly | clean_electric | 0.750 | 0.900 | 0.833 |  | 1.230 |
| idmt_promenade_mono | clean_electric | 1.000 | 1.000 | 1.000 |  | 0.600 |
| idmt_quintfall | clean_electric | 0.667 | 0.783 | 0.862 |  | 0.600 |
| user_reverb_w0 | reverb_clear |  |  |  | 0.379 | 1.080 |
| user_reverb_w1 | reverb_clear |  |  |  | 0.434 | 1.030 |
| metallica_one_intro | full_band_intro | 0.083 | 0.206 | 0.500 |  | 1.210 |

### riley

| clip | category | note F1 | onset F1 | pitch recall @300ms | cross F1 | s / min audio |
| --- | --- | --- | --- | --- | --- | --- |
| gs_rock_solo | solo_acoustic | 0.922 | 0.942 | 0.980 |  | 17.320 |
| gs_funk_solo | solo_acoustic | 0.817 | 0.867 | 0.867 |  | 13.100 |
| gs_jazz_comp | solo_acoustic | 0.925 | 0.928 | 0.952 |  | 12.520 |
| ks_clean_scale | rendered | 1.000 | 1.000 | 1.000 |  | 13.290 |
| ks_dist_chug | rendered | 1.000 | 1.000 | 1.000 |  | 30.020 |
| ks_clear | reverb_clear | 1.000 | 1.000 | 1.000 |  | 17.900 |
| ks_reverb | reverb_clear | 1.000 | 1.000 | 1.000 | 1.000 | 17.200 |
| idmt_nocturneNr2 | clean_electric | 0.829 | 0.927 | 0.850 |  | 9.030 |
| idmt_pathetique_mono | clean_electric | 1.000 | 1.000 | 1.000 |  | 13.360 |
| idmt_pathetique_poly | clean_electric | 0.833 | 1.000 | 0.833 |  | 28.150 |
| idmt_promenade_mono | clean_electric | 1.000 | 1.000 | 1.000 |  | 16.940 |
| idmt_quintfall | clean_electric | 0.848 | 0.949 | 0.897 |  | 11.410 |
| user_reverb_w0 | reverb_clear |  |  |  | 0.157 | 25.080 |
| user_reverb_w1 | reverb_clear |  |  |  | 0.177 | 23.030 |
| metallica_one_intro | full_band_intro | 0.119 | 0.269 | 0.425 |  | 27.840 |

### gaps

| clip | category | note F1 | onset F1 | pitch recall @300ms | cross F1 | s / min audio |
| --- | --- | --- | --- | --- | --- | --- |
| gs_rock_solo | solo_acoustic | 0.907 | 0.927 | 0.950 |  | 20.320 |
| gs_funk_solo | solo_acoustic | 0.793 | 0.845 | 0.800 |  | 15.300 |
| gs_jazz_comp | solo_acoustic | 0.908 | 0.924 | 0.905 |  | 14.820 |
| ks_clean_scale | rendered | 1.000 | 1.000 | 1.000 |  | 15.200 |
| ks_dist_chug | rendered | 0.143 | 0.286 | 0.083 |  | 33.890 |
| ks_clear | reverb_clear | 1.000 | 1.000 | 1.000 |  | 18.840 |
| ks_reverb | reverb_clear | 1.000 | 1.000 | 1.000 | 1.000 | 21.490 |
| idmt_nocturneNr2 | clean_electric | 0.850 | 0.950 | 0.850 |  | 9.810 |
| idmt_pathetique_mono | clean_electric | 1.000 | 1.000 | 1.000 |  | 13.680 |
| idmt_pathetique_poly | clean_electric | 0.833 | 1.000 | 0.833 |  | 26.070 |
| idmt_promenade_mono | clean_electric | 1.000 | 1.000 | 1.000 |  | 14.110 |
| idmt_quintfall | clean_electric | 0.814 | 0.949 | 0.828 |  | 12.010 |
| user_reverb_w0 | reverb_clear |  |  |  | 0.319 | 28.090 |
| user_reverb_w1 | reverb_clear |  |  |  | 0.229 | 26.460 |
| metallica_one_intro | full_band_intro | 0.121 | 0.273 | 0.400 |  | 25.180 |

## Licenses and what was not run

- Basic Pitch: Apache-2.0, ONNX, default.
- Riley guitar-fl and GAPS: MIT weights and wrapper; Kong CRNN inference is Apache-2.0. Optional (`requirements-transcription-extras.txt`). Decoder thresholds are the published 0.3/0.3/0.1, not fit here.
- YourMT3+: built in (server/yourmt3, Apache-2.0); see its section above.
- GuitarSet excerpts: CC BY 4.0, Xi et al., ISMIR 2018. Player 05.
- IDMT-SMT-Guitar: CC BY-NC-ND 4.0. Audio is local only. These pieces are clean direct-input electric, not amp distortion.
- EGDB / EGDB-PG: the paired clean-and-amp set was not downloaded (the public FLAC bundle is 135 GB; the original set is on request).
- Carcassi: `ground_truth_aligned_to_recording.mid` is in the tree. The recording it was aligned to was not in the attachment and was not found. A different public performance was not substituted.
- Metallica and the user AAC takes: local only, not committed.

## Real miked-amp electric (EGSet12 and Guitar-TECHS excerpts)

Added as gate material. Audio is not in the repo. The numbers below are the
locked floors in `reference/electric_baseline.json`. A later transcription may
score higher. A clip that falls by more than 0.02, or a category mean that
falls by more than 0.01, fails `test_electric_sets_do_not_drop_below_the_locked_baseline`
when the files are on disk. Without the files that test skips.

Same transcribe entry as the rest of this library: Basic Pitch at 0.6/0.4, Riley
with its reverb-aware decoder. No chart is an input. Song-level ghost suppression
and missed-note pickup are not in this score. The default transcriber is unchanged.
EGDB's high-gain pairs are still unmeasured, so this does not clear that gap.

Both sets are CC BY 4.0, for evaluation only.

- EGSet12: Pedroza, Abreu, Corey, and Roman, DAFx 2024. https://zenodo.org/records/11406378. doi:10.48550/arXiv.2405.14679. All 12 miked-amp solos, no other effects. Reference is the JAMS `note_midi` annotations (one per string).
- Guitar-TECHS excerpts: Pedroza, Abreu, Corey, and Roman, ICASSP 2025. https://zenodo.org/records/14963133 and https://guitar-techs.github.io/. doi:10.1109/ICASSP49660.2025.10887996. Only `P3_music.zip` (the 12 musical excerpts, about 8 minutes). Not the 4.1 GB of techniques, chords, and scales.

The authors warn of up to 100 ms misalignment. Each clip has one frozen lag from
a pitch-blind onset-envelope correlation inside ±100 ms (`electric_alignment.json`).
It is not chosen by note F1. EGSet12 landed at +8 to +24 ms. Guitar-TECHS miked
amp landed at −5 to −21 ms (mean absolute 10.4 ms). Direct input was 13.1 ms and
no stronger, so the gate scores the miked amp. Note F1 at ±100 ms is locked
beside ±50 ms.

| backend | amp solo F1@50 | amp solo F1@100 | amp excerpt F1@50 | amp excerpt F1@100 |
| --- | --- | --- | --- | --- |
| basic_pitch | 0.828 | 0.851 | 0.663 | 0.675 |
| riley | 0.893 | 0.914 | 0.772 | 0.780 |

Riley is ahead on both sets. That does not switch the default: it was already
Riley when the package is installed, and the unmeasured EGDB and Carcassi gaps
remain.

Per clip, note F1 at ±50 ms. The ±100 ms number is in parentheses when it differs.

### basic_pitch

| clip | F1@50 (F1@100) | onset F1 | pitch recall @300ms | notes ref/est |
| --- | --- | --- | --- | --- |
| egset_01 | 0.906 | 0.906 | 0.989 | 92/109 |
| egset_02 | 0.762 | 0.767 | 0.636 | 242/162 |
| egset_03 | 0.682 (0.832) | 0.694 | 0.949 | 78/95 |
| egset_04 | 0.771 (0.792) | 0.785 | 0.671 | 170/118 |
| egset_05 | 0.902 (0.930) | 0.902 | 0.990 | 102/113 |
| egset_06 | 0.562 (0.595) | 0.648 | 0.530 | 370/238 |
| egset_07 | 0.932 | 0.947 | 0.969 | 64/69 |
| egset_08 | 0.964 | 0.964 | 0.964 | 84/84 |
| egset_09 | 0.916 | 0.916 | 0.933 | 89/90 |
| egset_10 | 0.872 (0.899) | 0.872 | 0.972 | 71/78 |
| egset_11 | 0.738 (0.757) | 0.878 | 0.845 | 103/111 |
| egset_12 | 0.929 | 0.929 | 0.951 | 82/86 |
| techs_01 | 0.764 (0.773) | 0.778 | 0.723 | 235/192 |
| techs_02 | 0.775 | 0.808 | 0.741 | 224/199 |
| techs_03 | 0.615 (0.644) | 0.664 | 0.859 | 78/130 |
| techs_04 | 0.686 (0.702) | 0.734 | 0.789 | 175/204 |
| techs_05 | 0.700 (0.722) | 0.722 | 0.750 | 88/92 |
| techs_06 | 0.662 (0.667) | 0.685 | 0.534 | 275/160 |
| techs_07 | 0.534 (0.543) | 0.552 | 0.408 | 147/74 |
| techs_08 | 0.659 (0.674) | 0.705 | 0.627 | 142/116 |
| techs_09 | 0.674 (0.682) | 0.722 | 0.836 | 104/151 |
| techs_10 | 0.521 (0.533) | 0.599 | 0.754 | 191/323 |
| techs_11 | 0.671 (0.695) | 0.695 | 0.563 | 103/64 |
| techs_12 | 0.692 | 0.704 | 0.637 | 182/139 |

### riley

| clip | F1@50 (F1@100) | onset F1 | pitch recall @300ms | notes ref/est |
| --- | --- | --- | --- | --- |
| egset_01 | 0.994 | 0.994 | 0.989 | 92/91 |
| egset_02 | 0.869 | 0.913 | 0.806 | 242/207 |
| egset_03 | 0.776 (0.921) | 0.790 | 0.936 | 78/74 |
| egset_04 | 0.931 | 0.931 | 0.876 | 170/150 |
| egset_05 | 0.956 (0.975) | 0.956 | 0.990 | 102/101 |
| egset_06 | 0.642 (0.656) | 0.688 | 0.505 | 370/200 |
| egset_07 | 0.985 | 0.985 | 1.000 | 64/66 |
| egset_08 | 0.950 | 0.950 | 0.905 | 84/76 |
| egset_09 | 0.929 | 0.929 | 0.888 | 89/81 |
| egset_10 | 0.929 (0.957) | 0.929 | 0.972 | 71/69 |
| egset_11 | 0.794 (0.813) | 0.938 | 0.854 | 103/106 |
| egset_12 | 0.958 (0.982) | 0.958 | 0.988 | 82/83 |
| techs_01 | 0.773 (0.798) | 0.798 | 0.672 | 235/161 |
| techs_02 | 0.950 (0.959) | 0.954 | 0.938 | 224/214 |
| techs_03 | 0.918 (0.932) | 0.932 | 0.872 | 78/68 |
| techs_04 | 0.869 | 0.888 | 0.823 | 175/154 |
| techs_05 | 0.797 | 0.797 | 0.670 | 88/60 |
| techs_06 | 0.656 (0.660) | 0.675 | 0.506 | 275/143 |
| techs_07 | 0.440 (0.461) | 0.461 | 0.299 | 147/44 |
| techs_08 | 0.655 (0.664) | 0.691 | 0.528 | 142/81 |
| techs_09 | 0.895 | 0.895 | 0.817 | 104/86 |
| techs_10 | 0.806 | 0.806 | 0.686 | 191/134 |
| techs_11 | 0.767 (0.779) | 0.779 | 0.660 | 103/69 |
| techs_12 | 0.733 (0.740) | 0.747 | 0.593 | 182/110 |

Download with `python -m benchmarks.regression.download` from `guitar-lab/`.
