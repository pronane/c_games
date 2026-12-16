#include "period_break.h"

#include <stdio.h>
#include <string.h>

/* The fade is shorter than the gap between lines, so each line finishes arriving before
   the next one starts: a viewer reads one thing at a time instead of watching a paragraph
   materialise. */
#define PB_BEAT_GAP 0.40f
#define PB_BEAT_FADE 0.20f

static void pb_copy(char *dst, size_t size, const char *src)
{
    if (size == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, size, "%s", src);
}

void pb_init(PbSequence *seq)
{
    if (!seq) return;
    memset(seq, 0, sizeof *seq);
    seq->kind = PB_NONE;
}

static int pb_total_points(const PbSnapshot *s, int team)
{
    return team ? s->away_goals * 3 + s->away_points : s->home_goals * 3 + s->home_points;
}

const char *pb_kind_name(PbKind kind)
{
    switch (kind) {
    case PB_HALF_TIME:  return "half-time";
    case PB_EXTRA_TIME: return "extra-time";
    case PB_SHOOTOUT:   return "shootout";
    case PB_FULL_TIME:  return "full-time";
    default:            return "none";
    }
}

/* The headline is the sentence a commentator would say over the panel: who is ahead and
   by how much. It is computed, not typed, so a 1-11 to 0-12 half says "a point" rather
   than whatever was hard-coded. */
static void pb_build_headline(PbSequence *seq, const PbSnapshot *s)
{
    int ha = pb_total_points(s, 0), aw = pb_total_points(s, 1);
    const char *at_break = seq->kind == PB_HALF_TIME ? " at half-time" : "";
    if (ha == aw) {
        if (ha == 0) pb_copy(seq->headline, sizeof seq->headline, "No score yet");
        else snprintf(seq->headline, sizeof seq->headline, "Level%s on %d points", at_break, ha);
        return;
    }
    {
        const char *lead = ha > aw ? s->home_name : s->away_name;
        int diff = ha > aw ? ha - aw : aw - ha;
        const char *unit = diff == 1 ? "point" : "points";
        if (seq->kind == PB_FULL_TIME && (s->shootout || s->extra_time))
            snprintf(seq->headline, sizeof seq->headline, "%.20s lead by %d %s after extra time",
                     lead, diff, unit);
        else
            snprintf(seq->headline, sizeof seq->headline, "%.20s lead by %d %s%s", lead, diff, unit, at_break);
    }
}

static void pb_build(PbSequence *seq, const PbSnapshot *s)
{
    int ha = pb_total_points(s, 0), aw = pb_total_points(s, 1);
    const char *name_a = s->home_name, *name_b = s->away_name;

    pb_copy(seq->title, sizeof seq->title,
            seq->kind == PB_HALF_TIME  ? "HALF-TIME" :
            seq->kind == PB_EXTRA_TIME ? "EXTRA TIME" :
            seq->kind == PB_SHOOTOUT   ? "65 METRE SHOOTOUT" : "FULL TIME");

    snprintf(seq->home_line, sizeof seq->home_line, "%s  %d-%02d  (%d)", name_a,
             s->home_goals, s->home_points, ha);
    snprintf(seq->away_line, sizeof seq->away_line, "%s  %d-%02d  (%d)", name_b,
             s->away_goals, s->away_points, aw);

    pb_build_headline(seq, s);

    /* Names are clipped here: the card count is the point of the line, and a long county
       name must not push the numbers off the end of it. */
    snprintf(seq->cards_line, sizeof seq->cards_line, "Cards   %.14s Y%d B%d R%d   %.14s Y%d B%d R%d",
             name_a, s->home_cards[0], s->home_cards[1], s->home_cards[2],
             name_b, s->away_cards[0], s->away_cards[1], s->away_cards[2]);

    switch (seq->kind) {
    case PB_HALF_TIME:  pb_copy(seq->note, sizeof seq->note, "Second half to come"); break;
    case PB_EXTRA_TIME: pb_copy(seq->note, sizeof seq->note, "Extra time - two ten-minute periods"); break;
    case PB_SHOOTOUT:   pb_copy(seq->note, sizeof seq->note, "65 metre shootout decides it"); break;
    default:
        if (ha == aw) pb_copy(seq->note, sizeof seq->note, "Match drawn");
        else snprintf(seq->note, sizeof seq->note, "%s win!", ha > aw ? name_a : name_b);
        break;
    }
}

void pb_begin(PbSequence *seq, PbKind kind, const PbSnapshot *snap)
{
    if (!seq || !snap) return;
    if (pb_active(seq)) seq->replaced++;
    seq->kind = kind;
    seq->t = 0.0f;
    seq->snap = *snap;
    switch (kind) {
    case PB_HALF_TIME:  seq->in = 0.5f; seq->hold = 4.5f; seq->out = 1.0f; break;
    case PB_EXTRA_TIME: seq->in = 0.5f; seq->hold = 3.5f; seq->out = 1.0f; break;
    case PB_SHOOTOUT:   seq->in = 0.5f; seq->hold = 4.5f; seq->out = 1.0f; break;
    case PB_FULL_TIME:  seq->in = 0.6f; seq->hold = 7.4f; seq->out = 1.0f; break;
    default:            seq->in = 0.0f; seq->hold = 0.0f; seq->out = 0.0f; break;
    }
    seq->shown++;
    pb_build(seq, snap);
}

void pb_update(PbSequence *seq, float dt)
{
    if (!seq || seq->kind == PB_NONE) return;
    if (dt < 0.0f) dt = 0.0f;
    seq->t += dt;
    if (seq->t >= pb_total(seq)) {
        /* The sequence is over: the kind clears, so a caller asking "is a break on
           screen" gets no for an answer once the last line has left. */
        seq->kind = PB_NONE;
        seq->t = 0.0f;
    }
}

float pb_total(const PbSequence *seq)
{
    if (!seq) return 0.0f;
    return seq->in + seq->hold + seq->out;
}

int pb_active(const PbSequence *seq)
{
    return seq && seq->kind != PB_NONE;
}

int pb_done(const PbSequence *seq)
{
    return !pb_active(seq) || seq->t >= pb_total(seq);
}

float pb_alpha(const PbSequence *seq)
{
    if (!pb_active(seq)) return 0.0f;
    float total = pb_total(seq);
    if (total <= 0.0f) return 0.0f;
    if (seq->t < seq->in) return seq->in > 0.0f ? seq->t / seq->in : 1.0f;
    if (seq->t > seq->in + seq->hold) {
        float left = total - seq->t;
        float a = seq->out > 0.0f ? left / seq->out : 0.0f;
        return a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
    }
    return 1.0f;
}

float pb_beat_alpha(const PbSequence *seq, int beat)
{
    if (!pb_active(seq) || beat < 0 || beat >= PB_BEATS) return 0.0f;
    if (!pb_line(seq, beat)) return 0.0f;
    float start = 0.1f + beat * PB_BEAT_GAP;
    if (seq->t <= start) return 0.0f;
    float a = (seq->t - start) / PB_BEAT_FADE;
    if (a > 1.0f) a = 1.0f;
    return a * pb_alpha(seq);
}

int pb_beat_started(const PbSequence *seq, int beat)
{
    if (!pb_active(seq) || beat < 0 || beat >= PB_BEATS) return 0;
    return seq->t > 0.1f + beat * PB_BEAT_GAP;
}

const char *pb_line(const PbSequence *seq, int beat)
{
    if (!seq || !pb_active(seq)) return NULL;
    switch (beat) {
    case 0: return seq->title[0] ? seq->title : NULL;
    case 1: return seq->home_line[0] ? seq->home_line : NULL;
    case 2: return seq->away_line[0] ? seq->away_line : NULL;
    case 3: return seq->headline[0] ? seq->headline : NULL;
    case 4: return seq->cards_line[0] ? seq->cards_line : NULL;
    case 5: return seq->note[0] ? seq->note : NULL;
    default: return NULL;
    }
}
