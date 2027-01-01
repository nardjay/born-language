#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
    long long n;
    if (scanf("%lld", &n) != 1) return 1;
    int64_t len = 0;
    char* s = (char*)malloc(1);
    s[0] = 0;
    for (int64_t i = 0; i < n; i++) {
        char* ns = (char*)malloc((size_t)len + 6);
        memcpy(ns, s, (size_t)len);
        memcpy(ns + len, "born!", 6);
        s = ns;
        len += 5;
    }
    printf("%lld\n", (long long)len);
    return 0;
}
