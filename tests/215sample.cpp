/* *****************************************************************************
 *  tests/215sample.cpp -- the 20261129 syntax additions and copy construction
 *   19     a class with a copy constructor: `T c = a;`, a by-value parameter and `return t;` call it, so
 *          constructions and destructions balance
 *   16     `~Spark() override { }`
 *   18     an anonymous enum in a namespace; a `const int` as an array size
 *   5      `sizeof(int[10])`
 *  Self-checking: test_errors ends at 0.
 * ***************************************************************************** */
int test_errors = -1;

int ctors = 0, copies = 0, dtors = 0;
class T {
public:
    int v;
    T(int x) : v(x) { ctors++; }
    T(const T &o) : v(o.v + 100) { copies++; }
    ~T() { dtors++; }
};
int take(T t) { return t.v; }
T make() { T t(5); return t; }
T pass(T t) { return t; }

class Spark { public: virtual ~Spark() { dtors++; } };
class Fizz : public Spark { public: ~Fizz() override { dtors += 10; } };

namespace n { enum { A, B = 5, C }; class K { public: int q; K(int x) : q(x) {} }; }
const int SIZE = 4;
int sized[SIZE * 2];

int work() {
    int e = 0;
    const int local = 3;
    int small[local];
    small[local - 1] = 9;
    if (small[2] != 9) e |= 1;

    T a(1);
    T b(a);
    T c = a;
    if (b.v != 101 || c.v != 101) e |= 2;
    int x = take(a);
    if (x != 101) e |= 4;
    T d = make();                   /* the copy `return` makes is d itself */
    if (d.v != 105) e |= 8;
    T f = pass(a);                  /* a copied into the parameter, the parameter copied into the result */
    if (f.v != 201) e |= 16;
    return e;
}

int main() {
    int e = 0;
    e |= work() << 8;
    /* work(): ctors a, make's t = 2; copies b, c, take's argument, make's return, pass's argument and return = 6;
       every one of the 8 objects was destroyed on leaving work() (the by-value parameters by their caller) */
    if (ctors != 2 || copies != 6 || dtors != 8) e |= 1;

    dtors = 0;
    { Fizz z; }
    if (dtors != 11) e |= 2;

    n::K k = n::K(7);
    if (k.q != 7 || n::C != 6 || n::A != 0) e |= 8;

    if (sizeof(sized) != SIZE * 2 * sizeof(int) || sizeof(int[10]) != 10 * sizeof(int) || sizeof(n::K[3]) != 3 * sizeof(n::K)) e |= 16;

    test_errors = e;
    return 0;
}
