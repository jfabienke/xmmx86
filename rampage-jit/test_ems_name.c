/*============================================================================
 * test_ems_name.c - host test: EMS 4.0 handle names + directory (53h/54h)
 *
 * Drives the name bookkeeping (no hardware): get/set, blank=unnamed, duplicate
 * rejection, un-naming, the directory (get-all / search / count), and that
 * dealloc clears a name. Mock backend only to satisfy ems_status/alloc.
 *
 * Build: cc -std=c89 -o t ems_core.c test_ems_name.c
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include "ems.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

static unsigned char mock_map(unsigned int board, unsigned char window)
{
    (void)board; (void)window; return EMS_OK;
}

/* build an 8-byte blank-padded name from a short string */
static void mkname(char *out, const char *s)
{
    unsigned int k;
    for (k = 0; k < EMS_HANDLE_NAME_LEN; k++) out[k] = (s[k]) ? s[k] : 0;
    /* note: relies on s shorter than 8 being NUL-padded by the literal */
}

static int blank8(const char *n)
{
    unsigned int k;
    for (k = 0; k < EMS_HANDLE_NAME_LEN; k++) if (n[k]) return 0;
    return 1;
}

int main(void)
{
    unsigned int h1, h2, found, total, n;
    char name[EMS_HANDLE_NAME_LEN];
    char want[EMS_HANDLE_NAME_LEN];
    unsigned int dh[EMS_MAX_HANDLES];
    char dn[EMS_MAX_HANDLES * EMS_HANDLE_NAME_LEN];

    printf("=== EMS 4.0 handle names + directory (host) ===\n\n");

    ems_backend_set(mock_map, 16u, 0xE000u);
    ems_init();

    check("alloc h1", ems_alloc(2u, &h1) == EMS_OK);
    check("alloc h2", ems_alloc(2u, &h2) == EMS_OK);

    /* fresh handle is unnamed (all zero) */
    check("get name of fresh handle == blank",
          ems_get_name(h1, name) == EMS_OK && blank8(name));

    /* set + get round-trip */
    mkname(want, "DATA");
    check("set h1 name DATA", ems_set_name(h1, want) == EMS_OK);
    check("get h1 name == DATA",
          ems_get_name(h1, name) == EMS_OK && memcmp(name, want, EMS_HANDLE_NAME_LEN) == 0);

    /* duplicate non-blank name rejected */
    check("set h2 = DATA -> NAME_EXISTS", ems_set_name(h2, want) == EMS_ERR_NAME_EXISTS);

    /* a different name is fine */
    mkname(want, "CACHE");
    check("set h2 name CACHE", ems_set_name(h2, want) == EMS_OK);

    /* search by name */
    mkname(want, "CACHE");
    check("find CACHE -> h2", ems_find_name(want, &found) == EMS_OK && found == h2);
    mkname(want, "NOPE");
    check("find NOPE -> NOT_FOUND", ems_find_name(want, &found) == EMS_ERR_NAME_NOT_FOUND);

    /* blank name never matches a search */
    memset(want, 0, sizeof want);
    check("find blank -> NOT_FOUND", ems_find_name(want, &found) == EMS_ERR_NAME_NOT_FOUND);

    /* un-name h1 with a blank name, then DATA is free to reuse */
    memset(want, 0, sizeof want);
    check("un-name h1 (blank)", ems_set_name(h1, want) == EMS_OK);
    mkname(want, "DATA");
    check("now h2 can take DATA", ems_set_name(h2, want) == EMS_OK);

    /* directory: 2 active handles */
    check("dir lists 2 handles",
          ems_handle_dir(dh, dn, EMS_MAX_HANDLES, &n) == EMS_OK && n == 2u);
    check("dir entry0 handle == h1", dh[0] == h1);
    check("dir entry1 handle == h2", dh[1] == h2);
    check("dir entry1 name == DATA",
          memcmp(dn + 1 * EMS_HANDLE_NAME_LEN, want, EMS_HANDLE_NAME_LEN) == 0);

    /* total handles */
    check("total handles == MAX-1",
          ems_total_handles(&total) == EMS_OK && total == EMS_MAX_HANDLES - 1u);

    /* bad handle */
    check("get name bad handle -> INVALID", ems_get_name(99u, name) == EMS_ERR_INVALID_HANDLE);
    check("set name bad handle -> INVALID", ems_set_name(99u, want) == EMS_ERR_INVALID_HANDLE);

    /* dealloc clears the name (so DATA is searchable no more) */
    check("dealloc h2", ems_dealloc(h2) == EMS_OK);
    mkname(want, "DATA");
    check("find DATA after dealloc -> NOT_FOUND",
          ems_find_name(want, &found) == EMS_ERR_NAME_NOT_FOUND);
    check("dir now lists 1 handle",
          ems_handle_dir(dh, dn, EMS_MAX_HANDLES, &n) == EMS_OK && n == 1u);

    printf("\n--------------------------------------------\n");
    printf("EMS name/directory tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
