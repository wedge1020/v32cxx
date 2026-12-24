#include "list.hpp"
extern int g_freed;
Walk::Walk(Cell *at) : c(at) {}
int Walk::operator*() const { return c->v; }
Walk &Walk::operator++() { c = c->next; return *this; }
bool Walk::operator!=(const Walk &o) const { return c != o.c; }
IntList::IntList() : head(nullptr), tail(nullptr), n(0) {}
IntList::IntList(const IntList &o) : head(nullptr), tail(nullptr), n(0) { *this = o; }
IntList &IntList::operator=(const IntList &o) {
    if (this == &o) return *this;
    for (int v : o) add(v);
    return *this;
}
IntList::~IntList() {
    Cell *c = head;
    while (c != nullptr) { Cell *d = c->next; delete c; g_freed++; c = d; }
}
void IntList::add(int v) {
    Cell *c = new Cell;
    c->v = v; c->next = nullptr;
    if (tail != nullptr) tail->next = c; else head = c;
    tail = c; n++;
}
int IntList::count() const { return n; }
Walk IntList::begin() const { return Walk(head); }
Walk IntList::end() const { return Walk(nullptr); }
int serial() { static int s = 100; return ++s; }
