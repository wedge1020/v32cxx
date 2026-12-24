#include "list.hpp"
int g_freed = 0;
int test_errors = -1;
int main() {
    int e = 0, sum = 0;
    IntList *a = new IntList;
    a->add(3); a->add(4); a->add(5);
    IntList b = *a;                             // the copy constructor, defined in list.cpp
    delete a;                                   // ~IntList, defined in list.cpp, must run
    if (g_freed != 3) e |= 1;
    for (int v : b) sum += v;                   // a class iterator, not a pointer
    if (sum != 12 || b.count() != 3) e |= 2;
    serial();
    if (serial() != 102) e |= 4;
    {
        IntList c;
        c.add(9);
        c = b;                                  // operator=: returns *this
        if (c.count() != 4) e |= 8;
    }                                           // ~IntList for c: 4 more cells
    if (g_freed != 7) e |= 16;
    test_errors = e;
    return 0;
}
