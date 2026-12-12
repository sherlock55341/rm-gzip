#include <cstdio>

int predict(int n);

int main() {
    for (int setting = 1; setting <= 9; ++setting) {
        std::printf("%d %d\n", setting, predict(setting));
    }
}
