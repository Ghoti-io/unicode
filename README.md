# Ghoti.io Unicode

Handle text in any language correctly from C. Unicode counts characters the way
a reader does, changes case, compares strings that look the same but are stored
differently, finds where a line may wrap, and works out the order of mixed
Hebrew and English.

It is written in C17, works from C++, and is part of the
[Ghoti.io suite](https://github.com/Ghoti-io/suite). It never reads the
system's locale or opens a file, so it gives the same answer on every machine.

**Contents:** [A first look](#a-first-look) · [Get it](#get-it) · [What's in the box](#whats-in-the-box) · [More examples](#more-examples) · [Good to know](#good-to-know) · [Learn more](#learn-more) · [Platforms](#platforms-and-status) · [Working on Unicode](#working-on-unicode)

## A first look

How long is `café 👩‍👧`? `strlen()` counts bytes. This program, `show.c`, counts
what a reader would call characters:

```c
#include <ghoti.io/unicode/break.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  // "cafe" and a combining accent, then a woman and a girl joined into one
  // family emoji.
  const char * text = "cafe\u0301 \U0001F469\u200D\U0001F467";

  // NULL options ask for the characters a reader sees.
  GUNI_BreakIter iter;
  guni_break_iter_init(&iter, NULL, text, strlen(text));

  // The first boundary is the start of the text, so there is one more
  // boundary than there are characters.
  size_t start = 0;
  size_t end = 0;
  size_t characters = 0;
  guni_break_iter_next(&iter, &start);
  while (guni_break_iter_next(&iter, &end)) {
    printf("[%.*s]", (int)(end - start), text + start);
    start = end;
    characters++;
  }

  printf("\n%zu bytes, %zu characters\n", strlen(text), characters);
  return 0;
}
```

It prints:

```
[c][a][f][é][ ][👩‍👧]
18 bytes, 6 characters
```

## Get it

Unicode comes with the Ghoti.io suite. Follow the
[suite's instructions](https://github.com/Ghoti-io/suite) to build and install
the libraries, then compile your program with:

```bash
cc -o show show.c $(pkg-config --cflags --libs ghoti.io-unicode-0)
```

The suite's "Use a library in your program" section covers the setup this
command needs.

## What's in the box

The headers live under `<ghoti.io/unicode/...>`.
[`unicode.h`](include/ghoti.io/unicode/unicode.h) includes all of them except
`name.h`.

| I want to... | Header | Start with |
| --- | --- | --- |
| Check, read or write UTF-8 | [`utf.h`](include/ghoti.io/unicode/utf.h) | `guni_utf8_validate()`, `guni_utf8_iter_init()` |
| Change to upper, lower or title case | [`case.h`](include/ghoti.io/unicode/case.h) | `guni_to_upper_utf8()` |
| Compare two strings, ignoring case | [`case.h`](include/ghoti.io/unicode/case.h) | `guni_case_folded_equal_utf8()` |
| Make `é` stored as one code or two compare equal | [`norm.h`](include/ghoti.io/unicode/norm.h) | `guni_normalize_utf8()` |
| Split text into characters, words or sentences | [`break.h`](include/ghoti.io/unicode/break.h) | `guni_break_iter_init()` |
| Find where a line may wrap | [`break.h`](include/ghoti.io/unicode/break.h) | `guni_break_iter_init()` with `GUNI_BREAK_LINE` |
| Sort strings the way people expect | [`collation.h`](include/ghoti.io/unicode/collation.h) | `guni_collate_utf8()` |
| Lay out right-to-left text | [`bidi.h`](include/ghoti.io/unicode/bidi.h) | `guni_bidi_levels_with_allocator()` |
| Ask whether a character is a letter, a digit or an emoji | [`char.h`](include/ghoti.io/unicode/char.h) | `guni_has_property()`, `guni_general_category()` |
| List every character with a property | [`set.h`](include/ghoti.io/unicode/set.h) | `guni_set_ranges()` |
| Split text by script, or spot a mix of look-alike scripts | [`script.h`](include/ghoti.io/unicode/script.h) | `guni_script_items_utf8()`, `guni_script_run_utf8()` |
| Turn `bücher.example` into the name the DNS has | [`idna.h`](include/ghoti.io/unicode/idna.h) | `guni_idna_to_ascii()` |
| Check that a host name is valid | [`idna.h`](include/ghoti.io/unicode/idna.h) | `guni_idna2008_is_hostname()` |
| Prepare a password or user name (SASLprep) | [`saslprep.h`](include/ghoti.io/unicode/saslprep.h) | `guni_saslprep()` |
| Look up a character's name, or a character by name | [`name.h`](include/ghoti.io/unicode/name.h) | `guni_name()`, `guni_codepoint_by_name()` |

Case, normalization and collation also take UTF-16. For long UTF-16 strings,
the `..._stream_...` functions do the work a small step at a time.

## More examples

### Change case

One character can become several: the German `ß` is `SS` in capitals.

```c
#include <ghoti.io/unicode/case.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const char * text = "straße";
  char upper[64];
  size_t length = 0;

  // GUNI_INVALID_REFUSE: fail if the text is not valid UTF-8.
  GUNI_Result result = guni_to_upper_utf8(text, strlen(text),
      GUNI_INVALID_REFUSE, GUNI_LANG_NONE, NULL, upper, sizeof(upper),
      &length);
  if (result != GUNI_OK) {
    fprintf(stderr, "%s\n", guni_result_string(result));
    return 1;
  }

  printf("%.*s\n", (int)length, upper);
  return 0;
}
```

It prints `STRASSE`.

### Compare text that is stored differently

```c
#include <ghoti.io/unicode/norm.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const char * one = "caf\u00E9";    // é as a single code
  const char * two = "cafe\u0301";   // e, then an accent to put on it

  char a[64];
  char b[64];
  size_t a_length = 0;
  size_t b_length = 0;
  if (guni_normalize_utf8(GUNI_NFC, one, strlen(one), GUNI_INVALID_REFUSE,
          NULL, a, sizeof(a), &a_length) != GUNI_OK
      || guni_normalize_utf8(GUNI_NFC, two, strlen(two), GUNI_INVALID_REFUSE,
          NULL, b, sizeof(b), &b_length) != GUNI_OK) {
    return 1;
  }

  printf("before: %s\n", strcmp(one, two) == 0 ? "same" : "different");
  printf("after: %s\n",
      a_length == b_length && memcmp(a, b, a_length) == 0 ? "same"
                                                          : "different");
  return 0;
}
```

It prints `before: different`, then `after: same`.

## Good to know

- **You supply the output buffer.** If it is too small you get
  `GUNI_ERR_LIMIT` and the length to allocate. To ask for the length first,
  pass `NULL` and a size of 0.
- **Results are not zero-terminated.** Use the length you get back, and print
  with `%.*s`. Character names are the exception: those are C strings.
- **You choose what bad UTF-8 does.** `GUNI_INVALID_REFUSE` fails,
  `GUNI_INVALID_REPLACE` puts `�` in its place, and `GUNI_INVALID_SKIP` drops
  it.
- **Case rules are not taken from the system.** Turkish and Lithuanian have
  their own; ask for them with `GUNI_LANG_TURKIC` or `GUNI_LANG_LITHUANIAN`.
- **Sorting needs a table.** This library has the rules but not the order.
  [Ghoti.io Locale](https://github.com/Ghoti-io/locale) carries the standard
  one.
- **Thai, Lao, Khmer and Burmese need one more step to wrap.** They have no
  spaces between words, so create a `GUNI_SaDictionary` and pass its provider
  in the options. Use one per thread.
- **There is a size limit.** Case, normalization, collation and bidi refuse text
  over 64 MiB by default; pass a `GUNI_Limits` to change that.
  `guni_bidi_levels()` also stops at 1,024 characters, and
  `guni_bidi_levels_with_allocator()` does not.

Almost nothing here allocates memory. The functions that may do so take an
allocator, and `NULL` means the default one.

## Learn more

- [Design](documentation/design.md): what each part does, and why it works that
  way
- [Collation table format](documentation/collation-table.md): for building your
  own sort order
- [Development](documentation/development.md): the source layout, the generated
  tables, and where line and word breaking differ from ICU

For the full reference, run `make docs` and open `docs/html/index.html`.

## Platforms and status

Unicode has not had its first release, so its API can still change. The
built-in tables are from Unicode 17.0; `guni_ucd_version()` reports the version.

| Platform | State |
| --- | --- |
| Linux | The main platform, tested with every change |
| Windows | Builds with MinGW; its own tests have not been run there |
| macOS | Has build support, but no confirmed test results |

There is no conversion from other character sets, such as Latin-1 or Shift JIS.

## Working on Unicode

Unicode needs [CUtil](https://github.com/Ghoti-io/cutil), for its memory
allocator. The suite installs it for you. The tests also need
[GoogleTest](https://github.com/google/googletest), and the fuzzers need Clang.

From the directory that holds `suite/` and `libs/`, after a local install:

```bash
export PKG_CONFIG_PATH="$PWD/.local/share/pkgconfig"
make -C libs/unicode test PREFIX="$PWD/.local"
```

| Command | What it does |
| --- | --- |
| `make test` | Runs the tests |
| `make test-asan` | Runs them with memory and undefined-behavior checks |
| `make check-oracles` | Compares the results with ICU and Python (needs containers) |
| `make check-ucd-tables` | Checks that the built-in tables match the Unicode data files |
| `make fuzz` | Builds and runs the fuzzers |
| `make help` | Lists everything else |

## License

LGPL-3.0-only. See [COPYING.LESSER](COPYING.LESSER) for the license, and
[COPYING](COPYING) for the GPL text it is written as additional permissions
on top of.

The word lists for Thai, Lao, Khmer and Burmese come from ICU. Their notices are
in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Contributions are not being accepted at this time; see
[CONTRIBUTING.md](CONTRIBUTING.md) for what is useful instead.
