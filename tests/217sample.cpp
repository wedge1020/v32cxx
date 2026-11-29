/* tests/217sample.cpp -- 4, 11, 22, 25: what the output does NOT contain.
 *  - no `new` or `delete` in the program: no v32_new_* / v32_delete* helpers and no misc.h
 *  - a class with a destructor and no default constructor: no unused `int i;`
 *  - a method that touches no member: `this;` (the compiler counts it as a use), with no flag
 *  - a prototype nothing defines or uses (a shared header's) is not printed
 * Self-checking: test_errors ends at 0. */
int test_errors = -1;
int dtors = 0;
int sqi(int x);                       /* nothing defines or calls this one */
int twice(int x);                     /* declared, then defined below */
class G {
public:
    int n;
    G(int v) : n(v) {}
    ~G() { dtors++; }
    virtual void enter() {}           /* uses no member */
    int get() { return n; }
};
int twice(int x) { return x * 2; }
int main() {
    int e = 0;
    {
        G g(3);
        g.enter();
        if (twice(g.get()) != 6) e |= 1;
    }
    if (dtors != 1) e |= 2;
    test_errors = e;
    return 0;
}
