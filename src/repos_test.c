/* repos_test.c - the PC Ports list (repos.h): a system's ports, in list order. */
#define REPOS_IMPLEMENTATION
#include "repos.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    /* PC Ports tab: a system's ports, in list order */
    {
        int idx[NSO_REPO_MAX], n = Repo_ListForSystem("nes", idx, NSO_REPO_MAX), all = 0, prev = -1;
        bool ok = n > 0;
        for (int i = 0; i < nso_repo_count; i++) if (strcmp(nso_repos[i].system, "nes") == 0) all++;
        for (int i = 0; i < n; i++) {
            if (strcmp(nso_repos[idx[i]].system, "nes") != 0 || idx[i] <= prev) ok = false;
            prev = idx[i];
        }
        CHECK(ok && n == all);
        CHECK(Repo_ListForSystem("megadrive", idx, NSO_REPO_MAX) == 0);
        CHECK(Repo_ListForSystem("nes", idx, NSO_REPO_MAX) == 26);
        CHECK(Repo_ListForSystem("nes", idx, 1) == 1);   /* at most max */
        CHECK(Repo_ListForSystem(NULL, idx, NSO_REPO_MAX) == 0);
    }

    /* List sanity: every entry named, install dirs unique and under systems/<sys>/games/. */
    CHECK(nso_repo_count <= NSO_REPO_MAX);
    for (int i = 0; i < nso_repo_count; i++) {
        const RepoEntry *r = &nso_repos[i];
        char want[64];
        CHECK(r->system && r->system[0] && r->name && r->name[0] && r->url && r->dir && r->dir[0]);
        snprintf(want, sizeof(want), "systems/%s/games/", r->system ? r->system : "");
        CHECK(r->dir && strncmp(r->dir, want, strlen(want)) == 0);
        for (int j = 0; j < i; j++) CHECK(strcmp(r->dir, nso_repos[j].dir) != 0);
    }

    if (fails) return 1;
    puts("repos_test: ok");
    return 0;
}
