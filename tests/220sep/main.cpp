#include "ent.hpp"
#include "box.hpp"
using namespace sep;
int g_dead = 0;                                // the destructors counted (in ent.cpp)
int test_errors = -1;
Box box;                                       // its constructor is in ent.cpp
int main() {
    int e = 0;
    Bat *b = new Bat(1, 0);                    // new calls a constructor defined in ent.cpp
    box.add(b);
    box.add(new Ghost(5, 5));
    box.update(Vec2(2, 0));                    // a reference argument to a method defined elsewhere
    if (b->ticks() != 101) e |= 1;             // the bat moved to (2,0), on the player
    if (box.sum() != 2 * 10 + 1 + 2 * 10 + 2) e |= 2;   // the ghost moved onto the player too
    Ent *g = new Ghost(0, 0);
    g->update(Vec2(3, 3));
    Vec2 q = g->pos();
    if (g->kind() != 2 || q.sum() != 6) e |= 4;
    delete g;                                  // ~Ent, in ent.cpp, through Ghost's own vtable
    if (g_dead != 1) e |= 8;
    test_errors = e;
    return 0;
}
