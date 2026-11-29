/* *****************************************************************************
 *  tests/214sample.cpp -- the 20261129 correctness fixes (CXXBUGS 7, 9, 10, 12, 13, 14, 15, 21, 23, 24)
 *
 *   7, 21  a member initializer passing an object (a member, or a file-scope object) to a reference parameter
 *   10     a member of a namespace's class initialized in the init list: its constructor is called
 *   9, 12  overloads on int / float / bool, with reference results and comparisons as arguments
 *   13, 14 a function name in `?:` assigned to a function pointer, and in a struct's brace list
 *   15     a literal 0 for a pointer parameter of a constructor, in `T x(..)` and in `new`
 *   23     `Base::f()` called from a derived class's member: the base's own function, not the override
 *   24     `c ? &derivedA[i] : &derivedB[i]` stored in a pointer to the common base
 *  Self-checking: test_errors ends at 0.
 * ***************************************************************************** */
#include <array>

int test_errors = -1;

/* 7: a reference member bound in the init list from another member */
class G { public: int a; G() : a(4) {} };
class S { public: G &g; S(G &x) : g(x) {} };
class B { public: G grid; S s; B() : grid(), s(grid) {} };

/* 21: ... and from a file-scope object, through a const reference */
class Src { public: int t; Src(int a) : t(a) {} };
class Sp { public: int r; Sp(const Src &s, int k) : r(s.t + k) {} };
Src sheet(10);
class H { public: Sp gem; H() : gem(sheet, 3) {} };

/* 10: a member whose class lives in a namespace */
namespace v {
    class Channel { public: int n; Channel(int x) : n(x + 1) {} };
}
class User { public: v::Channel c; int k; User() : c(41), k(1) {} };

/* 9, 12: overloads */
class V { public: float x, y; V() : x(0), y(0) {} V(float a, float b) : x(a), y(b) {} };
int which(int a) { return 1; }
int which(float a) { return 2; }
int table[3];
int &at(int i) { return table[i]; }

/* 13, 14 */
struct R { int (*fn)(int); };
int inc(int x) { return x + 1; }
int dbl(int x) { return x * 2; }
struct Slot { int (*update)(int); int x; };

/* 15 */
class Node { public: int v; Node *next; Node(int a, Node *n) : v(a), next(n) {} };

/* 23 */
class Base { public: int v; Base() : v(0) {} virtual void f(int x) { v = x; } };
class Mid : public Base { public: void f(int x) { Base::f(x); v++; } };
class Leaf : public Mid { public: void f(int x) { Mid::f(x); Base::f(x + 10); } };

/* 24 */
class Thing { public: int v; Thing() : v(0) {} };
class Fast : public Thing { public: int a; };
class Slow : public Thing { public: int b; };
Fast fast[2];
Slow slow[2];
Thing *pick(int c, int i) { return c ? &fast[i] : &slow[i]; }

int main() {
    int e = 0;
    B b;
    if (&b.s.g != &b.grid) e |= 1;
    if (b.s.g.a != 4) e |= 2;

    H h;
    if (h.gem.r != 13) e |= 4;

    User u;
    if (u.c.n != 42 || u.k != 1) e |= 8;

    V two(1, 2);
    if (two.x != 1.0f || two.y != 2.0f) e |= 16;
    std::array<int, 3> arr;
    arr[1] = 5;
    table[2] = 6;
    bool flag = true;
    if (which(arr[1]) != 1 || which(at(2)) != 1) e |= 32;
    if (which(flag) != 1 || which(1 == 2) != 1 || which(2.5f) != 2 || which(3) != 1) e |= 64;

    int c = 3;
    R r;
    r.fn = (c % 2 == 0) ? inc : dbl;
    if (r.fn(10) != 20) e |= 128;
    int (*p)(int) = (c % 2 == 1) ? inc : dbl;
    if (p(10) != 11) e |= 256;
    Slot s = { dbl, 7 };
    if (s.update(s.x) != 14) e |= 512;

    Node n1(2, 0);
    Node *n2 = new Node(1, 0);
    n1.next = n2;
    if (n2->next != 0 || n1.next != n2) e |= 1024;
    delete n2;

    Leaf leaf;
    leaf.f(1);
    if (leaf.v != 11) e |= 2048;      /* Mid::f(1) -> Base::f(1), v = 2; then Base::f(11) -> 11 */
    Mid mid;
    mid.f(5);
    if (mid.v != 6) e |= 4096;
    Base *bp = &leaf;
    bp->f(0);                          /* virtual: Leaf::f */
    if (leaf.v != 10) e |= 8192;

    fast[1].v = 7;
    slow[1].v = 9;
    Thing *t1 = pick(1, 1);
    Thing *t0 = pick(0, 1);
    Thing *t2 = c ? &fast[1] : &slow[1];
    if (t1->v != 7 || t0->v != 9 || t2->v != 7) e |= 16384;

    test_errors = e;
    return 0;
}
