/* Lower-third cards (#705).
 *
 * A broadcast does not just show a scorebug; it names people. A scorer, a player
 * booked, a substitution - each is a card that slides up from the bottom of the frame,
 * holds long enough to read, and leaves. That is a timing envelope with content in it,
 * which is testable, so it lives here rather than being three timers inside a draw call.
 *
 * This module owns the envelope and the content buffers. It does not own the colours,
 * the font or the position: those are the game's, because they are the picture.
 *
 * The rules:
 *   - a card slides in over `in`, holds for `hold`, slides out over `out`, then stops
 *     existing - `lt_visible` goes false and `kind` returns to LT_KIND_NONE;
 *   - showing a new card while one is on screen takes the screen over at once rather
 *     than queueing: on television the later event is the one the viewer has not seen;
 *   - the envelope is monotonic in each phase, so a card never flickers mid-slide;
 *   - text is copied with snprintf, so an over-long name truncates instead of
 *     overflowing a HUD string.
 */
#ifndef LOWER_THIRD_H
#define LOWER_THIRD_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LT_KIND_NONE = 0,
    LT_KIND_PLAYER,   /* a person: name, role, team */
    LT_KIND_EVENT,    /* a thing that happened, credited to a person or a team */
    LT_KIND_COUNT
} LtKind;

#define LT_TITLE_MAX    48
#define LT_SUBTITLE_MAX 72
#define LT_FOOTER_MAX   32

#define LT_DEFAULT_IN   0.35f
#define LT_DEFAULT_HOLD 3.20f
#define LT_DEFAULT_OUT  0.45f

typedef struct {
    LtKind kind;
    char title[LT_TITLE_MAX];
    char subtitle[LT_SUBTITLE_MAX];
    char footer[LT_FOOTER_MAX];
    int accent;         /* colour slot, 0..2: home, away, neutral */
    float t;            /* seconds since this content was shown */
    float in, hold, out;
    unsigned shown;     /* cards played since init */
    unsigned interrupted; /* cards that replaced one still on screen */
} LtCard;

void lt_init(LtCard *card);

/* Show a card. Copies the strings; NUL-terminates inside the buffers. */
void lt_show(LtCard *card, LtKind kind, const char *title, const char *subtitle,
             const char *footer, int accent);

/* Advance by dt of wall time. A finished card clears itself. */
void lt_update(LtCard *card, float dt);

/* 0..1: the slide. 0 means off screen, 1 means fully in. */
float lt_envelope(const LtCard *card);

/* True while there is a card to draw at all - from the first frame of the slide to the
 * last. How far in it is, is lt_envelope's answer. */
int lt_visible(const LtCard *card);

/* Total life of the current card: in + hold + out. */
float lt_lifetime(const LtCard *card);

const char *lt_kind_name(LtKind kind);

#ifdef __cplusplus
}
#endif

#endif /* LOWER_THIRD_H */
