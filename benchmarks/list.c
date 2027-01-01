#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
    long long n;
    if (scanf("%lld", &n) != 1) return 1;
    int64_t len = 0, cap = 4;
    int64_t* xs = (int64_t*)malloc((size_t)cap * sizeof(int64_t));
    for (int64_t i = 0; i < n; i++) {
        if (len >= cap) {
            cap *= 2;
            int64_t* ne = (int64_t*)malloc((size_t)cap * sizeof(int64_t));
            memcpy(ne, xs, (size_t)len * sizeof(int64_t));
            xs = ne;
        }
        xs[len++] = i % 1000;
    }
    int64_t total = 0;
    for (int64_t i = 0; i < len; i++) total += xs[i];
    printf("%lld\n", (long long)total);
    return 0;
}
