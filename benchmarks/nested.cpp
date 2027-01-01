#include <stdint.h>
#include <stdio.h>
int main(void) {
    long long n;
    if (scanf("%lld", &n) != 1) return 1;
    int64_t total = 0;
    for (int64_t i = 0; i < n; i++)
        for (int64_t j = 0; j < n; j++)
            total += (i * 31 + j) % 97;
    printf("%lld\n", (long long)total);
    return 0;
}
