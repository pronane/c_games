/* Half-time and full-time sequences (#705).
 *
 * The break panel already existed as a static block of text drawn for 3.5 seconds. A
 * broadcast sequence is not a block of text: it is a series of lines that arrive one
 * after another while the picture dims, long enough to read, and then it clears. That is a
 * schedule, which is testable, so the schedule lives here.
 *
 * The rules:
 *   - half-time runs 6 s (in 0.5, hold 4.5, out 1.0); full-time 9 s (in 0.6, hold 7.4,
 *     out 1.0), because the result is the thing a viewer came for;
 *   - the lines arrive in order, each one 0.35 s behind the last, and a line is never
 *     visible before its own start;
 *   - the headline is computed from the score, so "lead by 3" is a test and not a hope;
 *   - nothing here decides when the match resumes. It is a picture of a break, not the
 *     break.
 */
#ifndef PERIOD_BREAK_H
#define PERIOD_BREAK_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PB_NONE = 0,
    PB_HALF_TIME,
    PB_EXTRA_TIME,
    PB_SHOOTOUT,
    PB_FULL_TIME,
    PB_COUNT
} PbKind;

#define PB_NAME_MAX  28
#define PB_LINE_MAX  64
#define PB_BEATS     6   /* title, home, away, headline, cards, note */

typedef struct {
    char home_name[PB_NAME_MAX];
    char away_name[PB_NAME_MAX];
    int home_goals, home_points, away_goals, away_points;
    int home_cards[3], away_cards[3];   /* yellow, black, red */
    int extra_time;                     /* the match went to extra time */
    int shootout;                       /* it went to a 65 m shootout */
} PbSnapshot;

typedef struct {
    PbKind kind;
    float t;
    float in, hold, out;
    PbSnapshot snap;
    char title[PB_LINE_MAX];        /* "HALF-TIME" */
    char home_line[PB_LINE_MAX];    /* "Cork        1-04 (7)" */
    char away_line[PB_LINE_MAX];
    char headline[PB_LINE_MAX];     /* "Cork lead by 3" */
    char cards_line[PB_LINE_MAX];
    char note[PB_LINE_MAX];         /* "Second half to come" / "Cork win!" */
    unsigned shown;      /* sequences played since init */
    unsigned replaced;   /* sequences that took the screen from one still running */
} PbSequence;

void pb_init(PbSequence *seq);

/* Start a sequence from a snapshot. Builds every line, including the headline, so the
 * caller passes numbers and names and the sentences are made and tested here. */
void pb_begin(PbSequence *seq, PbKind kind, const PbSnapshot *snap);

void pb_update(PbSequence *seq, float dt);

int pb_active(const PbSequence *seq);
int pb_done(const PbSequence *seq);        /* past its last beat and its tail */
float pb_total(const PbSequence *seq);     /* in + hold + out */
float pb_alpha(const PbSequence *seq);     /* the backdrop, 0..1 */
float pb_beat_alpha(const PbSequence *seq, int beat);  /* 0..1 for one staged line */
int pb_beat_started(const PbSequence *seq, int beat);
const char *pb_line(const PbSequence *seq, int beat);  /* NULL when there is no such line */
const char *pb_kind_name(PbKind kind);

#ifdef __cplusplus
}
#endif

#endif /* PERIOD_BREAK_H */
