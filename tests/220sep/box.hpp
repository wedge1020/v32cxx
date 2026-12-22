#ifndef BOX_HPP
#define BOX_HPP
#include "vec.hpp"
namespace sep {
class Ent;                                     // only pointers to it here
class Box {
    Ent *s_[4];
public:
    Box();
    ~Box();
    void add(Ent *e);
    void update(const Vec2 &pl);
    int sum() const;
};
}
#endif
