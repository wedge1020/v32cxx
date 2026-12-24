// tests/222sep: found building a data structures course (CSCS2320) on
// v32c++, each file transpiled by itself (-c, but main.cpp): a destructor
// that is only declared in the class (not virtual) and defined in another
// file, run by delete; a range-for over a class iterator (not a pointer);
// `*this` dereferenced in a member; a `static` local under -g.
#ifndef LIST221_HPP
#define LIST221_HPP
struct Cell { int v; Cell *next; };
class Walk {
public:
    Walk(Cell *at);
    int operator*() const;
    Walk &operator++();
    bool operator!=(const Walk &o) const;
private:
    Cell *c;
};
class IntList {
public:
    IntList();
    IntList(const IntList &o);
    IntList &operator=(const IntList &o);
    ~IntList();                                 // not virtual, defined in list.cpp
    void add(int v);
    int count() const;
    Walk begin() const;
    Walk end() const;
private:
    Cell *head, *tail;
    int n;
};
int serial();                                   // a static local inside (list.cpp)
#endif
