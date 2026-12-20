#include "../src/compute.hpp"
#include <iostream>
#include <string>
int main(int argc, char** argv) try {
    if (argc != 3) return 2;
    unsigned w = std::stoul(argv[2]), h = w == 257 ? 131 : w;
    auto data = compute(argv[1], w, h);
    for (unsigned i = 0; i < w*h; ++i) {
        if (data.at(i) != (i/w)*65536u + i%w) {
            std::cerr << "Mismatch at " << i << ": " << data[i] << '\n';
            return 1;
        }
    }
    std::cout << w << "x" << h << " OK\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
