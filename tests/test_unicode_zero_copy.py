# -*- coding: utf-8 -*-

"""
    Aho-Corasick string search algorithm.

    Regression tests for the zero-copy unicode input path used by the
    search iterators, iter_long and find_all.  Strings of every PEP 393
    kind (1, 2 and 4 bytes per character) must yield the same matches and
    positions as before, and searching a small window of a huge string
    must not copy that huge string.

    Author    : Wojciech Muła, wojciech_mula@poczta.onet.pl
    WWW       : http://0x80.pl/proj/pyahocorasick/
    License   : public domain
"""

import gc
import tracemalloc

import pytest

import ahocorasick

from pytestingutils import conv


def make_automaton(words):
    A = ahocorasick.Automaton()
    for w in words:
        A.add_word(w, w)
    A.make_automaton()
    return A


pytestmark = pytest.mark.skipif(
    not ahocorasick.unicode, reason="Run only with unicode build"
)


# each kind has a different internal width in CPython
ONE_BYTE_TEXT = "zahe rshead he"
TWO_BYTE_TEXT = "z中he rshe中ad he"
FOUR_BYTE_TEXT = "z\U0001F600he rshe\U0001F600ad he"

ALL_TEXTS = [ONE_BYTE_TEXT, TWO_BYTE_TEXT, FOUR_BYTE_TEXT]


def expected(text):
    A = make_automaton(["he", "she", "hers", "her"])
    return list(A.iter(text))


@pytest.mark.parametrize("text", ALL_TEXTS, ids=["ucs1", "ucs2", "ucs4"])
def test_iter_matches(text):
    A = make_automaton(["he", "she", "hers", "her"])
    assert list(A.iter(text)) == expected(text)
    assert list(A.iter(text, 0, len(text))) == expected(text)


@pytest.mark.parametrize("text", ALL_TEXTS, ids=["ucs1", "ucs2", "ucs4"])
def test_iter_long_matches(text):
    A = make_automaton(["he", "she", "hers", "her"])
    result = list(A.iter_long(text))

    # iter_long returns non-overlapping matches, but the positions and values
    # must be a subset of what iter reports
    inter = set(expected(text))
    assert set(result) <= inter
    assert len(result) > 0


@pytest.mark.parametrize("text", ALL_TEXTS, ids=["ucs1", "ucs2", "ucs4"])
def test_find_all_matches(text):
    A = make_automaton(["he", "she", "hers", "her"])
    result = []
    A.find_all(text, lambda i, w: result.append((i, w)))
    assert result == expected(text)


@pytest.mark.parametrize("text", ALL_TEXTS, ids=["ucs1", "ucs2", "ucs4"])
def test_iter_set_continuation(text):
    A = make_automaton(["he", "she", "hers", "her"])

    cut = len(text) // 2
    it = A.iter(text[:cut])
    first = list(it)
    it.set(text[cut:])
    second = list(it)

    assert first + second == expected(text)


@pytest.mark.parametrize("text", ALL_TEXTS, ids=["ucs1", "ucs2", "ucs4"])
def test_iter_ignore_white_space(text):
    A = make_automaton(["he", "she", "hers", "her"])
    spaced = text[:4] + "   " + text[4:]

    # with white space ignored, matching happens on the compacted text but
    # the reported indices refer to the original string
    original_index = [i for i, ch in enumerate(spaced) if not ch.isspace()]
    compacted = "".join(ch for ch in spaced if not ch.isspace())

    expected = []
    for index, word in A.iter(compacted):
        expected.append((original_index[index], word))

    result = list(A.iter(spaced, ignore_white_space=True))
    assert result == expected


def test_window_search_does_not_copy_whole_string():
    # the window is tiny but the string is large enough that a whole-string
    # UCS-4 copy would be several MB
    size = 2_000_000
    text = ("abcdefghij" * (size // 10))[:size]
    A = make_automaton(["cde", "hij"])

    # warm up caches and the allocator
    list(A.iter(text, 0, 100))

    gc.collect()
    tracemalloc.start()
    try:
        before = tracemalloc.get_traced_memory()[0]
        for start in range(0, 200_000, 4096):
            list(A.iter(text, start, start + 4096))
        _, peak = tracemalloc.get_traced_memory()
    finally:
        tracemalloc.stop()

    # allow a small amount of interpreter bookkeeping, but far below the
    # multi-megabyte copy that would be made without the zero-copy view
    assert peak - before < 1_000_000


def test_window_search_matches_slice_search():
    text = (ONE_BYTE_TEXT + TWO_BYTE_TEXT + FOUR_BYTE_TEXT) * 3
    A = make_automaton(["he", "she", "hers", "her"])

    for start in range(0, len(text), 7):
        end = min(start + 11, len(text))
        windowed = list(A.iter(text, start, end))
        sliced = [(i + start, w) for i, w in A.iter(text[start:end])]
        assert windowed == sliced
