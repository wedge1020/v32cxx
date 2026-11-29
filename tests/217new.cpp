/* tests/217new.cpp -- 4: only the helpers `new` / `delete` use are printed */
class G { public: int n; G(int v) : n(v) {} ~G() { n = 0; } };
class P { public: int a; P() : a(1) {} };
int main() {
    G *g = new G(1);
    int r = g->n;
    delete g;
    P *ps = new P[2];
    delete[] ps;
    return r;
}
