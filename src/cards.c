/*
 * Cardboard Engine - card definitions, decks and piles.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

struct ce_card_library {
    ce_card_def defs[CE_CARDS_MAX_DEFS];
    int count;
};

typedef struct ce_deck_pile {
    char name[CE_CARDS_NAME_LENGTH];
    int cards[CE_CARDS_MAX_PILE_CARDS];
    int count;
} ce_deck_pile;

struct ce_deck {
    const ce_card_library *library;
    ce_deck_pile piles[CE_CARDS_MAX_PILES];
    int pile_count;
    ce_rng rng;
};

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0)
        return;
    if (src == NULL)
        src = "";
    snprintf(dst, cap, "%s", src);
}

ce_card_library *ce_card_library_create(void)
{
    return (ce_card_library *)calloc(1, sizeof(ce_card_library));
}

void ce_card_library_destroy(ce_card_library *library)
{
    free(library);
}

int ce_card_library_find(const ce_card_library *library, const char *name)
{
    if (library == NULL || name == NULL || name[0] == '\0')
        return -1;
    for (int i = 0; i < library->count; ++i)
        if (strcmp(library->defs[i].name, name) == 0)
            return i;
    return -1;
}

int ce_card_library_add(ce_card_library *library, const ce_card_def *def)
{
    if (library == NULL || def == NULL || def->name[0] == '\0' ||
        library->count >= CE_CARDS_MAX_DEFS)
        return -1;
    if (ce_card_library_find(library, def->name) >= 0)
        return -1;
    ce_card_def *slot = &library->defs[library->count];
    *slot = *def;
    slot->name[CE_CARDS_NAME_LENGTH - 1] = '\0';
    slot->type[CE_CARDS_TYPE_LENGTH - 1] = '\0';
    slot->text[CE_CARDS_TEXT_LENGTH - 1] = '\0';
    return library->count++;
}

int ce_card_library_count(const ce_card_library *library)
{
    return library != NULL ? library->count : 0;
}

const ce_card_def *ce_card_library_get(const ce_card_library *library, int index)
{
    if (library == NULL || index < 0 || index >= library->count)
        return NULL;
    return &library->defs[index];
}

ce_deck *ce_deck_create(const ce_card_library *library)
{
    ce_deck *deck = (ce_deck *)calloc(1, sizeof(ce_deck));
    if (deck == NULL)
        return NULL;
    deck->library = library;
    deck->rng = ce_rng_create(0);
    return deck;
}

void ce_deck_destroy(ce_deck *deck)
{
    free(deck);
}

void ce_deck_seed(ce_deck *deck, uint64_t seed)
{
    if (deck != NULL)
        deck->rng = ce_rng_create(seed);
}

static bool pile_valid(const ce_deck *deck, int pile)
{
    return deck != NULL && pile >= 0 && pile < deck->pile_count;
}

static bool def_valid(const ce_deck *deck, int def)
{
    if (deck == NULL)
        return false;
    if (deck->library != NULL)
        return def >= 0 && def < deck->library->count;
    return def >= 0;
}

int ce_deck_pile_find(const ce_deck *deck, const char *name)
{
    if (deck == NULL || name == NULL || name[0] == '\0')
        return -1;
    for (int i = 0; i < deck->pile_count; ++i)
        if (strcmp(deck->piles[i].name, name) == 0)
            return i;
    return -1;
}

int ce_deck_add_pile(ce_deck *deck, const char *name)
{
    if (deck == NULL || name == NULL || name[0] == '\0' ||
        strlen(name) >= CE_CARDS_NAME_LENGTH || deck->pile_count >= CE_CARDS_MAX_PILES)
        return -1;
    if (ce_deck_pile_find(deck, name) >= 0)
        return -1;
    ce_deck_pile *pile = &deck->piles[deck->pile_count];
    memset(pile, 0, sizeof(*pile));
    copy_text(pile->name, sizeof(pile->name), name);
    return deck->pile_count++;
}

int ce_deck_pile_count(const ce_deck *deck)
{
    return deck != NULL ? deck->pile_count : 0;
}

const char *ce_deck_pile_name(const ce_deck *deck, int pile)
{
    if (!pile_valid(deck, pile))
        return NULL;
    return deck->piles[pile].name;
}

int ce_deck_pile_size(const ce_deck *deck, int pile)
{
    if (!pile_valid(deck, pile))
        return 0;
    return deck->piles[pile].count;
}

int ce_deck_card_count(const ce_deck *deck)
{
    if (deck == NULL)
        return 0;
    int total = 0;
    for (int i = 0; i < deck->pile_count; ++i)
        total += deck->piles[i].count;
    return total;
}

static bool pile_push(ce_deck *deck, int pile, int def, bool on_top)
{
    ce_deck_pile *p = &deck->piles[pile];
    if (p->count >= CE_CARDS_MAX_PILE_CARDS)
        return false;
    if (on_top) {
        p->cards[p->count++] = def;
    } else {
        memmove(&p->cards[1], &p->cards[0], (size_t)p->count * sizeof(int));
        p->cards[0] = def;
        p->count++;
    }
    return true;
}

bool ce_deck_add_card(ce_deck *deck, int pile, int def, bool on_top)
{
    if (!pile_valid(deck, pile) || !def_valid(deck, def))
        return false;
    return pile_push(deck, pile, def, on_top);
}

int ce_deck_add_cards(ce_deck *deck, int pile, int def, int count, bool on_top)
{
    if (!pile_valid(deck, pile) || !def_valid(deck, def) || count <= 0)
        return 0;
    int added = 0;
    while (added < count && pile_push(deck, pile, def, on_top))
        ++added;
    return added;
}

int ce_deck_peek(const ce_deck *deck, int pile, int from_top)
{
    if (!pile_valid(deck, pile) || from_top < 0 ||
        from_top >= deck->piles[pile].count)
        return -1;
    return deck->piles[pile].cards[deck->piles[pile].count - 1 - from_top];
}

int ce_deck_find_def(const ce_deck *deck, int pile, int def)
{
    if (!pile_valid(deck, pile) || !def_valid(deck, def))
        return -1;
    const ce_deck_pile *p = &deck->piles[pile];
    for (int from_top = 0; from_top < p->count; ++from_top)
        if (p->cards[p->count - 1 - from_top] == def)
            return from_top;
    return -1;
}

int ce_deck_remove_at(ce_deck *deck, int pile, int from_top)
{
    if (!pile_valid(deck, pile) || from_top < 0 ||
        from_top >= deck->piles[pile].count)
        return -1;
    ce_deck_pile *p = &deck->piles[pile];
    int index = p->count - 1 - from_top;
    int def = p->cards[index];
    if (index + 1 < p->count)
        memmove(&p->cards[index], &p->cards[index + 1],
                (size_t)(p->count - index - 1) * sizeof(int));
    p->count--;
    return def;
}

int ce_deck_remove_top(ce_deck *deck, int pile)
{
    return ce_deck_remove_at(deck, pile, 0);
}

int ce_deck_draw_n(ce_deck *deck, int from_pile, int to_pile, int count)
{
    if (!pile_valid(deck, from_pile) || !pile_valid(deck, to_pile) || count <= 0)
        return 0;
    int moved = 0;
    while (moved < count && deck->piles[from_pile].count > 0 &&
           deck->piles[to_pile].count < CE_CARDS_MAX_PILE_CARDS) {
        int def = ce_deck_remove_top(deck, from_pile);
        if (def < 0)
            break;
        if (!pile_push(deck, to_pile, def, true)) {
            /* Restore the card if the destination rejects it. */
            pile_push(deck, from_pile, def, true);
            break;
        }
        ++moved;
    }
    return moved;
}

int ce_deck_draw(ce_deck *deck, int from_pile, int to_pile)
{
    if (ce_deck_draw_n(deck, from_pile, to_pile, 1) != 1)
        return -1;
    return ce_deck_peek(deck, to_pile, 0);
}

int ce_deck_draw_matching(ce_deck *deck, int from_pile, int to_pile, int def)
{
    if (!pile_valid(deck, from_pile) || !pile_valid(deck, to_pile) ||
        !def_valid(deck, def))
        return -1;
    int from_top = ce_deck_find_def(deck, from_pile, def);
    if (from_top < 0)
        return -1;
    if (from_pile == to_pile) {
        int moved = ce_deck_remove_at(deck, from_pile, from_top);
        if (moved < 0)
            return -1;
        if (!pile_push(deck, to_pile, moved, true)) {
            pile_push(deck, from_pile, moved, true);
            return -1;
        }
        return moved;
    }
    if (deck->piles[to_pile].count >= CE_CARDS_MAX_PILE_CARDS)
        return -1;
    int moved = ce_deck_remove_at(deck, from_pile, from_top);
    if (moved < 0)
        return -1;
    if (!pile_push(deck, to_pile, moved, true)) {
        /* Restore at the same from_top position. */
        ce_deck_pile *p = &deck->piles[from_pile];
        int index = p->count - from_top;
        if (index < 0)
            index = 0;
        if (index > p->count)
            index = p->count;
        memmove(&p->cards[index + 1], &p->cards[index],
                (size_t)(p->count - index) * sizeof(int));
        p->cards[index] = moved;
        p->count++;
        return -1;
    }
    return moved;
}

bool ce_deck_move(ce_deck *deck, int from_pile, int from_top, int to_pile, bool on_top)
{
    if (!pile_valid(deck, from_pile) || !pile_valid(deck, to_pile) || from_top < 0 ||
        from_top >= deck->piles[from_pile].count)
        return false;
    if (from_pile != to_pile && deck->piles[to_pile].count >= CE_CARDS_MAX_PILE_CARDS)
        return false;
    int def = ce_deck_remove_at(deck, from_pile, from_top);
    if (def < 0)
        return false;
    if (!pile_push(deck, to_pile, def, on_top)) {
        ce_deck_pile *p = &deck->piles[from_pile];
        int index = p->count - from_top;
        if (index < 0)
            index = 0;
        if (index > p->count)
            index = p->count;
        memmove(&p->cards[index + 1], &p->cards[index],
                (size_t)(p->count - index) * sizeof(int));
        p->cards[index] = def;
        p->count++;
        return false;
    }
    return true;
}

bool ce_deck_shuffle(ce_deck *deck, int pile)
{
    if (!pile_valid(deck, pile))
        return false;
    ce_deck_pile *p = &deck->piles[pile];
    for (int i = p->count - 1; i > 0; --i) {
        int j = ce_rng_int(&deck->rng, 0, i);
        int tmp = p->cards[i];
        p->cards[i] = p->cards[j];
        p->cards[j] = tmp;
    }
    return true;
}

int ce_deck_count_def(const ce_deck *deck, int def)
{
    if (deck == NULL || def < 0)
        return 0;
    int total = 0;
    for (int i = 0; i < deck->pile_count; ++i) {
        const ce_deck_pile *p = &deck->piles[i];
        for (int c = 0; c < p->count; ++c)
            if (p->cards[c] == def)
                ++total;
    }
    return total;
}
