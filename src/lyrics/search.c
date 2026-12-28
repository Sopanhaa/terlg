#include "lyrics/search.h"
#include "util/text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static bool is_space(char ch) {
    return isspace((unsigned char)ch) != 0;
}

static bool is_video_qualifier(tl_sv inside) {
    static const char *const words[] = {"official", "lyric", "audio", "video", "visualizer"};
    tl_str lower = tl_lowercase(inside);
    bool found = false;
    for (size_t i = 0; !found && i < sizeof words / sizeof *words; ++i)
        found = tl_sv_find(tl_str_sv(&lower), words[i], 0) != TL_NPOS;
    tl_str_free(&lower);
    return found;
}

/* Removes bracketed notes such as "(Official Video)". */
static tl_str strip_video_qualifiers(tl_sv text) {
    tl_str result = {0};
    for (size_t i = 0; i < text.len;) {
        if (text.data[i] != '(' && text.data[i] != '[') {
            tl_str_push(&result, text.data[i++]);
            continue;
        }
        const size_t end = tl_sv_find_any(text, ")]", i + 1);
        if (end == TL_NPOS) {
            tl_str_append(&result, tl_sv_sub(text, i, TL_NPOS));
            break;
        }
        if (is_video_qualifier(tl_sv_sub(text, i + 1, end - i - 1))) {
            while (result.len && is_space(result.data[result.len - 1])) tl_str_truncate(&result, result.len - 1);
        } else {
            tl_str_append(&result, tl_sv_sub(text, i, end - i + 1));
        }
        i = end + 1;
    }
    return result;
}

/* Whether the words after "cover" credit someone: "by ...", "ft. ...". */
static bool is_credit(tl_sv rest) {
    static const char *const prefixes[] = {"ft", "feat", "by"};
    for (size_t i = 0; i < sizeof prefixes / sizeof *prefixes; ++i) {
        if (!tl_sv_at(rest, 0, prefixes[i])) continue;
        size_t length = strlen(prefixes[i]);
        if (strcmp(prefixes[i], "by") != 0 && rest.len > length && rest.data[length] == '.') ++length;
        if (rest.len > length && is_space(rest.data[length])) return true;
    }
    return false;
}

/* Whether text describes a cover, such as "Jazz Cover ft. Someone". */
static bool is_cover_description(tl_sv text) {
    tl_str lower = tl_lowercase(tl_trim(text));
    const tl_sv words = tl_str_sv(&lower);
    bool found = false;
    for (size_t offset = 0; !found && offset < words.len; ++offset) {
        if (offset) {
            const unsigned char before = (unsigned char)words.data[offset - 1];
            if (isalnum(before) || before == '_') continue;
        }
        size_t end;
        if (tl_sv_at(words, offset, "cover")) end = offset + strlen("cover");
        else if (tl_sv_at(words, offset, "rendition")) end = offset + strlen("rendition");
        else continue;
        if (end < words.len && !is_space(words.data[end])) continue;
        while (end < words.len && is_space(words.data[end])) ++end;
        found = end == words.len || is_credit(tl_sv_sub(words, end, TL_NPOS));
    }
    tl_str_free(&lower);
    return found;
}

/* Splits on dashes that have a space on both sides. Always gives one part. */
static tl_strs split_dashes(tl_sv text) {
    tl_strs parts = {0};
    size_t start = 0;
    for (size_t i = 1; i < text.len;) {
        const size_t length = text.data[i] == '-' ? 1
                              : tl_sv_at(text, i, "\u2013") || tl_sv_at(text, i, "\u2014") ? 3 : 0;
        if (!length || !is_space(text.data[i - 1]) || i + length >= text.len || !is_space(text.data[i + length])) {
            ++i;
            continue;
        }
        tl_strs_push(&parts, tl_trim(tl_sv_sub(text, start, i - start)));
        i += length;
        while (i < text.len && is_space(text.data[i])) ++i;
        start = i;
    }
    tl_strs_push(&parts, tl_trim(tl_sv_sub(text, start, TL_NPOS)));
    return parts;
}

/* Drops a final bracketed subtitle: "Habits (Stay High)" becomes "Habits". */
static tl_sv strip_subtitle(tl_sv text) {
    const tl_sv title = tl_trim(text);
    if (title.len < 2 || (title.data[title.len - 1] != ')' && title.data[title.len - 1] != ']')) return title;
    size_t from = title.len - 1;
    while (from && title.data[from - 1] != ')' && title.data[from - 1] != ']') --from;
    const size_t start = tl_sv_find_any(title, "([", from);
    return start == TL_NPOS ? title : tl_trim(tl_sv_sub(title, 0, start));
}

bool tl_title_matches(tl_sv record, tl_sv title) {
    return tl_same_words(record, title) || tl_same_words(strip_subtitle(record), title);
}

/* "Someone's Band" without "Someone's ", or the whole name. */
static tl_sv without_owner(tl_sv artist) {
    for (size_t i = 1; i < artist.len; ++i) {
        const size_t length = artist.data[i] == '\'' ? 1 : tl_sv_at(artist, i, "\u2019") ? 3 : 0;
        if (!length || i + length + 1 >= artist.len) continue;
        const char s = artist.data[i + length];
        if ((s != 's' && s != 'S') || !is_space(artist.data[i + length + 1])) continue;
        size_t start = i + length + 1;
        while (start < artist.len && is_space(artist.data[start])) ++start;
        return tl_sv_sub(artist, start, TL_NPOS);
    }
    return artist;
}

tl_strs tl_artist_keys(tl_sv artist) {
    tl_strs keys = {0};
    tl_str whole = tl_fold(artist, true), band = tl_fold(without_owner(artist), true);
    const bool same = tl_sv_eq(tl_str_sv(&whole), tl_str_sv(&band));
    if (whole.len) tl_strs_push(&keys, tl_str_sv(&whole));
    if (band.len && !same) tl_strs_push(&keys, tl_str_sv(&band));
    tl_str_free(&whole);
    tl_str_free(&band);
    return keys;
}

static void push_query(tl_queries *queries, tl_sv title, tl_sv artist) {
    queries->items = tl_grow(queries->items, queries->len, &queries->cap, sizeof *queries->items);
    queries->items[queries->len++] = (tl_query){tl_str_copy(title), tl_str_copy(artist)};
}

void tl_queries_free(tl_queries *queries) {
    for (size_t i = 0; i < queries->len; ++i) {
        tl_str_free(&queries->items[i].title);
        tl_str_free(&queries->items[i].artist);
    }
    free(queries->items);
    *queries = (tl_queries){0};
}

/* Channel names often join words: "PostmodernJukebox" -> "Postmodern Jukebox". */
static tl_str space_joined_words(tl_sv name) {
    tl_str spaced = {0};
    for (size_t i = 0; i < name.len; ++i) {
        const char ch = name.data[i], before = i ? name.data[i - 1] : '\0';
        if (((before >= 'a' && before <= 'z') || (before >= '0' && before <= '9')) && ch >= 'A' && ch <= 'Z')
            tl_str_push(&spaced, ' ');
        tl_str_push(&spaced, ch);
    }
    return spaced;
}

/* Reads the song and artist from a "Artist // Song - Channel" title. */
static void derive_from_slashes(tl_queries *derived, tl_sv cleaned, size_t slash, tl_sv artist) {
    const tl_sv hint = tl_trim(tl_sv_sub(cleaned, 0, slash));
    tl_strs parts = split_dashes(tl_trim(tl_sv_sub(cleaned, slash + 2, TL_NPOS)));
    const tl_sv song = tl_str_sv(&parts.items[0]);
    if (song.len) {
        if (hint.len) push_query(derived, song, hint);
        push_query(derived, song, artist);
    }
    tl_strs_free(&parts);
}

/* Reads "Artist - Song" or "Song - Cover by ..." titles. Returns whether the
 * title starts with the artist, as video titles do. */
static bool derive_from_dashes(tl_queries *derived, tl_sv cleaned, tl_sv artist) {
    tl_strs parts = split_dashes(cleaned);
    bool starts_with_artist = false;
    if (parts.len > 1) {
        const tl_sv first = tl_str_sv(&parts.items[0]), second = tl_str_sv(&parts.items[1]);
        starts_with_artist = tl_same_words(first, artist);
        if (parts.len == 2 && is_cover_description(second)) {
            push_query(derived, first, artist);
        } else {
            push_query(derived, second, first);
            push_query(derived, second, artist);
            if (artist.len && !starts_with_artist) push_query(derived, first, artist);
        }
    }
    tl_strs_free(&parts);
    return starts_with_artist;
}

/* Trims every search and keeps the first of those that fold to the same text. */
static tl_queries unique_queries(const tl_queries *searches) {
    tl_queries unique = {0}, seen = {0};
    for (size_t i = 0; i < searches->len; ++i) {
        const tl_sv title = tl_trim(tl_str_sv(&searches->items[i].title));
        const tl_sv artist = tl_trim(tl_str_sv(&searches->items[i].artist));
        if (!title.len) continue;
        tl_str title_key = tl_fold(title, false), artist_key = tl_fold(artist, false);
        bool repeated = false;
        for (size_t j = 0; !repeated && j < seen.len; ++j)
            repeated = tl_sv_eq(tl_str_sv(&seen.items[j].title), tl_str_sv(&title_key)) &&
                       tl_sv_eq(tl_str_sv(&seen.items[j].artist), tl_str_sv(&artist_key));
        if (!repeated) {
            push_query(&seen, tl_str_sv(&title_key), tl_str_sv(&artist_key));
            push_query(&unique, title, artist);
        }
        tl_str_free(&title_key);
        tl_str_free(&artist_key);
    }
    tl_queries_free(&seen);
    return unique;
}

tl_queries tl_search_candidates(const tl_track *track) {
    const tl_sv title = tl_str_sv(&track->title), artist = tl_str_sv(&track->artist);
    tl_str stripped = strip_video_qualifiers(title);
    const tl_sv cleaned = tl_trim(tl_str_sv(&stripped));
    const size_t slash = tl_sv_find(cleaned, "//", 0);
    bool video_metadata = !tl_sv_eq(cleaned, title) || slash != TL_NPOS || is_cover_description(cleaned) ||
                          !tl_trim(artist).len;

    tl_queries derived = {0}, searches = {0};
    if (slash != TL_NPOS) derive_from_slashes(&derived, cleaned, slash, artist);
    else if (derive_from_dashes(&derived, cleaned, artist)) video_metadata = true;
    if (!derived.len) push_query(&derived, cleaned, artist);

    /* Trust ordinary metadata first; try guesses first for video titles. */
    if (!video_metadata) push_query(&searches, title, artist);
    for (size_t i = 0; i < derived.len; ++i) {
        const tl_sv song = tl_str_sv(&derived.items[i].title), performer = tl_str_sv(&derived.items[i].artist);
        if (!performer.len) continue;
        push_query(&searches, song, performer);
        tl_str spaced = space_joined_words(performer);
        if (spaced.len != performer.len) push_query(&searches, song, tl_str_sv(&spaced));
        tl_str_free(&spaced);
    }
    for (size_t i = 0; i < derived.len; ++i) push_query(&searches, tl_str_sv(&derived.items[i].title), tl_sv_n("", 0));
    push_query(&searches, title, artist);

    tl_queries unique = unique_queries(&searches);
    tl_queries_free(&derived);
    tl_queries_free(&searches);
    tl_str_free(&stripped);
    return unique;
}
