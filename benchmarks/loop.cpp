// loop10m: sum 0 .. 10,000,000 - 1
#include <cstdint>
#include <cstdio>

int main() {
    std::int64_t total = 0;
    for (std::int64_t i = 0; i < 10000000; i++) {
        total += i;
    }
    std::printf("%lld\n", (long long)total);
    return 0;
}
