#include "game.hpp"
int test_errors = 0;
void expect(int got, int want) { if (got != want) test_errors++; }
Game game;
int main() {
    using namespace fx;
    Shape *s = new Square(6);
    expect(game.get()->draw(), 6);
    expect(s->area() * 10 + s->sides(), 364);
    expect(half(6), 3);
    expect(level, 7);
    expect(pick(1.0f) + pick(2), 92);
    delete s;
    return 0;
}
