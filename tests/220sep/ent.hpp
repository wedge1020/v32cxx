#ifndef ENT_HPP
#define ENT_HPP
#include "vec.hpp"
namespace sep {
class Ent {
protected:
    Vec2 p_;
public:
    Ent(int x, int y);
    virtual ~Ent();                            // the key function: ent.cpp has Ent's vtable
    virtual int kind() const = 0;
    virtual void update(const Vec2 &pl) = 0;
    Vec2 pos() const { return p_; }
};
class Bat : public Ent {
    int t_;
public:
    Bat(int x, int y);
    int kind() const;                          // the key function: ent.cpp has Bat's vtable
    void update(const Vec2 &pl);
    int ticks() const { return t_; }
};
class Ghost : public Ent {                     // no key function: a vtable in each file that makes one
public:
    Ghost(int x, int y) : Ent(x, y) {}
    int kind() const { return 2; }
    void update(const Vec2 &pl) { p_ = pl; }
};
}
#endif
