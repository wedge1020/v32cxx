/* *****************************************************************************
 *  tests/220sample.cpp -- 20261222: three gaps found by a course built on v32c++.
 *   1. Inside a member, `*this == o` (and any other operator with `*this` on
 *      the left) uses the class's own operator; it used to come out as a C
 *      struct comparison for the operators older than 20261124.
 *   2. An operator called by name: `operator==( o )`, `this->operator==( o )`,
 *      `a.operator+( b )`, `p->operator[]( 1 )`.
 *   3. A constant from a pass-through C header (`screen_width`, video.h) has
 *      no type v32c++ knows; with move(int) beside move(const V &) it is the
 *      int one, since C cannot make a V.
 *  Self-checking: test_errors ends at 0.
 * ***************************************************************************** */
#include "video.h"

int test_errors = -1;

class V {
public:
    int x, y;
    V() : x(0), y(0) {}
    V(int a, int b) : x(a), y(b) {}
    bool operator==(const V &o) const { return x == o.x && y == o.y; }
    bool operator!=(const V &o) const { return !(*this == o); }
    V operator+(const V &o) const { return V(x + o.x, y + o.y); }
    int operator[](int i) const { return i == 0 ? x : y; }
    bool same(const V &o) const { return *this == o; }
    bool same2(const V &o) const { return operator==( o ); }
    bool same3(const V &o) const { return this->operator==( o ); }
    V twice() const { return *this + *this; }
};

class Mover {
public:
    int dir;
    V to;
    Mover() : dir(-1) {}
    void move(int d) { dir = d; }
    void move(const V &t) { to = t; }
};

int main() {
    int e = 0;
    V a(1, 2), b(1, 2), c(3, 4);
    if (!a.same(b) || a.same(c)) e |= 1;
    if (a != b || !(a != c)) e |= 2;
    if (!a.same2(b) || !a.same3(b) || a.same3(c)) e |= 4;
    V d = a.operator+( c );
    if (d.x != 4 || d.y != 6) e |= 8;
    V *p = &c;
    if (p->operator[]( 1 ) != 4 || !a.operator==( b )) e |= 16;
    V t = a.twice();
    if (t.x != 2 || t.y != 4) e |= 32;
    Mover m;
    m.move( screen_width );
    m.move( V(5, 6) );
    if (m.dir != 640 || m.to.x != 5) e |= 64;
    test_errors = e;
    return 0;
}
