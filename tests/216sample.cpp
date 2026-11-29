/* *****************************************************************************
 *  tests/216sample.cpp -- 17: `std::string("pong")`, a functional cast naming its class through a namespace
 *  (and `n::K(7)`, the same for a class of your own). Vircon32 target only: the standard-C build of
 *  std::string takes the address of a by-value result.
 *  Self-checking: test_errors ends at 0.
 * ***************************************************************************** */
#include <string>

int test_errors = -1;

namespace n { class K { public: int q; K(int x) : q(x) {} }; }

int main() {
    int e = 0;
    std::string s = std::string("pong");
    std::string t;
    t = std::string("ab") + "cd";
    if (s.size() != 4 || s[0] != 'p' || t.size() != 4) e |= 1;
    n::K k = n::K(7);
    if (k.q != 7) e |= 2;
    std::string u("x");
    u += std::string("yz");
    if (u.size() != 3) e |= 4;
    test_errors = e;
    return 0;
}
