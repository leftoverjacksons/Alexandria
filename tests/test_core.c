/* Unit tests for core functions that do not need a pack file.
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>

#include "alx/alx.h"

static int failures = 0;

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                     \
        }                                                                   \
    } while (0)

static void check_norm(const char *in, const char *expect) {
    char out[64];
    alx_normalize_query(in, out, sizeof out);
    if (strcmp(out, expect) != 0) {
        fprintf(stderr, "normalize(\"%s\") = \"%s\", expected \"%s\"\n", in, out, expect);
        failures++;
    }
}

static void test_normalize(void) {
    char small[6];
    check_norm("Myocardial Infarction", "myocardial infarction");
    check_norm("  COVID-19  ", "covid 19");
    check_norm("Meniere's disease", "menieres disease");
    check_norm("a--b__c", "a b c");
    check_norm("", "");
    check_norm("!!!", "");
    check_norm("\xCE\xB1-synuclein", "\xCE\xB1 synuclein"); /* α passes through */
    /* Truncation never leaves a partial UTF-8 sequence or trailing space. */
    alx_normalize_query("abcd \xCE\xB1\xCE\xB2", small, sizeof small);
    CHECK(strcmp(small, "abcd") == 0);
}

static void test_crc_leb(void) {
    uint32_t v = 0;
    const uint8_t a[] = {0xE5, 0x8E, 0x26};
    const uint8_t big[] = {0xFF, 0xFF, 0xFF, 0xFF, 0x7F};
    const uint8_t trunc[] = {0x80, 0x80};
    CHECK(alx_crc32(0, "123456789", 9) == 0xCBF43926u);
    CHECK(alx_uleb128(a, sizeof a, &v) == 3 && v == 624485);
    CHECK(alx_uleb128(big, sizeof big, &v) == 0); /* overflows 32 bits */
    CHECK(alx_uleb128(trunc, sizeof trunc, &v) == 0);
}

static void test_tokens(void) {
    /* BLOCK(P) "Hi " BOLD_ON "x" BOLD_OFF LINK_START(300) "y" LINK_END
     * BLOCK(LIST d2 ordered) "z" EXT(7, "ab") */
    const uint8_t body[] = {0x01, 1, 0, 'H', 'i', ' ', 0x02, 'x', 0x03, 0x06, 0xAC, 0x02, 'y', 0x07,
                            0x01, 3, 0x82, 'z', 0x1E, 7, 2, 'a', 'b'};
    const alx_tok_type expect[] = {ALX_TOK_BLOCK,     ALX_TOK_TEXT,       ALX_TOK_BOLD_ON, ALX_TOK_TEXT,
                                   ALX_TOK_BOLD_OFF,  ALX_TOK_LINK_START, ALX_TOK_TEXT,    ALX_TOK_LINK_END,
                                   ALX_TOK_BLOCK,     ALX_TOK_TEXT,       ALX_TOK_EXT,     ALX_TOK_END};
    alx_tok_iter it;
    alx_token t;
    size_t i;
    alx_tok_init(&it, body, sizeof body);
    for (i = 0; i < sizeof expect / sizeof expect[0]; i++) {
        alx_tok_next(&it, &t);
        CHECK(t.type == expect[i]);
        if (i == 1) CHECK(t.len == 3 && memcmp(t.data, "Hi ", 3) == 0);
        if (i == 5) CHECK(t.link_target == 300);
        if (i == 8) CHECK(t.block_type == 3 && t.block_param == 0x82);
        if (i == 10) CHECK(t.ext_type == 7 && t.len == 2);
    }

    {
        const uint8_t bad[] = {0x01, 1, 0, 'a', 0x15, 'b'}; /* reserved opcode */
        alx_tok_init(&it, bad, sizeof bad);
        CHECK(alx_tok_next(&it, &t) == ALX_TOK_BLOCK);
        CHECK(alx_tok_next(&it, &t) == ALX_TOK_TEXT);
        CHECK(alx_tok_next(&it, &t) == ALX_TOK_ERROR);
        CHECK(alx_tok_next(&it, &t) == ALX_TOK_ERROR); /* stays failed */
    }
    {
        const uint8_t trunc_ext[] = {0x1E, 1, 5, 'a'}; /* payload shorter than declared */
        alx_tok_init(&it, trunc_ext, sizeof trunc_ext);
        CHECK(alx_tok_next(&it, &t) == ALX_TOK_ERROR);
        const uint8_t trunc_block[] = {0x01, 1};
        alx_tok_init(&it, trunc_block, sizeof trunc_block);
        CHECK(alx_tok_next(&it, &t) == ALX_TOK_ERROR);
    }
}

static void test_open_errors(void) {
    alx_pack *p = NULL;
    CHECK(alx_pack_open_file(&p, "/nonexistent/x.alx") == ALX_E_IO && p == NULL);
}

int main(void) {
    test_normalize();
    test_crc_leb();
    test_tokens();
    test_open_errors();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("all core unit tests passed\n");
    return 0;
}
