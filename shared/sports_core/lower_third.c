#include "lower_third.h"

#include <stdio.h>
#include <string.h>

static void lt_copy(char *dst, size_t size, const char *src)
{
    if (size == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, size, "%s", src);
}

void lt_init(LtCard *card)
{
    if (!card) return;
    memset(card, 0, sizeof *card);
    card->kind = LT_KIND_NONE;
    card->in = LT_DEFAULT_IN;
    card->hold = LT_DEFAULT_HOLD;
    card->out = LT_DEFAULT_OUT;
}

void lt_show(LtCard *card, LtKind kind, const char *title, const char *subtitle,
             const char *footer, int accent)
{
    if (!card) return;
    if (lt_visible(card)) card->interrupted++;
    card->kind = kind;
    lt_copy(card->title, sizeof card->title, title);
    lt_copy(card->subtitle, sizeof card->subtitle, subtitle);
    lt_copy(card->footer, sizeof card->footer, footer);
    card->accent = accent;
    card->t = 0.0f;
    card->shown++;
}

void lt_update(LtCard *card, float dt)
{
    if (!card || card->kind == LT_KIND_NONE) return;
    if (dt < 0.0f) dt = 0.0f;
    card->t += dt;
    if (card->t >= lt_lifetime(card)) {
        /* The card is over: the content goes with it, so nothing stale is drawn. */
        card->t = 0.0f;
        card->kind = LT_KIND_NONE;
        card->title[0] = '\0';
        card->subtitle[0] = '\0';
        card->footer[0] = '\0';
    }
}

float lt_lifetime(const LtCard *card)
{
    if (!card) return 0.0f;
    return card->in + card->hold + card->out;
}

float lt_envelope(const LtCard *card)
{
    if (!card || card->kind == LT_KIND_NONE) return 0.0f;
    if (card->in > 0.0f && card->t < card->in) return card->t / card->in;
    if (card->t < card->in + card->hold) return 1.0f;
    {
        float left = lt_lifetime(card) - card->t;
        if (card->out <= 0.0f) return 0.0f;
        if (left <= 0.0f) return 0.0f;
        return left / card->out;
    }
}

int lt_visible(const LtCard *card)
{
    /* "Is there a card" not "is it fully on screen": at the first frame of the slide
       the envelope is still 0, and a drawer that skipped that frame would pop the card
       in on the second. The envelope is what says how far it has come. */
    return card && card->kind != LT_KIND_NONE;
}

const char *lt_kind_name(LtKind kind)
{
    switch (kind) {
    case LT_KIND_NONE:   return "none";
    case LT_KIND_PLAYER: return "player";
    case LT_KIND_EVENT:  return "event";
    default:             return "?";
    }
}
