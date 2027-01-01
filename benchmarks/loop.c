/* loop10m: sum 0 .. 10,000,000 - 1 */
#include <stdint.h>
#include <stdio.h>

int main(void) {
    int64_t total = 0;
    for (int64_t i = 0; i < 10000000; i++) {
        total += i;
    }
    printf("%lld\n", (long long)total);
    return 0;
}
