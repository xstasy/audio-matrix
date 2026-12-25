#include "../src/panel/peaks.h"
#include <cassert>

int main() {
    Peaks p;
    float left[] = {0, 0, -1, 0};
    float right[] = {0, .5f, 0, -.25f};
    p.collect(left, 2, 2);
    p.advance();
    assert(p.level[0] == 0 && p.level[1] < -60);
    p = {};
    p.collect(right, 2, 2);
    p.advance();
    assert(p.level[0] < -60 && std::abs(p.level[1] + 6.0206f) < .001);
    p.collect(left, 2, 2);
    p.advance();
    assert(p.hold[0] == 0 && p.hold[1] < -6 && p.hold[1] > -7);
    for (int i = 0; i < 75; i++)
        p.advance();
    assert(p.hold[0] < -60 && p.hold[1] < -60);
    p.collect(left, 4, 1);
    p.advance();
    assert(p.level[0] == 0 && p.level[1] == 0);
}
