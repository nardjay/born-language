#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { int64_t hp; int64_t score; } Player;
int main(void) {
    long long n;
    if (scanf("%lld", &n) != 1) return 1;
    int64_t len = 0, cap = 4;
    Player** party = (Player**)malloc((size_t)cap * sizeof(Player*));
    for (int64_t i = 0; i < n; i++) {
        if (len >= cap) {
            cap *= 2;
            Player** ne = (Player**)malloc((size_t)cap * sizeof(Player*));
            memcpy(ne, party, (size_t)len * sizeof(Player*));
            party = ne;
        }
        Player* p = (Player*)malloc(sizeof(Player));
        p->hp = i % 100;
        p->score = i % 7;
        party[len++] = p;
    }
    int64_t total = 0;
    for (int64_t i = 0; i < len; i++) total += party[i]->hp * 10 + party[i]->score;
    printf("%lld\n", (long long)total);
    return 0;
}
