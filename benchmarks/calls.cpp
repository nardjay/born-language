#include <stdint.h>
#include <stdio.h>
static int64_t step(int64_t x) {
    int64_t y = x * 3 + 1;
    if (y % 2 == 0) return y / 2;
    return y;
}
int main(void) {
    long long n;
    if (scanf("%lld", &n) != 1) return 1;
    int64_t total = 0, x = 1;
    for (int64_t i = 0; i < n; i++) {
        x = step(x % 100000);
        total += x;
    }
    printf("%lld\n", (long long)total);
    return 0;
}
